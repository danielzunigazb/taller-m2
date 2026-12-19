#define _POSIX_C_SOURCE 200809L
#include "../src/web-laser.h"
#include "../src/web-maint.h"
#include "../src/web-color.h"
#include "../src/web-ink.h"

#include <assert.h>
#include <math.h>
#include <png.h>
#include <unistd.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct xt {
    xt_event_cb callback;
    void *context;
    const char *state;
    char task[64];
};

static atomic_bool moved, lid_open, bad_calibration, foreign, finish;
static atomic_int starts, uploads, measurements, cancels, pauses, resumes;
static atomic_bool occupied, fake_guide, fake_beep, vibrating;
static atomic_int tool_calls, ink_uploads, ink_measures, pumps;
static atomic_bool lose_link;
static double ink_px, ink_py;
enum InkFixture { NO_PRINT_HEAD, INK_READY, NO_CARTRIDGE, CAP_ON, LOW_INK, BAD_LEVEL, NO_CALIBRATION };
static atomic_int ink_fixture;

static int color_fixture(void) {
#ifdef WEB_LASER_SIM_SERVER
    const char *fixture = getenv("XTOOL_SIM_COLOR");
    if (fixture && !strcmp(fixture, "ready")) return INK_READY;
    if (fixture && !strcmp(fixture, "covered")) return CAP_ON;
#endif
    return ink_fixture;
}

static void delay(void) {
    struct timespec one_frame = {.tv_nsec = 3000000};
    nanosleep(&one_frame, NULL);
}

static void event(xt *x, const char *action, const char *task) {
    cJSON *content = cJSON_CreateObject(), *entry = cJSON_CreateObject(), *root = cJSON_CreateObject();
    cJSON_AddStringToObject(content, "action", action);
    cJSON_AddStringToObject(content, "taskId", task);
    cJSON_AddStringToObject(entry, "name", "/v1/platform/device/process");
    cJSON_AddItemToObject(entry, "content", content);
    cJSON_AddStringToObject(root, "type", "request");
    cJSON_AddStringToObject(root, "method", "NOTIFY-RECORD");
    cJSON_AddItemToArray(cJSON_AddArrayToObject(root, "data"), entry);
    if (x->callback) x->callback(root, x->context);
    cJSON_Delete(root);
}

static const char *value(const cJSON *data, const char *key) {
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, key));
}

xt *xt_open(const char *ip, int port, const char *fn, char *err) {
    (void)port; (void)fn; (void)err;
    assert(!strcmp(ip, "simulated"));
    xt *x = calloc(1, sizeof *x);
    assert(x);
    x->state = "Idle";
    return x;
}
void xt_close(xt *x) { free(x); }
int xt_token_load(const char *ip, char *out, size_t n) { (void)ip; (void)out; (void)n; return 0; }
int xt_login(xt *x, const char *token, int timeout, char *err) { (void)x; (void)token; (void)timeout; (void)err; return 0; }
void xt_set_event_cb(xt *x, xt_event_cb cb, void *user) { x->callback = cb; x->context = user; }
int xt_camera_live(xt *x, const char *name, int start, char *err) {
    (void)x; (void)name; (void)start; (void)err; return 0;
}
int xt_calib_read(xt *x, const char *sn, cJSON **out, char *err) {
    (void)x; (void)err;
    if (!strcmp(sn, "SIMULATED-PRINT")) {
        *out = cJSON_CreateObject();
        cJSON_AddNumberToObject(*out, "touch_offset_x", 1.33);
        cJSON_AddNumberToObject(*out, "touch_offset_y", -6.54);
        return 0;
    }
    assert(!strcmp(sn, "SIMULATED-10W"));
    *out = cJSON_CreateObject();
    if (!bad_calibration) {
        cJSON_AddNumberToObject(*out, "touch_offset_x", 0.07);
        cJSON_AddNumberToObject(*out, "touch_offset_y", 0.674);
    }
    cJSON_AddNumberToObject(*out, "maxZVDistance", 31.4195);
    return 0;
}
int xt_measure_at(xt *x, double px, double py, double speed, double *distance, int *code, char *err) {
    (void)speed; (void)err;
    assert(!strcmp(x->state, "Idle"));
#ifdef WEB_LASER_SIM_SERVER
    assert(isfinite(px) && isfinite(py) && px >= 0 && px <= 426 && py >= 0 && py <= 320);
#else
    assert(fabs(px - 215.93) < .001 && fabs(py - 149.526) < .001);
#endif
    assert(!lid_open);
    ++measurements;
    *distance = 21.483;
    *code = 0;
    return 0;
}
int xt_measure_at_mode(xt *x, int mode, double px, double py, double speed, double *distance, int *code, char *err) {
    (void)speed; (void)err;
    assert(mode == 0 && !strcmp(x->state, "Idle") && !lid_open);
    ink_px = px; ink_py = py;
    ++ink_measures;
    *distance = 30.5;
    *code = 0;
    return 0;
}
int xt_home(xt *x, const char *axis, int wait, char *err) {
    (void)x; (void)axis; (void)wait; (void)err; return 0;
}
int xt_goto(xt *x, double px, double py, double speed, int wait, char *err) {
    (void)x; (void)speed; (void)wait; (void)err;
    assert(px == 0 && py == 0);
    return 0;
}
int xt_upload(xt *x, int type, const char *name, const uint8_t *data, size_t n,
              xt_progress_cb cb, void *user, char *err) {
    (void)x; (void)cb; (void)user; (void)err;
    if (!strcmp(name, "gcode.zip")) {
        assert(type == 1 && n > 1000 && !memcmp(data, "PK\x03\x04", 4));
        ++ink_uploads;
        return 0;
    }
    assert(type == 1 && strcmp(name, "gcode.txt") == 0);
    assert(n == strlen((const char *)data));
#ifdef WEB_LASER_SIM_SERVER
    assert(strstr((const char *)data, "\nG0Z15.783\n"));
    puts("SIMULACIÓN: G-code con enfoque recibido; no se accede al hardware.");
    fflush(stdout);
#else
    assert(strstr((const char *)data, "G0X210Y160\nG0Z15.783\nG1X220Y160S200F2400\n"));
#endif
    ++uploads;
    return 0;
}
int xt_request(xt *x, const char *method, const char *path, const cJSON *params, const cJSON *body,
               int timeout, cJSON **response, char *err) {
    (void)method; (void)timeout; (void)err;
    if (!strcmp(path, "/v1/project/process/parameter")) {
        if (!strcmp(value(body, "workhead"), "INKJET")) {
            assert(!strcmp(value(body, "filename"), "gcode.zip") && !strcmp(value(body, "filetype"), "ZIP"));
            x->task[0] = '\0';
            x->state = "WorkReady";
            event(x, "ready", "");
            return 0;
        }
        assert(!strcmp(value(body, "workhead"), "BLUE_10W"));
        snprintf(x->task, sizeof x->task, "%s", value(body, "taskID"));
        x->state = "WorkReady";
        event(x, "ready", x->task);
        return 0;
    }
    if (!strcmp(path, "/v1/project/device/control")) {
        assert(!strcmp(value(params, "action"), "START"));
        assert(!strcmp(x->state, "WorkReady") && !lid_open && !moved);
        ++starts;
        x->state = "WorkPlay";
        event(x, "start", x->task);
        return 0;
    }
    assert(response);
    *response = cJSON_CreateObject();
    cJSON *data = cJSON_AddObjectToObject(*response, "data");
    if (!strcmp(path, "/v1/platform/device/machine-info")) cJSON_AddStringToObject(data, "deviceCode", "JS002");
    else if (!strcmp(path, "/v1/project/peripheral/lid")) cJSON_AddBoolToObject(data, "state", lid_open);
    else if (!strcmp(path, "/v1/project/peripheral/pallet")) cJSON_AddFalseToObject(data, "raiseKit_connected");
    else if (!strcmp(path, "/v1/project/peripheral/fill-light")) cJSON_AddNumberToObject(data, "brightness", 0);
    else if (!strcmp(path, "/v1/project/laser-head/get-temp")) cJSON_AddNumberToObject(data, "temp", 24);
    else if (!strcmp(path, "/v1/platform/device/config")) cJSON_AddBoolToObject(data, "beepEnable", fake_beep);
    else if (!strcmp(path, "/v1/project/inkjet/ink-status")) cJSON_AddBoolToObject(data, "status", color_fixture() != NO_CARTRIDGE);
    else if (!strcmp(path, "/v1/project/inkjet/cap-status")) cJSON_AddBoolToObject(data, "status", color_fixture() != CAP_ON);
    else if (!strcmp(path, "/v1/project/inkjet/ink-volume")) {
        cJSON_AddNumberToObject(data, "C", 100);
        cJSON_AddNumberToObject(data, "M", color_fixture() == LOW_INK ? 2 : 93);
        cJSON_AddNumberToObject(data, "Y", 100);
        if (color_fixture() != BAD_LEVEL) cJSON_AddNumberToObject(data, "K", 95);
    } else if (!strcmp(path, "/v1/project/inkjet/info")) {
        cJSON_AddBoolToObject(data, "Calibrated", color_fixture() != NO_CALIBRATION);
        cJSON_AddStringToObject(data, "TonerSN", "SIMULATED-CMYK");
    }
    else if (!strcmp(path, "/v1/project/inkjet/params")) cJSON_AddStringToObject(data, "params", "SIMULATED-KEY");
    else if (!strcmp(path, "/v1/project/device/coordinate")) {
        cJSON_AddNumberToObject(data, "x", 0);
        cJSON_AddNumberToObject(data, "y", 0);
        cJSON_AddNumberToObject(data, "z", 0);
    }
    else if (!strcmp(path, "/v1/project/laser-head/info")) {
        bool color = color_fixture() != NO_PRINT_HEAD;
        cJSON_AddStringToObject(data, "sn", color ? "SIMULATED-PRINT" : "SIMULATED-10W");
        cJSON_AddStringToObject(data, "type", color ? "PRINT" : "LASER_BLUE_10W");
        cJSON_AddStringToObject(data, "manufacture", color ? "HANYIN" : "TO");
        cJSON_AddNumberToObject(data, "workTime", 3600);
        cJSON_AddNumberToObject(data, "cleanTime", 0);
        cJSON_AddNumberToObject(data, "touchCleanTime", 0);
    } else if (!strcmp(path, "/v1/project/running/status")) {
        cJSON_AddStringToObject(data, "state", occupied ? "WorkPlay" : x->state);
        cJSON_AddFalseToObject(data, "homing_status");
        cJSON_AddFalseToObject(data, "motion_status");
    } else return 404;
    return 0;
}
int xt_pump(xt *x, int timeout) {
    (void)timeout;
    ++pumps;
    if (lose_link) return -1;
    if (atomic_exchange(&foreign, false)) event(x, "ready", "other-app");
    if (atomic_exchange(&finish, false)) {
        x->state = "Idle";
        event(x, "finish", x->task);
    }
    delay();
    return 0;
}
int xt_job_pause(xt *x, char *err) {
    (void)err; ++pauses; x->state = "WorkPause"; event(x, "pause", x->task); return 0;
}
int xt_job_resume(xt *x, char *err) {
    (void)err; ++resumes; x->state = "WorkPlay"; event(x, "resume", x->task); return 0;
}
int xt_job_cancel(xt *x, char *err) {
    (void)err; ++cancels; x->state = "Idle"; event(x, "cancel", x->task); return 0;
}

int xt_head_type(xt *x, char *type, size_t n, char *err) {
    (void)x; (void)err;
    snprintf(type, n, "LASER_BLUE_10W");
    return 0;
}
int xt_weak_laser(xt *x, int on, char *err) {
    (void)x; (void)err;
    ++tool_calls;
    fake_guide = on;
    return 0;
}
int xt_measure_height(xt *x, int wait, char *json, size_t n, char *err) {
    (void)x; (void)wait; (void)err;
    ++tool_calls;
    snprintf(json, n, "{\"info\":{\"code\":0,\"distance\":21.483}}");
    return 0;
}
int xt_vibration_interruptible(xt *x, int wait, int (*cancel)(void *), void *user,
                               char *json, size_t n, char *err) {
    (void)wait; (void)err;
    ++tool_calls;
    vibrating = true;
    for (int i = 0; i < 1000; i++) {
        if (cancel(user)) { vibrating = false; return 1; }
        delay();
    }
    (void)x;
    vibrating = false;
    snprintf(json, n, "{\"info\":{\"code\":0}}");
    return 0;
}
int xt_gyro_calibration(xt *x, char *err) { (void)x; (void)err; ++tool_calls; return 0; }
int xt_reset_clean_time(xt *x, int touch, char *err) { (void)x; (void)touch; (void)err; ++tool_calls; return 0; }
int xt_set_name(xt *x, const char *name, char *err) { (void)x; (void)name; (void)err; ++tool_calls; return 0; }
int xt_set_config(xt *x, const char *key, const cJSON *value, char *err) {
    (void)x; (void)err;
    assert(!strcmp(key, "beepEnable"));
    ++tool_calls;
    fake_beep = cJSON_IsTrue(value);
    return 0;
}

int scene_capture(xt *x, Scene *scene, char *err) {
    (void)x; (void)err;
    memset(scene->g, moved ? 255 : 0, sizeof scene->g);
    return 0;
}
double scene_diff(const Scene *a, const Scene *b) { return memcmp(a, b, sizeof *a) ? 1.0 : 0.0; }

#ifdef WEB_LASER_SIM_SERVER
xt *xt_media_channel(xt *x, char *err) {
    (void)x;
    snprintf(err, XT_ERRLEN, "el servidor de prueba no abre el canal físico");
    return NULL;
}
int xt_media_recv(xt *x, int timeout, uint8_t **payload, size_t *length, int *type) {
    (void)x; (void)timeout; (void)payload; (void)length; (void)type;
    return -1;
}
int scene_camera_jpeg(xt *x, const char *name, uint8_t **jpg, size_t *n, char *err) {
    (void)x; (void)name; (void)err;
    FILE *file = fopen("tests/data/table_strip.jpg", "rb");
    assert(file);
    assert(fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file);
    assert(size > 0);
    rewind(file);
    *jpg = malloc((size_t)size);
    assert(*jpg && fread(*jpg, 1, (size_t)size, file) == (size_t)size);
    fclose(file);
    *n = (size_t)size;
    return 0;
}
int scene_capture_jpeg(xt *x, uint8_t **jpg, size_t *n, char *err) {
    return scene_camera_jpeg(x, "far", jpg, n, err);
}
int scene_from_jpeg(const uint8_t *jpg, size_t n, Scene *scene) {
    (void)jpg; (void)n;
    memset(scene->g, 0, sizeof scene->g);
    return 0;
}
int xt_air_pump(xt *x, int value, char *err) { (void)x; (void)value; (void)err; return 0; }
int xt_smoke_fan(xt *x, int value, char *err) { (void)x; (void)value; (void)err; return 0; }
int xt_head_fan(xt *x, int value, char *err) { (void)x; (void)value; (void)err; return 0; }
#else
static LaserStatus await(WebLaser *laser, LaserPhase phase) {
    for (int i = 0; i < 700; ++i) {
        LaserStatus status = web_laser_status(laser);
        if (status.phase == phase && !status.pending) return status;
        delay();
    }
    LaserStatus got = web_laser_status(laser);
    fprintf(stderr, "esperaba %s; recibí %s: %s\n", web_laser_phase(phase), web_laser_phase(got.phase), got.message);
    exit(1);
}

static WebMaintStatus await_maint(WebMaintenance *maint) {
    for (int i = 0; i < 1600; i++) {
        WebMaintStatus status = web_maint_status(maint);
        if (!status.running) return status;
        delay();
    }
    fputs("el mantenimiento simulado no terminó\n", stderr);
    exit(1);
}

static WebColorPlan sample_color(void) {
    const uint8_t pixels[] = {210, 20, 40, 250, 200, 30};
    png_image input = {.version = PNG_IMAGE_VERSION, .width = 2, .height = 1, .format = PNG_FORMAT_RGB};
    png_alloc_size_t size = 0;
    assert(png_image_write_to_memory(&input, NULL, &size, 0, pixels, 0, NULL));
    uint8_t *file = malloc(size);
    assert(file && png_image_write_to_memory(&input, file, &size, 0, pixels, 0, NULL));
    png_image_free(&input);
    WebColorPlan plan;
    char err[XT_ERRLEN] = "";
    assert(web_color_preview(file, size, 215, 150, 30, 0, &plan, err) == 0);
    free(file);
    return plan;
}

static void test_ink_helper_search(void) {
    char found[512] = "";
    // Por omisión (y con XTOOL_INK_NATIVE=1) se usa el generador nativo, sin ayudante externo.
    unsetenv("XTOOL_INK_NATIVE");
    unsetenv("XTOOL_INK_HELPER");
    assert(web_ink_find_helper(found, sizeof found) == 0 && !strcmp(found, "@native"));
    setenv("XTOOL_INK_NATIVE", "1", 1);
    setenv("XTOOL_INK_HELPER", "tests/fake_ink_helper.py", 1);
    assert(web_ink_find_helper(found, sizeof found) == 0 && !strcmp(found, "@native"));
    unsetenv("XTOOL_INK_NATIVE");
    // Un XTOOL_INK_HELPER válido se respeta (así funciona el simulador con el ayudante de pruebas).
    assert(web_ink_find_helper(found, sizeof found) == 0 && strlen(found) > 12 &&
           !strcmp(found + strlen(found) - 18, "fake_ink_helper.py"));
    // XTOOL_INK_NATIVE=0 vuelve al ayudante con Wine: debe encontrar oracle/ink_job.py desde xtool/ (así arranca el servidor).
    setenv("XTOOL_INK_NATIVE", "0", 1);
    unsetenv("XTOOL_INK_HELPER");
    assert(web_ink_find_helper(found, sizeof found) == 0);
    assert(strlen(found) > 12 && !strcmp(found + strlen(found) - 17, "oracle/ink_job.py"));
    setenv("XTOOL_INK_HELPER", "/no/existe.py", 1);   // una ruta inválida no impide caer en las de siempre
    assert(web_ink_find_helper(found, sizeof found) == 0);
    assert(strlen(found) > 12 && !strcmp(found + strlen(found) - 17, "oracle/ink_job.py"));
    unsetenv("XTOOL_INK_HELPER");
    unsetenv("XTOOL_INK_NATIVE");
}

static void test_ink_memory(void) {
    // Sin memoria suficiente no se lanza el generador: se explica en vez de dejar que el kernel mate al servicio.
    uint8_t png[] = {0x89, 'P', 'N', 'G'};
    WebColorPlan plan = {.png = png, .size = sizeof png, .x = 100, .y = 100, .w = 190, .h = 95};
    uint8_t *zip = NULL;
    size_t zip_size = 0;
    char err[XT_ERRLEN] = "";
    setenv("XTOOL_INK_FREE_MB", "300", 1);
    assert(web_ink_generate("tests/fake_ink_helper.py", &plan, 31, 19.7, 2.3, "clave", NULL, NULL, &zip, &zip_size, err) != 0);
    assert(strstr(err, "poca memoria") && strstr(err, "XTOOL_INK_NATIVE=0"));
    plan.w = plan.h = 20;   // una imagen pequeña sí cabe con esa memoria: falla después por otro motivo, no por memoria
    err[0] = 0;
    web_ink_generate("/no/existe.py", &plan, 31, 19.7, 2.3, "clave", NULL, NULL, &zip, &zip_size, err);
    assert(!strstr(err, "poca memoria"));
    unsetenv("XTOOL_INK_FREE_MB");
    puts("test_ink_memory: avisa antes de lanzar el generador si no hay memoria");
}

static void test_ink(void) {
    test_ink_helper_search();
    test_ink_memory();
    char helper[] = "tests/fake_ink_helper.py", report[] = "/tmp/xtool-ink-report-XXXXXX";
    int fd = mkstemp(report);
    assert(fd >= 0);
    close(fd);
    setenv("FAKE_INK_REPORT", report, 1);
    WebColorPlan color = sample_color();
    assert(color.x == 200 && color.y == 142.5 && color.w == 30 && color.h == 15);
    Scene baseline = {0};
    WebLaser *laser = web_laser_new("simulated", false);
    assert(laser);
    // sin ayudante o con datos incompletos no se arma nada
    assert(web_laser_stage_ink(laser, 1, &color, &baseline, "") != 0);
    // cabezal láser puesto: se rechaza antes de mover nada
    ink_fixture = NO_PRINT_HEAD;
    int measured = ink_measures, starts0 = starts;
    assert(web_laser_stage_ink(laser, 1, &color, &baseline, helper) == 0);
    LaserStatus failed = await(laser, LASER_FAILED);
    assert(failed.ink && strstr(failed.message, "HANYIN") && ink_measures == measured && !ink_uploads);
    // cartucho con la tapa puesta
    ink_fixture = CAP_ON;
    assert(web_laser_stage_ink(laser, 2, &color, &baseline, helper) == 0);
    await(laser, LASER_FAILED);
    assert(ink_measures == measured && !ink_uploads);
    // el generador falla: ya se midió, pero no se sube nada
    ink_fixture = INK_READY;
    setenv("FAKE_INK_FAIL", "1", 1);
    assert(web_laser_stage_ink(laser, 3, &color, &baseline, helper) == 0);
    LaserStatus broken = await(laser, LASER_FAILED);
    assert(strstr(broken.message, "fallo simulado") && ink_measures == measured + 1 && !ink_uploads);
    unsetenv("FAKE_INK_FAIL");
    // la conexión se sigue atendiendo mientras el generador trabaja (si no, la M2 la cierra)
    setenv("FAKE_INK_SLEEP", "1", 1);
    int pumps0 = pumps;
    assert(web_laser_stage_ink(laser, 31, &color, &baseline, helper) == 0);
    await(laser, LASER_READY);
    assert(pumps - pumps0 >= 8 && ink_uploads == 1);
    assert(web_laser_command(laser, 31, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    ink_uploads = 0;
    // si la conexión se pierde durante la generación, no se sube nada
    setenv("FAKE_INK_SLEEP", "2", 1);
    lose_link = true;
    assert(web_laser_stage_ink(laser, 32, &color, &baseline, helper) == 0);
    LaserStatus lost = await(laser, LASER_FAILED);
    lose_link = false;
    assert(strstr(lost.message, "conexión") && !ink_uploads);
    unsetenv("FAKE_INK_SLEEP");
    // preparación completa: altura medida en el centro de la pieza con el desplazamiento del módulo
    int before_full = ink_measures;
    assert(web_laser_stage_ink(laser, 4, &color, &baseline, helper) == 0);
    LaserStatus ready = await(laser, LASER_READY);
    assert(ready.ink && fabs(ready.distance - 30.5) < .001 && ink_uploads == 1 && starts == starts0);
    assert(ink_measures == before_full + 1 && fabs(ink_px - (215 - 19.73)) < .001 && fabs(ink_py - (150 - 2.26)) < .001);
    FILE *file = fopen(report, "r");
    assert(file);
    char text[600] = "";
    assert(fread(text, 1, sizeof text - 1, file) > 0);
    fclose(file);
    cJSON *seen = cJSON_Parse(text);
    assert(seen && !strcmp(value(seen, "z"), "28.000") && !strcmp(value(seen, "off_x"), "19.730") &&
           !strcmp(value(seen, "off_y"), "2.260") && !strcmp(value(seen, "scale"), "1.0") &&
           !strcmp(value(seen, "key"), "SIMULATED-KEY"));
    assert(cJSON_GetObjectItemCaseSensitive(seen, "x")->valuedouble == 200 &&
           cJSON_GetObjectItemCaseSensitive(seen, "w")->valuedouble == 30);
    cJSON_Delete(seen);
    // no se puede iniciar con otro id ni pausar una impresión
    assert(web_laser_command(laser, 3, LASER_START) != 0);
    assert(web_laser_command(laser, 4, LASER_PAUSE) != 0 && web_laser_command(laser, 4, LASER_RESUME) != 0);
    // si algo cambia en la pieza, no inicia
    moved = true;
    assert(web_laser_command(laser, 4, LASER_START) == 0);
    await(laser, LASER_UNKNOWN);
    assert(starts == starts0);
    assert(web_laser_command(laser, 4, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    moved = false;
    // flujo normal: preparar, iniciar y terminar
    assert(web_laser_stage_ink(laser, 5, &color, &baseline, helper) == 0);
    await(laser, LASER_READY);
    assert(web_laser_command(laser, 5, LASER_START) == 0);
    await(laser, LASER_RUNNING);
    assert(starts == starts0 + 1);
    assert(web_laser_command(laser, 5, LASER_PAUSE) != 0);
    finish = true;
    LaserStatus done = await(laser, LASER_FINISHED);
    assert(done.ink && !web_laser_busy(laser));
    // otra preparación y parada
    assert(web_laser_stage_ink(laser, 6, &color, &baseline, helper) == 0);
    await(laser, LASER_READY);
    assert(web_laser_command(laser, 6, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    web_laser_free(laser);
    free(color.png);
    unlink(report);
    unsetenv("FAKE_INK_REPORT");
    ink_fixture = NO_PRINT_HEAD;
    puts("test_web_ink: bloqueos, altura en el centro con desplazamiento, paquete, inicio, sin pausa, parada y fin simulados; sin hardware");
}

static void test_maintenance(void) {
    WebMaintenance *maint = web_maint_new("simulated");
    assert(maint);
    assert(web_maint_submit(maint, "unknown", NULL, true) == 400);
    assert(web_maint_submit(maint, "distance", NULL, false) == 409);
    assert(web_maint_submit(maint, "rename", "\n", true) == 400);
    lid_open = true;
    assert(web_maint_submit(maint, "guide-on", NULL, true) == 0);
    assert(!strcmp(await_maint(maint).phase, "failed"));
    lid_open = false;
    occupied = true;
    assert(web_maint_submit(maint, "vibration", NULL, true) == 0);
    assert(!strcmp(await_maint(maint).phase, "failed"));
    assert(tool_calls == 0);
    occupied = false;
    assert(web_maint_submit(maint, "distance", NULL, true) == 0);
    assert(fabs(await_maint(maint).distance - 21.483) < 0.001);
    assert(web_maint_submit(maint, "guide-on", NULL, true) == 0);
    assert(await_maint(maint).guide_guard && web_maint_busy(maint) && fake_guide);
    assert(web_maint_submit(maint, "gyro", NULL, true) == 409);
    lid_open = true;
    assert(web_maint_submit(maint, "guide-off", NULL, false) == 0);
    assert(await_maint(maint).guide == 0 && !web_maint_busy(maint) && !fake_guide);
    lid_open = false;
    assert(web_maint_submit(maint, "vibration", NULL, true) == 0);
    for (int i = 0; i < 200 && !vibrating; i++) delay();
    assert(vibrating && web_maint_busy(maint));
    assert(web_maint_submit(maint, "clean-head", NULL, true) == 409);
    assert(web_maint_submit(maint, "stop-vibration", NULL, false) == 0);
    assert(!strcmp(await_maint(maint).phase, "done") && !vibrating);
    assert(web_maint_submit(maint, "clean-sensor", NULL, false) == 409);
    for (const char *const *action = (const char *const[]){"clean-head", "clean-sensor", "rename", "beep-off", "gyro", NULL}; *action; ++action) {
        assert(web_maint_submit(maint, *action, "M2 taller", true) == 0);
        assert(!strcmp(await_maint(maint).phase, "done"));
    }
    web_maint_free(maint);
    puts("test_web_maint: confirmación, tapa abierta, equipo ocupado, guía bloqueante, distancia, parada y limpieza simulados; sin hardware");
}

static void test_color(void) {
    const uint8_t source[] = {210, 20, 40, 255, 50, 150, 250, 128};
    png_image input = {.version = PNG_IMAGE_VERSION, .width = 2, .height = 1, .format = PNG_FORMAT_RGBA};
    png_alloc_size_t size = 0;
    assert(png_image_write_to_memory(&input, NULL, &size, 0, source, 0, NULL));
    uint8_t *file = malloc(size);
    assert(file && png_image_write_to_memory(&input, file, &size, 0, source, 0, NULL));
    png_image_free(&input);
    WebColorPlan p;
    char err[XT_ERRLEN] = "";
    assert(web_color_preview(file, size, 216, 160, 30, 0, &p, err) == 0);
    free(file);
    assert(p.x == 201 && p.y == 152.5 && p.w == 30 && p.h == 15);
    assert(p.png[24] == 8 && p.png[25] == 2); // IHDR: profundidad y tipo RGB.
    int width, height;
    uint8_t *pixels = job_image_rgba(p.png, p.size, &width, &height);
    const uint8_t expected[] = {210,20,40,255,152,202,252,255};
    assert(pixels && width == 2 && height == 1 && !memcmp(pixels, expected, sizeof expected));
    free(pixels);
    xt *device = xt_open("simulated", 0, NULL, err);
    WebColorHead head;
    const char *const issues[] = {"módulo de color", NULL, "Coloca el cartucho", "Retira la tapa", "3 %", "cuatro niveles", "calibración"};
    for (int i = NO_PRINT_HEAD; i <= NO_CALIBRATION; ++i) {
        ink_fixture = i;
        if (issues[i]) {
            assert(web_color_readiness(device, &p, &head, err) != 0);
            assert(strstr(err, issues[i]));
        }
    }
    ink_fixture = INK_READY;
    assert(web_color_readiness(device, &p, &head, err) == 0);
    assert(fabs(head.x_offset - 19.73) < .001 && fabs(head.y_offset - 2.26) < .001);
    cJSON *draft = web_color_manifest(&p, &head);
    assert(cJSON_IsFalse(cJSON_GetObjectItemCaseSensitive(draft, "paquete_para_firmware")));
    assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(draft, "altura_pendiente")));
    cJSON_Delete(draft);
    p.x = 1;
    assert(web_color_readiness(device, &p, &head, err) != 0 && strstr(err, "recorrido"));
    free(p.png);
    xt_close(device);
    puts("test_web_color: RGB8 y transparencia; bloqueos por cabezal, cartucho, tapa, tinta, calibración y recorrido OK");
}

int main(void) {
    char log_path[] = "/tmp/xtool-jobs-test-XXXXXX";
    int log_fd = mkstemp(log_path);
    assert(log_fd >= 0);
    close(log_fd);
    setenv("XTOOL_JOB_LOG", log_path, 1);
    char gcode[] = "# JS002 HEAD\nG0X210Y160\nG1X220Y160S200F2400\nG1 Z0 F1200 S0\n";
    WebPlan plan = {.gcode = gcode, .process = {JOB_ENGRAVE, 20, 40, 1, 0.1}, .x = 216, .y = 160};
    Scene baseline = {0};
    WebLaser *laser = web_laser_new("simulated", false);
    assert(laser);
    assert(web_laser_command(laser, 1, LASER_START) != 0);
    lid_open = true;
    assert(web_laser_stage(laser, 1, &plan, &baseline) == 0);
    await(laser, LASER_FAILED);
    assert(!uploads && !starts && !measurements);
    lid_open = false;
    bad_calibration = true;
    assert(web_laser_stage(laser, 2, &plan, &baseline) == 0);
    await(laser, LASER_FAILED);
    assert(!uploads && !measurements);
    bad_calibration = false;
    assert(web_laser_stage(laser, 3, &plan, &baseline) == 0);
    assert(fabs(await(laser, LASER_READY).distance - 21.483) < .001);
    assert(uploads == 1 && measurements == 1 && !starts);
    assert(web_laser_command(laser, 2, LASER_START) != 0);
    moved = true;
    assert(web_laser_command(laser, 3, LASER_START) == 0);
    await(laser, LASER_UNKNOWN);
    assert(!starts);
    assert(web_laser_command(laser, 3, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    moved = false;
    assert(web_laser_stage(laser, 4, &plan, &baseline) == 0);
    await(laser, LASER_READY);
    foreign = true;
    await(laser, LASER_UNKNOWN);
    assert(web_laser_command(laser, 4, LASER_START) != 0);
    assert(web_laser_command(laser, 4, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    assert(web_laser_stage(laser, 5, &plan, &baseline) == 0);
    await(laser, LASER_READY);
    assert(web_laser_command(laser, 5, LASER_START) == 0);
    await(laser, LASER_RUNNING);
    assert(web_laser_command(laser, 5, LASER_PAUSE) == 0);
    await(laser, LASER_PAUSED);
    assert(web_laser_command(laser, 5, LASER_RESUME) == 0);
    await(laser, LASER_RUNNING);
    assert(web_laser_command(laser, 5, LASER_STOP) == 0);
    await(laser, LASER_STOPPED);
    assert(starts == 1 && pauses == 1 && resumes == 1 && cancels == 3);
    assert(web_laser_stage(laser, 6, &plan, &baseline) == 0);
    await(laser, LASER_READY);
    assert(web_laser_command(laser, 6, LASER_START) == 0);
    await(laser, LASER_RUNNING);
    finish = true;
    await(laser, LASER_FINISHED);
    assert(!web_laser_busy(laser));
    web_laser_free(laser);
    {   // El registro conserva el trabajo 6 con sus ajustes, de la preparación al final.
        FILE *log = fopen(log_path, "r");
        assert(log);
        char line[1024];
        int six = 0, started = 0, ended = 0;
        while (fgets(line, sizeof line, log)) {
            cJSON *entry = cJSON_Parse(line);
            assert(entry);
            if (cJSON_GetObjectItemCaseSensitive(entry, "plan")->valuedouble == 6) {
                ++six;
                const char *phase = cJSON_GetObjectItemCaseSensitive(entry, "fase")->valuestring;
                started += !strcmp(phase, "running");
                ended += !strcmp(phase, "finished");
                assert(cJSON_GetObjectItemCaseSensitive(entry, "potencia_pct")->valuedouble == 20);
                assert(cJSON_GetObjectItemCaseSensitive(entry, "rapidez_mm_s")->valuedouble == 40);
                assert(!strcmp(cJSON_GetObjectItemCaseSensitive(entry, "modo")->valuestring, "grabado"));
            }
            cJSON_Delete(entry);
        }
        fclose(log);
        unlink(log_path);
        assert(six >= 4 && started == 1 && ended == 1);
    }
    puts("test_web_laser: enfoque, archivo con Z, revisión, inicio, pausa, reanudación, parada y fin simulados; sin hardware");
    test_ink();
    test_maintenance();
    test_color();
    return 0;
}
#endif
