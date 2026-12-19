#define _POSIX_C_SOURCE 200809L
#include "web-laser.h"
#include "web-ink.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { COMMAND_NONE = -1, COMMAND_STAGE = 4, COMMAND_STAGE_INK = 5 };

struct WebLaser {
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    const char *ip;
    bool stop_live, quit, cancel_requested;
    int command;
    LaserStatus status;
    WebPlan plan;
    Scene approved;
    xt *device;
    char task[17], head[64];
    bool ink;
    WebColorPlan ink_plan;
    char helper[512];
    LaserPhase logged;
    unsigned long logged_plan;
    time_t prepared_at, start_requested_at;
    bool ready_seen, external_ready, owns_slot;
};

static const cJSON *field(const cJSON *obj, const char *key) { return cJSON_GetObjectItemCaseSensitive(obj, key); }
static const char *str(const cJSON *obj, const char *key) {
    const cJSON *item = field(obj, key);
    return cJSON_IsString(item) ? item->valuestring : "";
}
static bool equal(const char *a, const char *b) { return strcmp(a, b) == 0; }

xt *web_m2_open(const char *ip, cJSON **info_out, char err[XT_ERRLEN]) {
    xt *device = xt_open(ip, XT_DEFAULT_PORT, "instruction", err);
    if (!device) return NULL;
    char token[512] = "";
    xt_token_load(ip, token, sizeof token);
    int rc = xt_login(device, token[0] ? token : NULL, 5000, err);
    cJSON *info = NULL;
    if (rc == 0) {
        rc = xt_request(device, "GET", "/v1/platform/device/machine-info", NULL, NULL, 5000, &info, err);
        if (!rc && !equal(str(field(info, "data"), "deviceCode"), "JS002")) {
            snprintf(err, XT_ERRLEN, "La máquina conectada no es una xTool M2 (JS002).");
            rc = -1;
        }
    }
    if (rc) {
        cJSON_Delete(info);
        xt_close(device);
        return NULL;
    }
    if (info_out) *info_out = info;
    else cJSON_Delete(info);
    return device;
}

static int device_state(xt *device, const char *expected, bool at_rest, char err[XT_ERRLEN]) {
    cJSON *status = NULL;
    int rc = xt_request(device, "GET", "/v1/project/running/status", NULL, NULL, 3000, &status, err);
    const cJSON *job = field(status, "data");
    bool matches = rc == 0 && equal(str(job, "state"), expected);
    if (matches && at_rest)
        matches = cJSON_IsFalse(field(job, "homing_status")) && cJSON_IsFalse(field(job, "motion_status"));
    cJSON_Delete(status);
    return rc ? -1 : matches ? 1 : 0;
}

bool web_m2_idle(xt *device, char err[XT_ERRLEN]) {
    return device_state(device, "Idle", true, err) == 1;
}

bool web_m2_closed(xt *device, char err[XT_ERRLEN]) {
    cJSON *lid = NULL;
    int rc = xt_request(device, "GET", "/v1/project/peripheral/lid", NULL, NULL, 3000, &lid, err);
    bool closed = rc == 0 && cJSON_IsFalse(field(field(lid, "data"), "state"));
    cJSON_Delete(lid);
    return closed;
}

const char *web_laser_phase(LaserPhase phase) {
    static const char *const names[] = {"idle", "preparing", "ready", "starting", "running",
        "paused", "stopping", "stopped", "finished", "failed", "unknown"};
    return names[phase];
}

static bool active(LaserPhase phase) {
    return phase == LASER_PREPARING || phase == LASER_READY || phase == LASER_STARTING ||
        phase == LASER_RUNNING || phase == LASER_PAUSED || phase == LASER_STOPPING || phase == LASER_UNKNOWN;
}

LaserStatus web_laser_status(WebLaser *laser) {
    pthread_mutex_lock(&laser->mutex);
    LaserStatus view = laser->status;
    pthread_mutex_unlock(&laser->mutex);
    return view;
}

bool web_laser_busy(WebLaser *laser) {
    LaserStatus view = web_laser_status(laser);
    return active(view.phase) || view.pending;
}

// Registro de trabajos: una línea JSON por cambio de fase, para poder citar qué se ejecutó y cuándo.
// Ruta: $XTOOL_JOB_LOG, o ~/.local/state/xtool/jobs.jsonl. XTOOL_JOB_LOG=off lo desactiva.
static void record(WebLaser *laser) {
    const char *custom = getenv("XTOOL_JOB_LOG"), *home = getenv("HOME");
    char path[512];
    if (custom && equal(custom, "off")) return;
    if (custom && *custom) snprintf(path, sizeof path, "%s", custom);
    else if (home && *home) {
        snprintf(path, sizeof path, "%s/.local/state/xtool", home);
        if (mkdir(path, 0700) && errno != EEXIST) {
            snprintf(path, sizeof path, "%s/.local/state", home);
            mkdir(path, 0700);
            snprintf(path, sizeof path, "%s/.local/state/xtool", home);
            mkdir(path, 0700);
        }
        snprintf(path, sizeof path, "%s/.local/state/xtool/jobs.jsonl", home);
    } else return;
    pthread_mutex_lock(&laser->mutex);
    LaserStatus s = laser->status;
    double seconds = laser->plan.seconds, x = laser->plan.x, y = laser->plan.y;
    bool repeated = s.phase == laser->logged && s.plan_id == laser->logged_plan;
    laser->logged = s.phase;
    laser->logged_plan = s.plan_id;
    pthread_mutex_unlock(&laser->mutex);
    if (repeated || s.phase == LASER_IDLE) return;
    static const char *const modes[] = {"marca", "grabado", "corte"};
    char when[40];
    time_t now = time(NULL);
    struct tm tm;
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S%z", localtime_r(&now, &tm));
    cJSON *line = cJSON_CreateObject();
    if (!line) return;
    cJSON_AddStringToObject(line, "hora", when);
    cJSON_AddNumberToObject(line, "plan", (double)s.plan_id);
    cJSON_AddStringToObject(line, "fase", web_laser_phase(s.phase));
    cJSON_AddStringToObject(line, "modo", s.ink ? "color" : s.process.mode >= 0 && s.process.mode <= 2 ? modes[s.process.mode] : "?");
    cJSON_AddNumberToObject(line, "potencia_pct", s.process.power_pct);
    cJSON_AddNumberToObject(line, "rapidez_mm_s", s.process.speed_mms);
    cJSON_AddNumberToObject(line, "pasadas", s.process.passes);
    cJSON_AddNumberToObject(line, "grosor_mm", s.process.thickness);
    cJSON_AddNumberToObject(line, "duracion_estimada_s", seconds);
    cJSON_AddNumberToObject(line, "centro_x_mm", x);
    cJSON_AddNumberToObject(line, "centro_y_mm", y);
    cJSON_AddNumberToObject(line, "distancia_medida_mm", s.distance);
    cJSON_AddStringToObject(line, "mensaje", s.message);
    char *text = cJSON_PrintUnformatted(line);
    cJSON_Delete(line);
    if (!text) return;
    FILE *file = fopen(path, "a");
    if (file) {
        fprintf(file, "%s\n", text);
        fclose(file);
    }
    cJSON_free(text);
}

static void publish(WebLaser *laser, LaserPhase phase, const char *message) {
    pthread_mutex_lock(&laser->mutex);
    laser->status.phase = phase;
    snprintf(laser->status.message, sizeof laser->status.message, "%s", message);
    pthread_mutex_unlock(&laser->mutex);
    record(laser);
}

static void process_event(const cJSON *event, void *context) {
    WebLaser *laser = context;
    if (equal(str(event, "type"), "request")) {
        const cJSON *machine = field(field(event, "data"), "/v1/platform/device/state");
        LaserPhase phase = web_laser_status(laser).phase;
        if (equal(str(machine, "mode"), "Idle") &&
            (phase == LASER_RUNNING || phase == LASER_PAUSED))
            publish(laser, LASER_UNKNOWN, "La M2 volvió a reposo sin confirmar el resultado de este trabajo.");
    }
    if (!equal(str(event, "method"), "NOTIFY-RECORD")) return;
    const cJSON *entry;
    cJSON_ArrayForEach(entry, field(event, "data")) {
        if (!equal(str(entry, "name"), "/v1/platform/device/process")) continue;
        const cJSON *content = field(entry, "content");
        const char *action = str(content, "action"), *id = str(content, "taskId");
        // El láser identifica su trabajo con un taskId propio; el de tinta se carga con taskId vacío.
        bool ours = laser->ink ? !*id : (*id && equal(laser->task, id));
        if (!ours) {
            if (*id && (equal(action, "ready") || equal(action, "start"))) laser->external_ready = true;
            continue;
        }
        if (equal(action, "ready")) laser->ready_seen = true;
        else if (equal(action, "start") || equal(action, "resume"))
            publish(laser, LASER_RUNNING, "La M2 está procesando el trabajo.");
        else if (equal(action, "pause")) publish(laser, LASER_PAUSED, "Trabajo en pausa.");
        else if (equal(action, "finish")) {
            laser->owns_slot = false;
            publish(laser, LASER_FINISHED, "La M2 informó que terminó. Comprueba el resultado en la pieza.");
        } else if (equal(action, "cancel")) {
            laser->owns_slot = false;
            publish(laser, LASER_STOPPED, "La M2 confirmó la cancelación.");
        }
    }
}

static bool cancelled(WebLaser *laser) {
    pthread_mutex_lock(&laser->mutex);
    bool stop = laser->cancel_requested || laser->quit;
    pthread_mutex_unlock(&laser->mutex);
    return stop;
}

static void disconnect(WebLaser *laser) {
    if (laser->device) xt_close(laser->device);
    laser->device = NULL;
}

static bool new_task(char out[17]) {
    unsigned char bytes[8];
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, bytes, sizeof bytes);
    close(fd);
    if (n != sizeof bytes) return false;
    for (unsigned i = 0; i < sizeof bytes; ++i) snprintf(out + 2 * i, 3, "%02x", bytes[i]);
    return true;
}

static bool head_serial(xt *device, char serial[64], char make[8], char err[XT_ERRLEN]) {
    cJSON *reply = NULL;
    int rc = xt_request(device, "GET", "/v1/project/laser-head/info", NULL, NULL, 3000, &reply, err);
    const cJSON *head = field(reply, "data");
    const char *sn = str(head, "sn"), *m = str(head, "manufacture");
    bool ok = !rc && equal(str(head, "type"), "LASER_BLUE_10W") && *sn && strlen(sn) < 64 &&
        (equal(m, "TO") || equal(m, "COS"));
    if (ok) {
        snprintf(serial, 64, "%s", sn);
        snprintf(make, 8, "%s", m);
    }
    cJSON_Delete(reply);
    return ok;
}

static bool stock_bed(xt *device, char err[XT_ERRLEN]) {
    cJSON *pallet = NULL;
    int rc = xt_request(device, "GET", "/v1/project/peripheral/pallet", NULL, NULL, 3000, &pallet, err);
    bool plain = !rc && cJSON_IsFalse(field(field(pallet, "data"), "raiseKit_connected"));
    cJSON_Delete(pallet);
    return plain;
}

static bool scene_ok(WebLaser *laser, char err[XT_ERRLEN]) {
    if (laser->stop_live) {
        char ignored[XT_ERRLEN];
        xt_camera_live(laser->device, "far", 0, ignored);
    }
    Scene fresh;
    if (scene_capture(laser->device, &fresh, err)) return false;
    // Un umbral menor que el de revisión evita usar aquella detección como única autorización.
    if (scene_diff(&laser->approved, &fresh) > 0.02) {
        snprintf(err, XT_ERRLEN, "La posición del material cambió. Vuelve a colocar y revisar.");
        return false;
    }
    return true;
}

static int focus(WebLaser *laser, double *distance, char err[XT_ERRLEN]) {
    char make[8] = "";
    if (!head_serial(laser->device, laser->head, make, err) || !stock_bed(laser->device, err)) {
        snprintf(err, XT_ERRLEN, "Se requiere el láser azul de 10 W y la base sin elevador.");
        return -1;
    }
    cJSON *cal = NULL;
    int rc = xt_calib_read(laser->device, laser->head, &cal, err);
    const cJSON *dx = field(cal, "touch_offset_x"), *dy = field(cal, "touch_offset_y");
    const cJSON *maxz = field(cal, "maxZVDistance");
    double x = laser->plan.x, y = laser->plan.y, limit = 0;
    bool calibrated = !rc && cJSON_IsNumber(dx) && cJSON_IsNumber(dy) && cJSON_IsNumber(maxz) &&
        isfinite(dx->valuedouble) && fabs(dx->valuedouble) < 6 &&
        isfinite(dy->valuedouble) && fabs(dy->valuedouble) < 6 &&
        maxz->valuedouble >= 15 && maxz->valuedouble <= 40;
    if (calibrated) {
        x -= (equal(make, "COS") ? 0.5 : 0) + dx->valuedouble;
        y -= (equal(make, "COS") ? 3.3 : 9.8) + dy->valuedouble;
        limit = maxz->valuedouble;
    }
    cJSON_Delete(cal);
    if (!calibrated || x < 0 || x > 426 || y < 0 || y > 320) {
        snprintf(err, XT_ERRLEN, "Falta la calibración de enfoque o el punto no queda al alcance del sensor.");
        return -1;
    }
    if (cancelled(laser) || !web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err)) {
        snprintf(err, XT_ERRLEN, "La M2 debe estar en reposo con la tapa cerrada antes de medir.");
        return -1;
    }
    int code = -1;
    rc = xt_measure_at(laser->device, x, y, 35, distance, &code, err);
    // La cámara compara con el cabezal aparcado, igual que en la foto aprobada.
    if (!web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err) ||
        xt_goto(laser->device, 0, 0, 3000, 15000, err) ||
        !web_m2_idle(laser->device, err)) {
        snprintf(err, XT_ERRLEN, "No pude verificar que el cabezal regresara al origen con el láser apagado.");
        return -1;
    }
    if (rc || code != 0 || !isfinite(*distance) || *distance < 5.7 || *distance > limit + 0.5) {
        snprintf(err, XT_ERRLEN, "No se obtuvo una distancia válida. Revisa la superficie bajo el centro.");
        return -1;
    }
    return 0;
}

static char *with_focus(const WebPlan *plan, double distance, char err[XT_ERRLEN]) {
    const char *first = strstr(plan->gcode, "\nG0X");
    const char *end = first ? strchr(first + 1, '\n') : NULL;
    if (!end) return NULL;
    char command[48];
    int n = snprintf(command, sizeof command, "G0Z%.3f\n", distance - 5.7);
    if (n < 0 || (size_t)n >= sizeof command) return NULL;
    size_t prefix = (size_t)(end - plan->gcode) + 1;
    char *gcode = malloc(strlen(plan->gcode) + (size_t)n + 1);
    if (!gcode) return NULL;
    memcpy(gcode, plan->gcode, prefix);
    memcpy(gcode + prefix, command, (size_t)n);
    strcpy(gcode + prefix + (size_t)n, end + 1);
    const double box[] = {0, 0, BED_W, BED_H};
    if (!gcode_lint(gcode, box, job_max_power(plan->process.mode) * 10,
                    job_min_speed(plan->process.mode) * 60, job_max_speed() * 60, err, XT_ERRLEN))
        return gcode;
    free(gcode);
    return NULL;
}

static int set_job(WebLaser *laser, char err[XT_ERRLEN]) {
    cJSON *params = cJSON_CreateObject();
    if (!params) return -1;
    bool ok = cJSON_AddStringToObject(params, "taskID", laser->task) &&
        cJSON_AddStringToObject(params, "filetype", "TXT") &&
        cJSON_AddStringToObject(params, "filename", "gcode.txt") &&
        cJSON_AddStringToObject(params, "mode", "MOTOR") &&
        cJSON_AddStringToObject(params, "type", "PROCESS") &&
        cJSON_AddStringToObject(params, "workhead", "BLUE_10W") &&
        cJSON_AddStringToObject(params, "processMode", "PLANE") &&
        cJSON_AddNumberToObject(params, "thickness", laser->plan.process.thickness) &&
        cJSON_AddBoolToObject(params, "raiseKit", 0);
    int rc = ok ? xt_request(laser->device, "PUT", "/v1/project/process/parameter", NULL, params, 10000, NULL, err) : -1;
    cJSON_Delete(params);
    return rc;
}

static void stage(WebLaser *laser) {
    char err[XT_ERRLEN] = "";
    disconnect(laser);
    laser->ready_seen = laser->external_ready = laser->owns_slot = false;
    laser->prepared_at = laser->start_requested_at = 0;
    laser->head[0] = laser->task[0] = '\0';
    laser->device = web_m2_open(laser->ip, NULL, err);
    if (!laser->device) {
        publish(laser, LASER_FAILED, "No pude conectar con la M2.");
        return;
    }
    xt_set_event_cb(laser->device, process_event, laser);
    if (!web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err)) {
        publish(laser, LASER_FAILED, "La M2 debe estar en reposo y con la tapa cerrada.");
        return;
    }
    double distance = 0;
    if (!scene_ok(laser, err) || focus(laser, &distance, err) || !scene_ok(laser, err)) {
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED, *err ? err : "No pude comprobar la mesa.");
        return;
    }
    if (cancelled(laser)) {
        publish(laser, LASER_STOPPED, "Preparación detenida antes de enviar el trabajo.");
        return;
    }
    if (laser->external_ready || !web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err)) {
        publish(laser, LASER_FAILED, "El estado cambió durante la preparación. No se cargó el trabajo.");
        return;
    }
    char *gcode = with_focus(&laser->plan, distance, err);
    if (!gcode || !new_task(laser->task)) {
        free(gcode);
        publish(laser, LASER_FAILED, *err ? err : "No pude incorporar el enfoque al trazado.");
        return;
    }
    int rc = xt_upload(laser->device, 1, "gcode.txt", (const uint8_t *)gcode, strlen(gcode), NULL, NULL, err);
    free(gcode);
    if (rc || cancelled(laser) || laser->external_ready) {
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED, "No se armó ningún trabajo desde Taller M2.");
        return;
    }
    rc = set_job(laser, err);
    for (int i = 0; !rc && !laser->ready_seen && !laser->external_ready && i < 25; ++i)
        if (xt_pump(laser->device, 200) < 0) rc = -1;
    if (rc || !laser->ready_seen || laser->external_ready ||
        device_state(laser->device, "WorkReady", true, err) != 1 || laser->external_ready) {
        publish(laser, LASER_UNKNOWN, "No pude confirmar la carga. No reintentes a ciegas; comprueba la M2 o pulsa Parar.");
        return;
    }
    laser->owns_slot = true;
    laser->prepared_at = time(NULL);
    pthread_mutex_lock(&laser->mutex);
    laser->status.distance = distance;
    pthread_mutex_unlock(&laser->mutex);
    publish(laser, LASER_READY, "Enfoque medido y trabajo preparado. El láser sigue apagado.");
}


// ------------------------------------------------------------------ impresión a color
static int fetch_sdk_key(xt *device, char *key, size_t size, char err[XT_ERRLEN]) {
    cJSON *request = cJSON_CreateObject(), *reply = NULL;
    if (!request || !cJSON_AddStringToObject(request, "keys", "")) { cJSON_Delete(request); return -1; }
    int rc = xt_request(device, "GET", "/v1/project/inkjet/params", NULL, request, 5000, &reply, err);
    cJSON_Delete(request);
    const char *params = cJSON_GetStringValue(field(field(reply, "data"), "params"));
    if (!params) params = cJSON_GetStringValue(field(reply, "params"));
    bool ok = !rc && params && *params && strlen(params) < size;
    if (ok) snprintf(key, size, "%s", params);
    else snprintf(err, XT_ERRLEN, "No pude leer la clave del cabezal de color.");
    cJSON_Delete(reply);
    return ok ? 0 : -1;
}

static int ink_height(WebLaser *laser, const WebColorHead *head, double *distance, char err[XT_ERRLEN]) {
    const WebColorPlan *plan = &laser->ink_plan;
    double x = plan->x + plan->w / 2 - head->x_offset, y = plan->y + plan->h / 2 - head->y_offset;
    if (x < 0 || x > 426 || y < 0 || y > 320) {
        snprintf(err, XT_ERRLEN, "El centro de la pieza no queda al alcance del sensor con el desplazamiento del módulo.");
        return -1;
    }
    if (cancelled(laser) || !web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err)) {
        snprintf(err, XT_ERRLEN, "La M2 debe estar en reposo con la tapa cerrada antes de medir.");
        return -1;
    }
    int code = -1;
    int rc = xt_measure_at_mode(laser->device, 0, x, y, 35, distance, &code, err);
    if (!web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err) ||
        xt_goto(laser->device, 0, 0, 3000, 15000, err) || !web_m2_idle(laser->device, err)) {
        snprintf(err, XT_ERRLEN, "No pude verificar que el cabezal regresara al origen.");
        return -1;
    }
    if (rc || code != 0 || !isfinite(*distance) || *distance < 20 || *distance > 40) {
        snprintf(err, XT_ERRLEN, "Altura no válida (%.1f mm). Comprueba que la tapa del cartucho esté retirada y que la pieza esté plana.",
                 isfinite(*distance) ? *distance : 0);
        return -1;
    }
    return 0;
}

static int set_ink_job(WebLaser *laser, char err[XT_ERRLEN]) {
    cJSON *params = cJSON_CreateObject();
    if (!params) return -1;
    bool ok = cJSON_AddStringToObject(params, "taskID", "") && cJSON_AddStringToObject(params, "workhead", "INKJET") &&
        cJSON_AddStringToObject(params, "processMode", "PLANE") && cJSON_AddStringToObject(params, "type", "PROCESS") &&
        cJSON_AddStringToObject(params, "mode", "MOTOR") && cJSON_AddStringToObject(params, "filetype", "ZIP") &&
        cJSON_AddStringToObject(params, "filename", "gcode.zip");
    int rc = ok ? xt_request(laser->device, "PUT", "/v1/project/process/parameter", NULL, params, 60000, NULL, err) : -1;
    cJSON_Delete(params);
    return rc;
}

// Mientras el generador trabaja (varios segundos) hay que seguir atendiendo la conexión: sin latidos la M2 la cierra.
static int ink_tick(void *context) {
    WebLaser *laser = context;
    if (cancelled(laser)) return 1;
    return xt_pump(laser->device, 50) < 0 ? 2 : 0;
}

static void stage_ink(WebLaser *laser) {
    char err[XT_ERRLEN] = "";
    disconnect(laser);
    laser->ready_seen = laser->external_ready = laser->owns_slot = false;
    laser->prepared_at = laser->start_requested_at = 0;
    laser->head[0] = laser->task[0] = '\0';
    laser->device = web_m2_open(laser->ip, NULL, err);
    if (!laser->device) {
        publish(laser, LASER_FAILED, "No pude conectar con la M2.");
        return;
    }
    xt_set_event_cb(laser->device, process_event, laser);
    WebColorHead head;
    if (!web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err)) {
        publish(laser, LASER_FAILED, "La M2 debe estar en reposo y con la tapa cerrada.");
        return;
    }
    if (!scene_ok(laser, err) || web_color_readiness(laser->device, &laser->ink_plan, &head, err)) {
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED, *err ? err : "No pude comprobar el módulo de color.");
        return;
    }
    snprintf(laser->head, sizeof laser->head, "%s", head.head_serial);
    publish(laser, LASER_PREPARING, "Midiendo la altura sobre el centro de la pieza…");
    double distance = 0;
    if (ink_height(laser, &head, &distance, err)) {
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED, err);
        return;
    }
    double z = (distance < 31.5 ? distance : 31.5) - 2.5;
    char key[2048];
    if (fetch_sdk_key(laser->device, key, sizeof key, err)) {
        publish(laser, LASER_FAILED, err);
        return;
    }
    publish(laser, LASER_PREPARING, "Generando los datos de tinta; puede tardar unos segundos…");
    uint8_t *zip = NULL;
    size_t zip_size = 0;
    if (web_ink_generate(laser->helper, &laser->ink_plan, z, head.x_offset, head.y_offset, key, ink_tick, laser,
                         &zip, &zip_size, err)) {
        publish(laser, LASER_FAILED, err);
        return;
    }
    // Tras la generación se vuelve a comprobar todo: la espera pudo ser larga.
    WebColorHead again;
    if (cancelled(laser) || !web_m2_idle(laser->device, err) || !web_m2_closed(laser->device, err) ||
        web_color_readiness(laser->device, &laser->ink_plan, &again, err) || strcmp(again.head_serial, head.head_serial) ||
        !scene_ok(laser, err) || laser->external_ready) {
        free(zip);
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED,
                *err ? err : "El estado cambió durante la preparación. No se cargó el trabajo.");
        return;
    }
    int rc = xt_home(laser->device, "ALL", 40000, err);
    if (!rc) rc = xt_upload(laser->device, 1, "gcode.zip", zip, zip_size, NULL, NULL, err);
    free(zip);
    if (rc || cancelled(laser) || laser->external_ready) {
        publish(laser, cancelled(laser) ? LASER_STOPPED : LASER_FAILED, "No se armó ningún trabajo de color desde Taller M2.");
        return;
    }
    rc = set_ink_job(laser, err);
    for (int i = 0; !rc && i < 40 && !laser->external_ready; ++i) {
        if (device_state(laser->device, "WorkReady", true, err) == 1) break;
        if (xt_pump(laser->device, 250) < 0) rc = -1;
    }
    if (rc || laser->external_ready || device_state(laser->device, "WorkReady", true, err) != 1) {
        publish(laser, LASER_UNKNOWN, "No pude confirmar la carga. No reintentes a ciegas; comprueba la M2 o pulsa Parar.");
        return;
    }
    laser->owns_slot = true;
    laser->prepared_at = time(NULL);
    pthread_mutex_lock(&laser->mutex);
    laser->status.distance = distance;
    pthread_mutex_unlock(&laser->mutex);
    publish(laser, LASER_READY, "Altura medida y color preparado. La tinta aún no se ha expulsado.");
}

static int start_request(xt *device, char err[XT_ERRLEN]) {
    cJSON *params = cJSON_CreateObject();
    int rc = -1;
    if (params && cJSON_AddStringToObject(params, "action", "START"))
        rc = xt_request(device, "POST", "/v1/project/device/control", params, NULL, 5000, NULL, err);
    cJSON_Delete(params);
    return rc;
}

static bool ink_unchanged(WebLaser *laser, char err[XT_ERRLEN]) {
    WebColorHead head;
    return !web_color_readiness(laser->device, &laser->ink_plan, &head, err) && !strcmp(head.head_serial, laser->head);
}

static void start(WebLaser *laser) {
    char err[XT_ERRLEN] = "", serial[64] = "", make[8] = "";
    time_t now = time(NULL);
    if (laser->ink) {
        if (!laser->device || laser->external_ready || !laser->owns_slot || !laser->prepared_at ||
            now < laser->prepared_at || now - laser->prepared_at > 180 ||
            device_state(laser->device, "WorkReady", true, err) != 1 || !web_m2_closed(laser->device, err) ||
            !ink_unchanged(laser, err) || !scene_ok(laser, err) ||
            device_state(laser->device, "WorkReady", true, err) != 1 || !web_m2_closed(laser->device, err) ||
            !ink_unchanged(laser, err) || laser->external_ready) {
            publish(laser, LASER_UNKNOWN, *err ? err : "No se puede iniciar: cambió la máquina, el módulo o la pieza. Para y vuelve a preparar.");
            return;
        }
        if (cancelled(laser)) return;
        laser->start_requested_at = time(NULL);
        if (start_request(laser->device, err))
            publish(laser, LASER_UNKNOWN, "No se confirmó el inicio. No lo repitas; comprueba físicamente la M2.");
        else if (web_laser_status(laser).phase == LASER_STARTING)
            publish(laser, LASER_STARTING, "Inicio aceptado; esperando confirmación de la M2.");
        return;
    }
    if (!laser->device || laser->external_ready || !laser->owns_slot || !laser->prepared_at ||
        now < laser->prepared_at || now - laser->prepared_at > 180 ||
        device_state(laser->device, "WorkReady", true, err) != 1 ||
        !web_m2_closed(laser->device, err) ||
        !head_serial(laser->device, serial, make, err) || !equal(serial, laser->head) ||
        !stock_bed(laser->device, err) || !scene_ok(laser, err) ||
        device_state(laser->device, "WorkReady", true, err) != 1 ||
        !head_serial(laser->device, serial, make, err) || !equal(serial, laser->head) ||
        !web_m2_closed(laser->device, err) || laser->external_ready) {
        publish(laser, LASER_UNKNOWN, *err ? err : "No se puede iniciar: cambió la máquina o el cabezal. Para y vuelve a preparar.");
        return;
    }
    if (cancelled(laser)) return;
    laser->start_requested_at = time(NULL);
    int rc = start_request(laser->device, err);
    if (rc) publish(laser, LASER_UNKNOWN, "No se confirmó el inicio. No lo repitas; comprueba físicamente la M2.");
    else if (web_laser_status(laser).phase == LASER_STARTING)
        publish(laser, LASER_STARTING, "Inicio aceptado; esperando confirmación de la M2.");
}

static void stop(WebLaser *laser) {
    char err[XT_ERRLEN] = "";
    LaserPhase previous = web_laser_status(laser).phase;
    if (previous == LASER_STOPPED || previous == LASER_FINISHED || previous == LASER_FAILED) return;
    publish(laser, LASER_STOPPING, "Enviando la orden de parada…");
    if (!laser->device) laser->device = web_m2_open(laser->ip, NULL, err);
    if (laser->device && web_m2_idle(laser->device, err)) {
        publish(laser, LASER_STOPPED, "La M2 ya está en reposo.");
        return;
    }
    if (!laser->device || xt_job_cancel(laser->device, err)) {
        disconnect(laser);
        publish(laser, LASER_UNKNOWN, "No se confirmó la parada por software. Si sigue funcionando, abre la tapa o usa el paro físico.");
        return;
    }
    if (web_laser_status(laser).phase == LASER_STOPPING) {
        if (web_m2_idle(laser->device, err)) publish(laser, LASER_STOPPED, "Parada aceptada; la M2 está en reposo.");
        else publish(laser, LASER_UNKNOWN, "Parada aceptada, pero falta confirmar que la M2 se detuvo. Comprueba la máquina.");
    }
}

static void pause_or_resume(WebLaser *laser, int command) {
    bool resume = command == LASER_RESUME;
    char err[XT_ERRLEN] = "";
    if (!laser->device || !laser->owns_slot || laser->external_ready ||
        device_state(laser->device, resume ? "WorkPause" : "WorkPlay", false, err) != 1 ||
        (resume && (!web_m2_closed(laser->device, err) || cancelled(laser)))) {
        publish(laser, LASER_UNKNOWN, "El estado cambió y no se aplicó el mando. Comprueba la M2 o pulsa Parar.");
        return;
    }
    int rc = resume ? xt_job_resume(laser->device, err) : xt_job_pause(laser->device, err);
    if (rc) publish(laser, LASER_UNKNOWN, "La M2 no confirmó el mando. Comprueba su estado.");
    else if (web_laser_status(laser).phase == (resume ? LASER_PAUSED : LASER_RUNNING)) {
        if (device_state(laser->device, resume ? "WorkPlay" : "WorkPause", false, err) == 1)
            publish(laser, resume ? LASER_RUNNING : LASER_PAUSED, resume ? "Trabajo reanudado." : "Trabajo en pausa.");
        else publish(laser, LASER_UNKNOWN, "La M2 aceptó el mando pero no confirmó el nuevo estado.");
    }
}

static void *work(void *arg) {
    WebLaser *laser = arg;
    for (;;) {
        pthread_mutex_lock(&laser->mutex);
        while (!laser->quit && laser->command == COMMAND_NONE && !laser->device)
            pthread_cond_wait(&laser->wake, &laser->mutex);
        int cmd = laser->command;
        bool quit = laser->quit;
        laser->command = COMMAND_NONE;
        pthread_mutex_unlock(&laser->mutex);
        if (quit) {
            if (laser->owns_slot && !laser->external_ready && active(web_laser_status(laser).phase)) stop(laser);
            break;
        }
        if (cmd == COMMAND_STAGE) stage(laser);
        else if (cmd == COMMAND_STAGE_INK) stage_ink(laser);
        else if (cmd == LASER_START) start(laser);
        else if (cmd == LASER_STOP) stop(laser);
        else if (cmd == LASER_PAUSE || cmd == LASER_RESUME) pause_or_resume(laser, cmd);
        else if (laser->device && xt_pump(laser->device, 150) < 0) {
            disconnect(laser);
            publish(laser, LASER_UNKNOWN, "Se perdió la sesión de la M2. No se puede iniciar ni reanudar; comprueba la máquina.");
        }
        if (laser->start_requested_at && time(NULL) - laser->start_requested_at > 15 &&
            web_laser_status(laser).phase == LASER_STARTING)
            publish(laser, LASER_UNKNOWN, "No llegó el aviso de inicio. Comprueba la máquina; no repitas el mando.");
        if (laser->external_ready && active(web_laser_status(laser).phase))
            publish(laser, LASER_UNKNOWN, "Otra aplicación cambió el trabajo activo. No se puede iniciar desde Taller M2.");
        pthread_mutex_lock(&laser->mutex);
        if (cmd == LASER_STOP) laser->cancel_requested = false;
        if (cmd != COMMAND_NONE && laser->command == COMMAND_NONE) laser->status.pending = false;
        bool keep = active(laser->status.phase);
        pthread_mutex_unlock(&laser->mutex);
        if (!keep) disconnect(laser);
    }
    disconnect(laser);
    return NULL;
}

WebLaser *web_laser_new(const char *ip, bool stop_live) {
    WebLaser *laser = calloc(1, sizeof *laser);
    if (!laser) return NULL;
    laser->ip = ip;
    laser->stop_live = stop_live;
    laser->command = COMMAND_NONE;
    if (pthread_mutex_init(&laser->mutex, NULL)) { free(laser); return NULL; }
    if (pthread_cond_init(&laser->wake, NULL)) {
        pthread_mutex_destroy(&laser->mutex); free(laser); return NULL;
    }
    if (pthread_create(&laser->thread, NULL, work, laser)) {
        pthread_cond_destroy(&laser->wake); pthread_mutex_destroy(&laser->mutex); free(laser); return NULL;
    }
    return laser;
}

void web_laser_free(WebLaser *laser) {
    if (!laser) return;
    pthread_mutex_lock(&laser->mutex);
    laser->quit = true;
    pthread_cond_signal(&laser->wake);
    pthread_mutex_unlock(&laser->mutex);
    pthread_join(laser->thread, NULL);
    free(laser->plan.gcode);
    free(laser->ink_plan.png);
    pthread_cond_destroy(&laser->wake);
    pthread_mutex_destroy(&laser->mutex);
    free(laser);
}

int web_laser_stage(WebLaser *laser, unsigned long id, const WebPlan *plan, const Scene *scene) {
    char *copy = strdup(plan->gcode);
    if (!copy) return -1;
    pthread_mutex_lock(&laser->mutex);
    if (active(laser->status.phase) || laser->status.pending) {
        pthread_mutex_unlock(&laser->mutex);
        free(copy);
        return -1;
    }
    free(laser->plan.gcode);
    free(laser->ink_plan.png);
    laser->ink_plan = (WebColorPlan){0};
    laser->ink = false;
    laser->plan = *plan;
    laser->plan.gcode = copy;
    laser->approved = *scene;
    laser->status = (LaserStatus){.phase = LASER_PREPARING, .pending = true, .plan_id = id, .process = plan->process};
    snprintf(laser->status.message, sizeof laser->status.message, "Comprobando la pieza y midiendo enfoque…");
    laser->cancel_requested = false;
    laser->command = COMMAND_STAGE;
    pthread_cond_signal(&laser->wake);
    pthread_mutex_unlock(&laser->mutex);
    record(laser);
    return 0;
}

int web_laser_stage_ink(WebLaser *laser, unsigned long id, const WebColorPlan *plan, const Scene *scene,
                        const char *helper) {
    if (!plan || !plan->png || !helper || !*helper || strlen(helper) >= sizeof laser->helper) return -1;
    uint8_t *copy = malloc(plan->size);
    if (!copy) return -1;
    memcpy(copy, plan->png, plan->size);
    pthread_mutex_lock(&laser->mutex);
    if (active(laser->status.phase) || laser->status.pending) {
        pthread_mutex_unlock(&laser->mutex);
        free(copy);
        return -1;
    }
    free(laser->plan.gcode);
    free(laser->ink_plan.png);
    laser->plan = (WebPlan){.x = plan->x + plan->w / 2, .y = plan->y + plan->h / 2};
    laser->ink_plan = *plan;
    laser->ink_plan.png = copy;
    laser->ink = true;
    snprintf(laser->helper, sizeof laser->helper, "%s", helper);
    laser->approved = *scene;
    laser->status = (LaserStatus){.phase = LASER_PREPARING, .pending = true, .plan_id = id, .ink = true};
    snprintf(laser->status.message, sizeof laser->status.message, "Comprobando la pieza y el módulo de color…");
    laser->cancel_requested = false;
    laser->command = COMMAND_STAGE_INK;
    pthread_cond_signal(&laser->wake);
    pthread_mutex_unlock(&laser->mutex);
    record(laser);
    return 0;
}

int web_laser_command(WebLaser *laser, unsigned long id, LaserCommand cmd) {
    pthread_mutex_lock(&laser->mutex);
    LaserPhase phase = laser->status.phase;
    bool ok = id != 0 && id == laser->status.plan_id &&
        !(laser->ink && (cmd == LASER_PAUSE || cmd == LASER_RESUME));   // no se pausa una impresión de tinta
    if (cmd == LASER_STOP) ok = ok && active(phase) && !laser->cancel_requested;
    else ok = ok && !laser->status.pending && !laser->cancel_requested &&
        ((cmd == LASER_START && phase == LASER_READY) || (cmd == LASER_PAUSE && phase == LASER_RUNNING) ||
         (cmd == LASER_RESUME && phase == LASER_PAUSED));
    if (ok) {
        laser->status.pending = true;
        if (cmd == LASER_START) {
            laser->status.phase = LASER_STARTING;
            snprintf(laser->status.message, sizeof laser->status.message, "Comprobando la posición antes de iniciar…");
        }
        if (cmd == LASER_STOP) laser->cancel_requested = true;
        laser->command = cmd;
        pthread_cond_signal(&laser->wake);
    }
    pthread_mutex_unlock(&laser->mutex);
    if (ok && cmd == LASER_START) record(laser);
    return ok ? 0 : -1;
}
