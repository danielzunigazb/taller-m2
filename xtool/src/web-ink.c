#define _GNU_SOURCE
#include "web-ink.h"
#include "ink-native.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <stdbool.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { GENERATION_SECONDS = 240, MAX_ZIP = 128 * 1024 * 1024 };

static int fail(char err[XT_ERRLEN], const char *text) {
    snprintf(err, XT_ERRLEN, "%s", text);
    return -1;
}

// Generador nativo (sin Wine): es el valor por omisión y no necesita ayudante externo (ver web_ink_find_helper).
#define NATIVE_HELPER "@native"

static int generate_native(const WebColorPlan *plan, double z, double off_x, double off_y, const char *sdk_key,
                           int (*tick)(void *), void *context, uint8_t **zip, size_t *zip_size, char err[XT_ERRLEN]) {
    int px_w = (int)floor(plan->w / 25.4 * 1200 + 1e-6), px_h = (int)floor(plan->h / 25.4 * 1200 + 1e-6);
    char native_err[INK_ERRLEN] = "";
    if (px_w < 64 || px_h < 64 || px_w > 20000 || px_h > 20000) return fail(err, "El tamaño de la impresión no es válido.");
    uint8_t *rgb = ink_native_png_to_rgb(plan->png, plan->size, px_w, px_h, native_err);
    if (!rgb) return fail(err, native_err);
    uint32_t mask = 0;
    if (getrandom(&mask, sizeof mask, 0) != (ssize_t)sizeof mask) { free(rgb); return fail(err, "No pude obtener datos aleatorios."); }
    InkNativeJob job = {.rgb = rgb, .w = px_w, .h = px_h, .start_x = fmax(plan->x - off_x, 0), .start_y = fmax(plan->y + plan->h - off_y, 0),
                        .z = z, .speed = 150, .pre_inkjet = true, .density = 0.5, .mask = mask, .sdk_b64 = sdk_key};
    int aborted = 0;
    int rc = ink_native_build_zip(&job, tick, context, &aborted, zip, zip_size, native_err);
    free(rgb);
    if (rc) {
        if (aborted) return fail(err, aborted == 1 ? "Preparación detenida mientras se generaban los datos de tinta."
                                                   : "Se perdió la conexión con la M2 mientras se generaban los datos de tinta.");
        snprintf(err, XT_ERRLEN, "No pude generar los datos de tinta. %.200s", native_err);
        return -1;
    }
    return 0;
}

// Por omisión se usa el generador nativo (validado imprimiendo el 2026-12-19). XTOOL_INK_NATIVE=0 vuelve al ayudante con Wine
// (oracle/ink_job.py); un XTOOL_INK_HELPER válido también se respeta, salvo que XTOOL_INK_NATIVE=1 pida el nativo.
int web_ink_find_helper(char *out, size_t size) {
    const char *native = getenv("XTOOL_INK_NATIVE");
    const char *custom = getenv("XTOOL_INK_HELPER");
    bool force_native = native && !strcmp(native, "1"), refuse_native = native && !strcmp(native, "0");
    bool custom_ok = custom && custom[0] && access(custom, R_OK) == 0;
    if (force_native || (!refuse_native && !custom_ok)) {
        snprintf(out, size, "%s", NATIVE_HELPER);
        return 0;
    }
    const char *candidates[] = {custom, "../oracle/ink_job.py", "oracle/ink_job.py", "../../oracle/ink_job.py"};
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; ++i) {
        char resolved[PATH_MAX];
        if (candidates[i] && candidates[i][0] && access(candidates[i], R_OK) == 0 && realpath(candidates[i], resolved)) {
            snprintf(out, size, "%s", resolved);
            return 0;
        }
    }
    return -1;
}

static bool write_file(const char *path, const void *bytes, size_t size) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    const uint8_t *cursor = bytes;
    while (size) {
        ssize_t n = write(fd, cursor, size);
        if (n <= 0) { close(fd); return false; }
        cursor += n;
        size -= (size_t)n;
    }
    return close(fd) == 0;
}

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    uint8_t *data = NULL;
    long length = -1;
    if (fseek(file, 0, SEEK_END) == 0) length = ftell(file);
    if (length > 0 && length <= MAX_ZIP && fseek(file, 0, SEEK_SET) == 0) {
        data = malloc((size_t)length);
        if (data && fread(data, 1, (size_t)length, file) != (size_t)length) { free(data); data = NULL; }
        else *size = (size_t)length;
    }
    fclose(file);
    return data;
}

// Memoria disponible (MB) según el kernel; XTOOL_INK_FREE_MB la fija a mano (pruebas). -1 si no se sabe.
static double available_mb(void) {
    const char *forced = getenv("XTOOL_INK_FREE_MB");
    if (forced && *forced) return atof(forced);
    FILE *file = fopen("/proc/meminfo", "r");
    char line[128];
    double kb = -1;
    while (file && fgets(line, sizeof line, file))
        if (sscanf(line, "MemAvailable: %lf kB", &kb) == 1) break;
    if (file) fclose(file);
    return kb < 0 ? -1 : kb / 1024;
}

// El generador original (Wine) llega a ~24 bytes por píxel más ~150 MB: con una capa de 190 x 95 mm a 1200 dpi pasa de
// 950 MB. Si no cabe, el kernel lo mata y arrastra al servicio: mejor avisar antes de empezar.
static int check_memory(const WebColorPlan *plan, char err[XT_ERRLEN]) {
    double pixels = plan->w / 25.4 * 1200 * (plan->h / 25.4 * 1200);
    double needed = 150 + 22.0 * pixels / 1e6, free_mb = available_mb();
    if (free_mb < 0 || free_mb >= needed * 0.85) return 0;
    snprintf(err, XT_ERRLEN, "Hay poca memoria libre (%.0f MB) y el generador de tinta necesita unos %.0f MB para esta imagen. "
             "Cierra aplicaciones pesadas (navegador, música) y vuelve a preparar, o quita XTOOL_INK_NATIVE=0 para usar el generador nativo (necesita ~250 MB).",
             free_mb, needed);
    return -1;
}

int web_ink_generate(const char *helper, const WebColorPlan *plan, double z, double off_x, double off_y,
                     const char *sdk_key, int (*tick)(void *), void *context,
                     uint8_t **zip, size_t *zip_size, char err[XT_ERRLEN]) {
    *zip = NULL;
    *zip_size = 0;
    if (!helper || !plan || !plan->png || !sdk_key || !*sdk_key || !isfinite(z) || !isfinite(off_x) || !isfinite(off_y))
        return fail(err, "Faltan datos para generar la impresión.");
    if (!strcmp(helper, NATIVE_HELPER)) return generate_native(plan, z, off_x, off_y, sdk_key, tick, context, zip, zip_size, err);
    if (check_memory(plan, err)) return -1;
    char dir[] = "/tmp/xtool-ink-XXXXXX";
    if (!mkdtemp(dir)) return fail(err, "No pude crear una carpeta temporal.");
    char image[96], key[96], output[96];
    snprintf(image, sizeof image, "%s/imagen.png", dir);
    snprintf(key, sizeof key, "%s/sdk.b64", dir);
    snprintf(output, sizeof output, "%s/trabajo.zip", dir);
    int rc = -1;
    uint8_t *bytes = NULL;
    size_t size = 0;
    char log[400] = "";
    if (!write_file(image, plan->png, plan->size) || !write_file(key, sdk_key, strlen(sdk_key))) {
        fail(err, "No pude escribir los archivos temporales.");
        goto done;
    }
    char x[32], y[32], w[32], h[32], zv[32], ox[32], oy[32];
    snprintf(x, sizeof x, "%.3f", plan->x);
    snprintf(y, sizeof y, "%.3f", plan->y);
    snprintf(w, sizeof w, "%.3f", plan->w);
    snprintf(h, sizeof h, "%.3f", plan->h);
    snprintf(zv, sizeof zv, "%.3f", z);
    snprintf(ox, sizeof ox, "%.3f", off_x);
    snprintf(oy, sizeof oy, "%.3f", off_y);
    int pipes[2];
    if (pipe2(pipes, O_CLOEXEC)) {
        fail(err, "No pude preparar el ayudante.");
        goto done;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pipes[0]);
        close(pipes[1]);
        fail(err, "No pude lanzar el ayudante.");
        goto done;
    }
    if (pid == 0) {
        int null = open("/dev/null", O_RDONLY);
        if (null >= 0) dup2(null, 0);
        dup2(pipes[1], 1);
        dup2(pipes[1], 2);
        int adjust = open("/proc/self/oom_score_adj", O_WRONLY);   // si falta memoria, que muera el ayudante y no el servidor
        if (adjust >= 0) { if (write(adjust, "1000", 4) < 0) { /* sin permiso: no pasa nada */ } close(adjust); }
        setenv("INK_SCALE", "1.0", 1);
        setenv("INK_Z", zv, 1);
        setenv("OFF_X", ox, 1);
        setenv("OFF_Y", oy, 1);
        setenv("INK_SDK_FILE", key, 1);
        execlp("python3", "python3", helper, image, x, y, w, h, output, (char *)NULL);
        _exit(127);
    }
    close(pipes[1]);
    size_t used = 0;
    time_t deadline = time(NULL) + GENERATION_SECONDS;
    bool timed_out = false;
    int interrupted = 0;
    for (;;) {
        struct pollfd wait = {.fd = pipes[0], .events = POLLIN};
        int ready = poll(&wait, 1, tick ? 100 : 1000);
        if (ready > 0) {
            char buffer[256];
            ssize_t n = read(pipes[0], buffer, sizeof buffer);
            if (n <= 0) break;
            for (ssize_t i = 0; i < n; ++i) {   // se conserva el final de la salida para explicar un fallo
                if (used + 1 >= sizeof log) { memmove(log, log + 1, sizeof log - 2); used = sizeof log - 2; }
                log[used++] = buffer[i];
            }
            log[used] = '\0';
        } else if (ready < 0 && errno != EINTR) break;
        if (tick && (interrupted = tick(context)) != 0) { kill(pid, SIGKILL); break; }
        if (time(NULL) > deadline) { timed_out = true; kill(pid, SIGKILL); break; }
    }
    close(pipes[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (interrupted) {
        fail(err, interrupted == 1 ? "Preparación detenida mientras se generaban los datos de tinta."
                                   : "Se perdió la conexión con la M2 mientras se generaban los datos de tinta.");
        goto done;
    }
    if (timed_out) {
        fail(err, "El generador de tinta tardó demasiado y se detuvo.");
        goto done;
    }
    bytes = read_file(output, &size);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !bytes || size < 1000 ||
        memcmp(bytes, "PK\x03\x04", 4) != 0) {
        char *line = strrchr(log, '\n');
        if (line && !line[1]) { *line = '\0'; line = strrchr(log, '\n'); }
        snprintf(err, XT_ERRLEN, "No pude generar los datos de tinta. %.200s", line ? line + 1 : log);
        goto done;
    }
    *zip = bytes;
    *zip_size = size;
    bytes = NULL;
    rc = 0;
done:
    free(bytes);
    unlink(image);
    unlink(key);
    unlink(output);
    rmdir(dir);
    return rc;
}
