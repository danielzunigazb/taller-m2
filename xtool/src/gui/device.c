#define _GNU_SOURCE
#include "device.h"
#include "../xtool.h"
#include "../scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <turbojpeg.h>
#include <unistd.h>

enum { C_SNAP, C_LIGHT, C_JOB_PREPARE, C_JOB_START, C_JOB_CANCEL, C_DETECT, C_HOME, C_GOTO, C_AIR, C_SMOKE, C_HEADFAN, C_BEEP, C_PAUSE, C_RESUME, C_GUIDE, C_MEASURE, C_VIB, C_GYRO, C_CLEAN, C_INK_PREPARE };
typedef struct { int type, a, b; double x, y; } Cmd;
#define QN 32

struct Dev {
    pthread_t th;
    pthread_mutex_t mu;
    int quit, started;
    char ip[64];
    int want_connect;      // petición de (re)conexión
    DevStatus st;
    Cmd q[QN];
    int qh, qt;
    int live_cam;          // -1 = off
    DevImage img[DEV_CAMS];
    int img_ready[DEV_CAMS];
    uint32_t seq[DEV_CAMS];
    char ink_img[700];     // trabajo de color pendiente: imagen y colocación (mm)
    double ink_x, ink_y, ink_w, ink_h;
    char *job_gcode;       // copia del G-code pendiente de subir
    double job_thickness;
    long long job_t0;      // ms monotónico del inicio
    int job_seen_play;     // se vio WorkPlay desde el inicio
    Scene job_scene;       // huella de la mesa al preparar
    Scene detect_scene;    // huella de la mesa en la última detección
    int detect_scene_ok;
    double detect_margin;
    CamModel cam;
    DevImage rect_img;
    int rect_ready;
    int job_scene_ok;
    double vid_fps;        // fps de vídeo medidos (último segundo)
};

static const char *CAM_NAME[DEV_CAMS] = {"far", "near", "side"};
static const char *LIGHT_NAME[4] = {"far", "near", "left", "right"};

static long long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void setmsg(Dev *d, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
#include "../video.h"
static void setmsg(Dev *d, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&d->mu);
    vsnprintf(d->st.msg, sizeof d->st.msg, fmt, ap);
    pthread_mutex_unlock(&d->mu);
    va_end(ap);
}

static void push(Dev *d, Cmd c) {
    pthread_mutex_lock(&d->mu);
    int n = (d->qt + 1) % QN;
    if (n != d->qh) { d->q[d->qt] = c; d->qt = n; }
    pthread_mutex_unlock(&d->mu);
}

static int pop(Dev *d, Cmd *c) {
    pthread_mutex_lock(&d->mu);
    int ok = d->qh != d->qt;
    if (ok) { *c = d->q[d->qh]; d->qh = (d->qh + 1) % QN; }
    pthread_mutex_unlock(&d->mu);
    return ok;
}

static void on_login_event(int ev, void *user) {
    Dev *d = user;
    if (ev == XT_LOGIN_NEED_BUTTON) {
        pthread_mutex_lock(&d->mu);
        d->st.pairing = 1;
        snprintf(d->st.msg, sizeof d->st.msg, "Pulsa el botón de la máquina para autorizar este ordenador");
        pthread_mutex_unlock(&d->mu);
    }
}

static void on_event(const cJSON *msg, void *user) {
    Dev *d = user;
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(msg, "data");
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(data, "/v1/platform/device/state");
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(st, "mode");
    if (cJSON_IsString(mode)) {
        pthread_mutex_lock(&d->mu);
        snprintf(d->st.state, sizeof d->st.state, "%s", mode->valuestring);
        pthread_mutex_unlock(&d->mu);
    }
}

static const cJSON *dget(const cJSON *resp) { return cJSON_GetObjectItemCaseSensitive(resp, "data"); }

static void fetch_info(Dev *d, xt *x) {
    char err[XT_ERRLEN];
    cJSON *r = NULL;
    if (xt_request(x, "GET", "/v1/platform/device/machine-info", NULL, NULL, 8000, &r, err) == 0) {
        const cJSON *dd = dget(r);
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(dd, "deviceName");
        const cJSON *sn = cJSON_GetObjectItemCaseSensitive(dd, "sn");
        const cJSON *dc = cJSON_GetObjectItemCaseSensitive(dd, "deviceCode");
        const cJSON *fw = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(dd, "firmware"), "version");
        pthread_mutex_lock(&d->mu);
        snprintf(d->st.name, sizeof d->st.name, "%s", cJSON_IsString(n) ? n->valuestring : "");
        snprintf(d->st.sn, sizeof d->st.sn, "%s", cJSON_IsString(sn) ? sn->valuestring : "");
        snprintf(d->st.code, sizeof d->st.code, "%s", cJSON_IsString(dc) ? dc->valuestring : "");
        snprintf(d->st.fw, sizeof d->st.fw, "%s", cJSON_IsString(fw) ? fw->valuestring : "");
        pthread_mutex_unlock(&d->mu);
    }
    cJSON_Delete(r);
    {   // pitidos
        cJSON *kv = cJSON_CreateObject(), *arr = cJSON_CreateArray(), *rr = NULL;
        cJSON_AddItemToArray(arr, cJSON_CreateString("beepEnable"));
        cJSON_AddItemToObject(kv, "kv", arr);
        int v = -1;
        if (xt_request(x, "GET", "/v1/platform/device/config", NULL, kv, 5000, &rr, err) == 0) {
            const cJSON *b = cJSON_GetObjectItemCaseSensitive(dget(rr), "beepEnable");
            if (cJSON_IsBool(b)) v = cJSON_IsTrue(b);
        }
        cJSON_Delete(kv); cJSON_Delete(rr);
        pthread_mutex_lock(&d->mu); d->st.beep = v; pthread_mutex_unlock(&d->mu);
    }
    // cabezal láser
    r = NULL;
    if (xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &r, err) == 0) {
        const cJSON *dd = dget(r);
        const cJSON *ty = cJSON_GetObjectItemCaseSensitive(dd, "type");
        const cJSON *wt = cJSON_GetObjectItemCaseSensitive(dd, "workTime");
        char lb[48] = "";
        if (cJSON_IsString(ty)) {
            const char *t = ty->valuestring;
            int w = 0;
            if (sscanf(t, "LASER_BLUE_%dW", &w) == 1) snprintf(lb, sizeof lb, "Láser azul %d W", w);
            else if (sscanf(t, "LASER_RED_%dW", &w) == 1) snprintf(lb, sizeof lb, "Láser rojo %d W", w);
            else snprintf(lb, sizeof lb, "%s", t);
        }
        pthread_mutex_lock(&d->mu);
        snprintf(d->st.laser, sizeof d->st.laser, "%s", lb);
        if (cJSON_IsNumber(wt)) d->st.laser_hours = wt->valuedouble / 3600.0;
        pthread_mutex_unlock(&d->mu);
    }
    cJSON_Delete(r);
    r = NULL;
    if (xt_request(x, "GET", "/v1/project/process/statistics", NULL, NULL, 5000, &r, err) == 0) {
        const cJSON *cn = cJSON_GetObjectItemCaseSensitive(dget(r), "count");
        if (cJSON_IsNumber(cn)) { pthread_mutex_lock(&d->mu); d->st.work_count = (int)cn->valuedouble; pthread_mutex_unlock(&d->mu); }
    }
    cJSON_Delete(r);
    r = NULL;
    if (xt_request(x, "GET", "/v1/platform/wifi/connected-info", NULL, NULL, 5000, &r, err) == 0) {
        const cJSON *dd = dget(r);
        const cJSON *ss = cJSON_GetObjectItemCaseSensitive(dd, "ssid");
        const cJSON *ip = cJSON_GetObjectItemCaseSensitive(dd, "ip");
        const cJSON *rs = cJSON_GetObjectItemCaseSensitive(dd, "rssi_dbm");
        pthread_mutex_lock(&d->mu);
        snprintf(d->st.wifi_ssid, sizeof d->st.wifi_ssid, "%s", cJSON_IsString(ss) ? ss->valuestring : "");
        snprintf(d->st.wifi_ip, sizeof d->st.wifi_ip, "%s", cJSON_IsString(ip) ? ip->valuestring : "");
        d->st.wifi_rssi = cJSON_IsNumber(rs) ? (int)rs->valuedouble : 0;
        pthread_mutex_unlock(&d->mu);
    }
    cJSON_Delete(r);
    for (int i = 0; i < 4; i++) {
        cJSON *p = cJSON_CreateObject();
        cJSON_AddStringToObject(p, "name", LIGHT_NAME[i]);
        cJSON *lr = NULL;
        int v = -1;
        if (xt_request(x, "GET", "/v1/project/peripheral/fill-light", p, NULL, 5000, &lr, err) == 0) {
            const cJSON *b = cJSON_GetObjectItemCaseSensitive(dget(lr), "brightness");
            if (cJSON_IsNumber(b)) v = (int)b->valuedouble;
            else if (cJSON_IsString(b)) v = atoi(b->valuestring);
        }
        cJSON_Delete(p);
        cJSON_Delete(lr);
        pthread_mutex_lock(&d->mu);
        d->st.light[i] = v;
        pthread_mutex_unlock(&d->mu);
    }
}

static void job_track(Dev *d, const char *state);
static int poll_status(Dev *d, xt *x) {
    char err[XT_ERRLEN];
    cJSON *r = NULL;
    int rc = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &r, err);
    if (rc < 0) { cJSON_Delete(r); return -1; }
    if (rc == 0) {
        const cJSON *dd = dget(r);
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(dd, "state");
        const cJSON *h = cJSON_GetObjectItemCaseSensitive(dd, "homing_status");
        const cJSON *m = cJSON_GetObjectItemCaseSensitive(dd, "motion_status");
        pthread_mutex_lock(&d->mu);
        if (cJSON_IsString(s)) snprintf(d->st.state, sizeof d->st.state, "%s", s->valuestring);
        d->st.homing = cJSON_IsTrue(h);
        d->st.moving = cJSON_IsTrue(m);
        char stc[40];
        snprintf(stc, sizeof stc, "%s", d->st.state);
        pthread_mutex_unlock(&d->mu);
        job_track(d, stc);
    }
    cJSON_Delete(r);
    r = NULL;
    rc = xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &r, err);
    if (rc < 0) { cJSON_Delete(r); return -1; }
    if (rc == 0) {
        const cJSON *s = cJSON_GetObjectItemCaseSensitive(dget(r), "state");
        pthread_mutex_lock(&d->mu);
        d->st.lid_open = cJSON_IsTrue(s);
        pthread_mutex_unlock(&d->mu);
    }
    cJSON_Delete(r);
    r = NULL;
    rc = xt_request(x, "GET", "/v1/project/laser-head/get-temp", NULL, NULL, 5000, &r, err);
    if (rc < 0) { cJSON_Delete(r); return -1; }
    if (rc == 0) {
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(dget(r), "temp");
        if (cJSON_IsNumber(t)) { pthread_mutex_lock(&d->mu); d->st.head_temp = t->valuedouble; pthread_mutex_unlock(&d->mu); }
    }
    cJSON_Delete(r);
    r = NULL;
    // módulo de color: tipo de cabezal, tinta y tapa del cartucho
    {
        cJSON *hr = NULL;
        int is_print = 0;
        if (xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &hr, err) == 0) {
            const cJSON *ty = cJSON_GetObjectItemCaseSensitive(dget(hr), "type");
            if (cJSON_IsString(ty)) {
                is_print = !strcmp(ty->valuestring, "PRINT");
                char lb[48] = "";
                int wv = 0;
                if (is_print) snprintf(lb, sizeof lb, "Módulo de color (tinta)");
                else if (sscanf(ty->valuestring, "LASER_BLUE_%dW", &wv) == 1) snprintf(lb, sizeof lb, "Láser azul %d W", wv);
                else if (sscanf(ty->valuestring, "LASER_RED_%dW", &wv) == 1) snprintf(lb, sizeof lb, "Láser rojo %d W", wv);
                else snprintf(lb, sizeof lb, "%s", ty->valuestring);
                pthread_mutex_lock(&d->mu); snprintf(d->st.laser, sizeof d->st.laser, "%s", lb); pthread_mutex_unlock(&d->mu);
            }
        }
        cJSON_Delete(hr);
        double ink[4] = {-1, -1, -1, -1};
        int cap = -1;
        if (is_print) {
            cJSON *ir = NULL;
            if (xt_request(x, "GET", "/v1/project/inkjet/ink-volume", NULL, NULL, 5000, &ir, err) == 0) {
                static const char *K4[4] = {"C", "M", "Y", "K"};
                for (int k = 0; k < 4; k++) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(dget(ir), K4[k]); if (cJSON_IsNumber(v)) ink[k] = v->valuedouble; }
            }
            cJSON_Delete(ir);
            cJSON *cr = NULL;
            if (xt_request(x, "GET", "/v1/project/inkjet/cap-status", NULL, NULL, 5000, &cr, err) == 0) {
                const cJSON *s = cJSON_GetObjectItemCaseSensitive(dget(cr), "status");
                if (cJSON_IsBool(s)) cap = cJSON_IsTrue(s) ? 1 : 0;
            }
            cJSON_Delete(cr);
        }
        pthread_mutex_lock(&d->mu);
        d->st.head_print = is_print;
        for (int k = 0; k < 4; k++) d->st.ink[k] = ink[k];
        d->st.cap_off = cap;
        pthread_mutex_unlock(&d->mu);
    }
    if (xt_request(x, "GET", "/v1/project/device/coordinate", NULL, NULL, 5000, &r, err) == 0) {
        const cJSON *px = cJSON_GetObjectItemCaseSensitive(dget(r), "x"), *py = cJSON_GetObjectItemCaseSensitive(dget(r), "y");
        pthread_mutex_lock(&d->mu);
        if (cJSON_IsNumber(px)) d->st.pos_x = px->valuedouble;
        if (cJSON_IsNumber(py)) d->st.pos_y = py->valuedouble;
        pthread_mutex_unlock(&d->mu);
    }
    cJSON_Delete(r);
    return 0;
}

static int do_snap(Dev *d, xt *x, int cam) {
    char err[XT_ERRLEN];
    cJSON *pa = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "name", CAM_NAME[cam]);
    cJSON *resp = NULL;
    int rc = xt_request(x, "POST", "/v1/platform/camera/snap", pa, NULL, 60000, &resp, err);
    cJSON_Delete(pa);
    if (rc) { setmsg(d, "cámara %s: %s", CAM_NAME[cam], err); cJSON_Delete(resp); return rc < 0 ? -1 : 0; }
    const cJSON *fn = cJSON_GetObjectItemCaseSensitive(dget(resp), "filename");
    if (!cJSON_IsString(fn)) { cJSON_Delete(resp); return 0; }
    uint8_t *jpg = NULL;
    size_t n = 0;
    rc = xt_download(x, 5, fn->valuestring, &jpg, &n, NULL, NULL, err);
    cJSON_Delete(resp);
    if (rc) { setmsg(d, "descarga cámara %s: %s", CAM_NAME[cam], err); return rc == -1 ? -1 : 0; }

    tjhandle tj = tj3Init(TJINIT_DECOMPRESS);
    int ok = 0;
    uint8_t *rgba = NULL;
    int w = 0, h = 0;
    if (tj && tj3DecompressHeader(tj, jpg, n) == 0) {
        w = tj3Get(tj, TJPARAM_JPEGWIDTH);
        h = tj3Get(tj, TJPARAM_JPEGHEIGHT);
        rgba = malloc((size_t)w * h * 4);
        if (rgba && tj3Decompress8(tj, jpg, n, rgba, w * 4, TJPF_RGBA) == 0) ok = 1;
    }
    if (tj) tj3Destroy(tj);
    free(jpg);
    if (!ok) { free(rgba); setmsg(d, "JPEG de cámara %s inválido", CAM_NAME[cam]); return 0; }
    pthread_mutex_lock(&d->mu);
    free(d->img[cam].rgba);
    d->img[cam] = (DevImage){rgba, w, h, ++d->seq[cam]};
    d->img_ready[cam] = 1;
    pthread_mutex_unlock(&d->mu);
    return 0;
}

static int do_light(xt *x, int which, int b) {
    char err[XT_ERRLEN];
    cJSON *pa = cJSON_CreateObject(), *da = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "name", LIGHT_NAME[which]);
    cJSON_AddNumberToObject(da, "brightness", b);
    int rc = xt_request(x, "PUT", "/v1/project/peripheral/fill-light", pa, da, 5000, NULL, err);
    cJSON_Delete(pa);
    cJSON_Delete(da);
    return rc < 0 ? -1 : 0;
}

static void job_msg(Dev *d, JobState st, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void job_msg(Dev *d, JobState st, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&d->mu);
    d->st.job_state = st;
    vsnprintf(d->st.job_msg, sizeof d->st.job_msg, fmt, ap);
    pthread_mutex_unlock(&d->mu);
    va_end(ap);
}

static int machine_state(xt *x, char *out, size_t n, int *lid_open) {
    char err[XT_ERRLEN];
    cJSON *r = NULL;
    if (xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &r, err) != 0) { cJSON_Delete(r); return -1; }
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(dget(r), "state");
    snprintf(out, n, "%s", cJSON_IsString(s) ? s->valuestring : "");
    cJSON_Delete(r);
    if (lid_open) {
        r = NULL;
        *lid_open = 0;
        if (xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &r, err) != 0) { cJSON_Delete(r); return -1; }
        *lid_open = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(dget(r), "state"));
        cJSON_Delete(r);
    }
    return 0;
}

static int control(xt *x, const char *action, char *err) {
    cJSON *pa = cJSON_CreateObject();
    cJSON_AddStringToObject(pa, "action", action);
    int rc = xt_request(x, "POST", "/v1/project/device/control", pa, NULL, 15000, NULL, err);
    cJSON_Delete(pa);
    return rc;
}

// Sube el G-code y fija los parámetros. Devuelve -1 si se cayó la conexión.
static int do_job_prepare(Dev *d, xt *x) {
    char err[XT_ERRLEN] = "", st[40] = "";
    pthread_mutex_lock(&d->mu);
    char *g = d->job_gcode;
    d->job_gcode = NULL;
    double thick = d->job_thickness;
    pthread_mutex_unlock(&d->mu);
    if (!g) return 0;
    job_msg(d, JS_PREPARING, "Preparando el trabajo...");
    if (machine_state(x, st, sizeof st, NULL) < 0) { free(g); return -1; }
    if (!strcasecmp(st, "WorkReady")) {
        // hay un trabajo pendiente (no en marcha): se descarta para poder subir el nuevo
        if (control(x, "CANCEL", err) < 0) { free(g); return -1; }
        for (int i = 0; i < 20; i++) { usleep(300000); if (machine_state(x, st, sizeof st, NULL) < 0) { free(g); return -1; } if (!strcasecmp(st, "Idle")) break; }
    }
    if (strcasecmp(st, "Idle") != 0) { free(g); job_msg(d, JS_FAILED, "La máquina está ocupada (%s). Espera a que termine.", st); return 0; }
    {   // los trabajos de esta app son de láser azul de 10 W: con otro cabezal puesto (p. ej. el de tinta) no se envían
        char ht[48] = "";
        int hr = xt_head_type(x, ht, sizeof ht, err);
        if (hr < 0) { free(g); return -1; }
        if (hr > 0 || strcmp(ht, "LASER_BLUE_10W") != 0) {
            free(g);
            job_msg(d, JS_FAILED, "El cabezal puesto no es el láser azul de 10 W (%s). Esta app solo envía trabajos de láser; cambia el cabezal o usa el programa oficial para tinta.", ht[0] ? ht : "no detectado");
            return 0;
        }
    }
    size_t len = strlen(g);
    int rc = xt_upload(x, 1, "gcode.txt", (const uint8_t *)g, len, NULL, NULL, err);
    free(g);
    if (rc == -1) return -1;
    if (rc) { job_msg(d, JS_FAILED, "No se pudo enviar el trabajo: %s", err); return 0; }
    unsigned char rnd[8];
    FILE *u = fopen("/dev/urandom", "rb");
    if (!u || fread(rnd, 1, 8, u) != 8) memset(rnd, 0x5a, 8);
    if (u) fclose(u);
    char tid[20];
    snprintf(tid, sizeof tid, "%02x%02x%02x%02x%02x%02x%02x%02x", rnd[0], rnd[1], rnd[2], rnd[3], rnd[4], rnd[5], rnd[6], rnd[7]);
    cJSON *pd = cJSON_CreateObject();
    cJSON_AddStringToObject(pd, "taskID", tid);
    cJSON_AddStringToObject(pd, "filetype", "TXT");
    cJSON_AddStringToObject(pd, "filename", "gcode.txt");
    cJSON_AddStringToObject(pd, "mode", "MOTOR");
    cJSON_AddStringToObject(pd, "type", "PROCESS");
    cJSON_AddStringToObject(pd, "workhead", "BLUE_10W");
    cJSON_AddStringToObject(pd, "processMode", "PLANE");
    cJSON_AddNumberToObject(pd, "thickness", thick);
    cJSON_AddBoolToObject(pd, "raiseKit", 0);
    rc = xt_request(x, "PUT", "/v1/project/process/parameter", NULL, pd, 15000, NULL, err);
    cJSON_Delete(pd);
    if (rc < 0) return -1;
    if (rc > 0) { job_msg(d, JS_FAILED, "La máquina rechazó los parámetros: %s", err); return 0; }
    for (int i = 0; i < 20; i++) {   // espera a que quede lista para iniciar
        if (machine_state(x, st, sizeof st, NULL) < 0) return -1;
        if (!strcasecmp(st, "WorkReady")) break;
        usleep(250000);
    }
    if (strcasecmp(st, "WorkReady") != 0) { job_msg(d, JS_FAILED, "La máquina no quedó lista (estado: %s).", st); return 0; }
    {   // huella de la mesa: si el material se mueve antes de grabar, se negará a iniciar
        Scene sc;
        char e3[XT_ERRLEN] = "";
        int ok = scene_capture(x, &sc, e3) == 0;
        pthread_mutex_lock(&d->mu);
        if (ok) { d->job_scene = sc; d->job_scene_ok = 1; } else d->job_scene_ok = 0;
        pthread_mutex_unlock(&d->mu);
        if (!ok) { job_msg(d, JS_FAILED, "No se pudo fotografiar la mesa para comprobar el material: %s", e3); return 0; }
        pthread_mutex_lock(&d->mu);
        int hd = d->detect_scene_ok;
        Scene ds = d->detect_scene;
        pthread_mutex_unlock(&d->mu);
        if (hd && scene_diff(&ds, &sc) > SCENE_MOVED_THRESHOLD) {
            job_msg(d, JS_FAILED, "El material se movió mientras se preparaba el trabajo. Vuelve a buscar el material y a preparar.");
            return 0;
        }
    }
    job_msg(d, JS_READY, "Trabajo listo en la máquina");
    return 0;
}


// ---------------------------------------------------------------- trabajo de color (tinta)
// Ayudante que genera el paquete de tinta. Necesita el generador del programa original (hoy, bajo Wine): XTOOL_INK_HELPER o ../oracle/ink_job.py
static int find_ink_helper(char *out, size_t n) {
    const char *e = getenv("XTOOL_INK_HELPER");
    const char *cands[] = {e, "../oracle/ink_job.py", "oracle/ink_job.py", "../../oracle/ink_job.py", NULL};
    for (int i = 0; cands[i]; i++) if (cands[i][0] && access(cands[i], R_OK) == 0) { snprintf(out, n, "%s", cands[i]); return 1; }
    return 0;
}

static int do_ink_prepare(Dev *d, xt *x) {
    char err[XT_ERRLEN] = "", st[40] = "", img[700];
    pthread_mutex_lock(&d->mu);
    snprintf(img, sizeof img, "%s", d->ink_img);
    double X = d->ink_x, Y = d->ink_y, W = d->ink_w, H = d->ink_h;
    pthread_mutex_unlock(&d->mu);
    job_msg(d, JS_PREPARING, "Preparando el trabajo de color...");
    int lid = 0;
    if (machine_state(x, st, sizeof st, &lid) < 0) return -1;
    if (!strcasecmp(st, "WorkReady")) {
        if (control(x, "CANCEL", err) < 0) return -1;
        for (int i = 0; i < 20; i++) { usleep(300000); if (machine_state(x, st, sizeof st, &lid) < 0) return -1; if (!strcasecmp(st, "Idle")) break; }
    }
    if (strcasecmp(st, "Idle") != 0) { job_msg(d, JS_FAILED, "La máquina está ocupada (%s). Espera a que termine.", st); return 0; }
    if (lid) { job_msg(d, JS_FAILED, "Cierra la tapa de la máquina."); return 0; }
    char ht[48] = "";
    int hr = xt_head_type(x, ht, sizeof ht, err);
    if (hr < 0) return -1;
    if (hr > 0 || strcmp(ht, "PRINT") != 0) { job_msg(d, JS_FAILED, "El cabezal puesto no es el módulo de color (%s).", ht[0] ? ht : "no detectado"); return 0; }
    {   // tapa del cartucho quitada y tinta suficiente
        cJSON *cr = NULL, *ir = NULL;
        int cap = -1; double mn = 100;
        if (xt_request(x, "GET", "/v1/project/inkjet/cap-status", NULL, NULL, 5000, &cr, err) == 0) { const cJSON *s = cJSON_GetObjectItemCaseSensitive(dget(cr), "status"); if (cJSON_IsBool(s)) cap = cJSON_IsTrue(s); }
        cJSON_Delete(cr);
        if (xt_request(x, "GET", "/v1/project/inkjet/ink-volume", NULL, NULL, 5000, &ir, err) == 0) {
            static const char *K4[4] = {"C", "M", "Y", "K"};
            for (int k = 0; k < 4; k++) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(dget(ir), K4[k]); if (cJSON_IsNumber(v) && v->valuedouble < mn) mn = v->valuedouble; }
        }
        cJSON_Delete(ir);
        if (cap != 1) { job_msg(d, JS_FAILED, "Quita la tapa del cartucho de tinta antes de imprimir."); return 0; }
        if (mn < 3) { job_msg(d, JS_FAILED, "Queda muy poca tinta (%.0f %%).", mn); return 0; }
    }
    char helper[300];
    if (!find_ink_helper(helper, sizeof helper)) {
        job_msg(d, JS_FAILED, "Falta el generador de datos de tinta (ink_job.py). Hoy depende del programa original; define XTOOL_INK_HELPER con su ruta.");
        return 0;
    }
    // desfase del cabezal: nominal del original + el guardado en la máquina tras calibrar
    double offx = 18.4, offy = 8.8;
    {   char sn[64] = "";
        cJSON *ri = NULL;
        if (xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &ri, err) == 0) { const cJSON *q = cJSON_GetObjectItemCaseSensitive(dget(ri), "sn"); if (cJSON_IsString(q)) snprintf(sn, sizeof sn, "%s", q->valuestring); }
        cJSON_Delete(ri);
        cJSON *cal = NULL;
        if (sn[0] && xt_calib_read(x, sn, &cal, err) == 0 && cal) {
            const cJSON *tx = cJSON_GetObjectItemCaseSensitive(cal, "touch_offset_x"), *ty = cJSON_GetObjectItemCaseSensitive(cal, "touch_offset_y");
            if (cJSON_IsNumber(tx)) offx += tx->valuedouble;
            if (cJSON_IsNumber(ty)) offy += ty->valuedouble;
        }
        cJSON_Delete(cal);
    }
    // altura: se mide sobre el centro de la pieza y se aplica el límite del original (31,5) menos 2,5 mm
    job_msg(d, JS_PREPARING, "Midiendo la altura de la pieza...");
    double dist = 0; int code = 0;
    int mr = xt_measure_at_mode(x, 0, X + W / 2 - offx, Y + H / 2 - offy, 35, &dist, &code, err);
    if (mr < 0) return -1;
    if (mr > 0 || code != 0) { job_msg(d, JS_FAILED, "No se pudo medir la altura: %s", err[0] ? err : "error del sensor"); return 0; }
    if (dist < 20 || dist > 40) { job_msg(d, JS_FAILED, "La medida de altura es rara (%.1f mm). Revisa que la tapa del cartucho esté quitada y la pieza plana.", dist); return 0; }
    double z = (dist < 31.5 ? dist : 31.5) - 2.5;
    // paquete
    job_msg(d, JS_PREPARING, "Generando los datos de tinta (puede tardar unos segundos)...");
    char zip[] = "/tmp/xtool-ink-XXXXXX";
    int fd = mkstemp(zip);
    if (fd < 0) { job_msg(d, JS_FAILED, "No se pudo crear un fichero temporal."); return 0; }
    close(fd);
    char cmd[2400];
    snprintf(cmd, sizeof cmd, "INK_SCALE=1.0 INK_Z=%.3f OFF_X=%.3f OFF_Y=%.3f python3 '%s' '%s' %.3f %.3f %.3f %.3f '%s' 2>&1", z, offx, offy, helper, img, X, Y, W, H, zip);
    FILE *p = popen(cmd, "r");
    char outb[600] = "";
    if (p) { size_t n = fread(outb, 1, sizeof outb - 1, p); outb[n] = 0; pclose(p); }
    FILE *zf = fopen(zip, "rb");
    long zn = 0; uint8_t *zb = NULL;
    if (zf) { fseek(zf, 0, SEEK_END); zn = ftell(zf); fseek(zf, 0, SEEK_SET); if (zn > 1000) { zb = malloc((size_t)zn); if (zb && fread(zb, 1, (size_t)zn, zf) != (size_t)zn) { free(zb); zb = NULL; } } fclose(zf); }
    unlink(zip);
    if (!zb) { job_msg(d, JS_FAILED, "No se pudo generar el trabajo de color. %.150s", outb); return 0; }
    // subir, parámetros e inicio en espera
    if (xt_home(x, "ALL", 40000, err) < 0) { free(zb); return -1; }
    int rc = xt_upload(x, 1, "gcode.zip", zb, (size_t)zn, NULL, NULL, err);
    free(zb);
    if (rc == -1) return -1;
    if (rc) { job_msg(d, JS_FAILED, "No se pudo enviar el trabajo: %s", err); return 0; }
    cJSON *pd = cJSON_CreateObject();
    cJSON_AddStringToObject(pd, "taskID", "");
    cJSON_AddStringToObject(pd, "workhead", "INKJET");
    cJSON_AddStringToObject(pd, "processMode", "PLANE");
    cJSON_AddStringToObject(pd, "type", "PROCESS");
    cJSON_AddStringToObject(pd, "mode", "MOTOR");
    cJSON_AddStringToObject(pd, "filetype", "ZIP");
    cJSON_AddStringToObject(pd, "filename", "gcode.zip");
    rc = xt_request(x, "PUT", "/v1/project/process/parameter", NULL, pd, 60000, NULL, err);
    cJSON_Delete(pd);
    if (rc < 0) return -1;
    if (rc > 0) { job_msg(d, JS_FAILED, "La máquina rechazó los parámetros: %s", err); return 0; }
    for (int i = 0; i < 40; i++) { if (machine_state(x, st, sizeof st, NULL) < 0) return -1; if (!strcasecmp(st, "WorkReady")) break; usleep(250000); }
    if (strcasecmp(st, "WorkReady") != 0) { job_msg(d, JS_FAILED, "La máquina no quedó lista (estado: %s).", st); return 0; }
    {   Scene sc;
        char e3[XT_ERRLEN] = "";
        int ok = scene_capture(x, &sc, e3) == 0;
        pthread_mutex_lock(&d->mu);
        if (ok) { d->job_scene = sc; d->job_scene_ok = 1; } else d->job_scene_ok = 0;
        d->st.job_est = 45;
        pthread_mutex_unlock(&d->mu);
        if (!ok) { job_msg(d, JS_FAILED, "No se pudo fotografiar la mesa para comprobar la pieza: %s", e3); return 0; }
    }
    job_msg(d, JS_READY, "Trabajo de color listo (altura z %.1f mm)", z);
    return 0;
}

static int do_job_start(Dev *d, xt *x) {
    char err[XT_ERRLEN] = "", st[40] = "";
    int lid = 0;
    if (machine_state(x, st, sizeof st, &lid) < 0) return -1;
    pthread_mutex_lock(&d->mu);
    int ready = d->st.job_state == JS_READY;
    pthread_mutex_unlock(&d->mu);
    if (!ready) { job_msg(d, JS_FAILED, "No hay un trabajo preparado."); return 0; }
    if (strcasecmp(st, "WorkReady") != 0) { job_msg(d, JS_FAILED, "La máquina no está lista para grabar (%s).", st); return 0; }
    if (lid) { job_msg(d, JS_READY, "Cierra la tapa antes de grabar."); return 0; }
    {   // el material no debe haberse movido desde que se preparó el trabajo
        Scene now, base;
        pthread_mutex_lock(&d->mu);
        base = d->job_scene;
        int have = d->job_scene_ok;
        pthread_mutex_unlock(&d->mu);
        if (!have) { job_msg(d, JS_FAILED, "Falta la comprobación del material. Vuelve a preparar el trabajo."); return 0; }
        if (scene_capture(x, &now, err) != 0) { job_msg(d, JS_FAILED, "No se pudo comprobar la mesa: %s", err); return 0; }
        double dd = scene_diff(&base, &now);
        if (dd > SCENE_MOVED_THRESHOLD) {
            job_msg(d, JS_FAILED, "El material se ha movido desde que preparaste el trabajo (%.0f %% de cambio). Colócalo y vuelve a preparar.", dd * 100);
            return 0;
        }
    }
    int rc = control(x, "START", err);
    if (rc < 0) return -1;
    if (rc > 0) { job_msg(d, JS_FAILED, "La máquina no aceptó iniciar: %s", err); return 0; }
    pthread_mutex_lock(&d->mu);
    d->job_t0 = mono_ms();
    d->job_seen_play = 0;
    d->st.job_state = JS_RUNNING;
    d->st.job_elapsed = 0;
    snprintf(d->st.job_msg, sizeof d->st.job_msg, "Grabando...");
    pthread_mutex_unlock(&d->mu);
    return 0;
}

static int do_job_cancel(Dev *d, xt *x) {
    char err[XT_ERRLEN] = "";
    int rc = control(x, "CANCEL", err);
    if (rc < 0) return -1;
    if (rc > 0) { job_msg(d, JS_FAILED, "No se pudo parar: %s", err); return 0; }
    job_msg(d, JS_NONE, "Trabajo cancelado");
    return 0;
}

// Seguimiento: pasa de RUNNING a DONE cuando la máquina vuelve a reposo tras haber grabado.
static void job_track(Dev *d, const char *state) {
    pthread_mutex_lock(&d->mu);
    if (d->st.job_state == JS_RUNNING) {
        d->st.job_elapsed = (mono_ms() - d->job_t0) / 1000.0;
        if (!strcasecmp(state, "WorkPlay") || !strcasecmp(state, "Working") || !strcasecmp(state, "Processing")) d->job_seen_play = 1;
        else if (!strcasecmp(state, "Idle") && (d->job_seen_play || d->st.job_elapsed > 8)) {
            d->st.job_state = JS_DONE;
            snprintf(d->st.job_msg, sizeof d->st.job_msg, "Terminado en %.0f s", d->st.job_elapsed);
        }
    }
    pthread_mutex_unlock(&d->mu);
}

static int do_detect(Dev *d, xt *x) {
    char err[XT_ERRLEN] = "";
    pthread_mutex_lock(&d->mu);
    double margin = d->detect_margin;
    CamModel cm = d->cam;
    d->st.mat_state = 1;
    snprintf(d->st.mat_msg, sizeof d->st.mat_msg, "Buscando el material...");
    pthread_mutex_unlock(&d->mu);
    uint8_t *jpg = NULL;
    size_t n = 0;
    if (scene_capture_jpeg(x, &jpg, &n, err) != 0) {
        pthread_mutex_lock(&d->mu);
        d->st.mat_state = 3;
        snprintf(d->st.mat_msg, sizeof d->st.mat_msg, "No se pudo fotografiar la mesa: %s", err);
        pthread_mutex_unlock(&d->mu);
        free(jpg);
        return strstr(err, "perdida") || strstr(err, "cerrado") ? -1 : 0;
    }
    Material mat;
    int rc = cam_detect_material(&cm, jpg, n, margin, &mat, err, sizeof err);
    Scene sc;
    int have_sc = scene_from_jpeg(jpg, n, &sc) == 0;
    // publica la foto para mostrarla
    tjhandle tj = tj3Init(TJINIT_DECOMPRESS);
    if (tj && tj3DecompressHeader(tj, jpg, n) == 0) {
        int w = tj3Get(tj, TJPARAM_JPEGWIDTH), h = tj3Get(tj, TJPARAM_JPEGHEIGHT);
        uint8_t *rgba = malloc((size_t)w * h * 4);
        if (rgba && tj3Decompress8(tj, jpg, n, rgba, w * 4, TJPF_RGBA) == 0) {
            pthread_mutex_lock(&d->mu);
            free(d->img[0].rgba);
            d->img[0] = (DevImage){rgba, w, h, ++d->seq[0]};
            d->img_ready[0] = 1;
            pthread_mutex_unlock(&d->mu);
            // vista cenital: 2,5 px por mm
            int ow = (int)(432 * 2.5), oh = (int)(339 * 2.5);
            uint8_t *rb = malloc((size_t)ow * oh * 4);
            if (rb) {
                cam_rectify(&cm, rgba, w, h, rb, ow, oh, 2.5);
                pthread_mutex_lock(&d->mu);
                free(d->rect_img.rgba);
                d->rect_img = (DevImage){rb, ow, oh, ++d->seq[1]};
                d->rect_ready = 1;
                pthread_mutex_unlock(&d->mu);
            }
        } else free(rgba);
    }
    if (tj) tj3Destroy(tj);
    free(jpg);
    pthread_mutex_lock(&d->mu);
    d->detect_scene_ok = have_sc;
    if (have_sc) d->detect_scene = sc;
    d->st.mat_seq++;
    if (rc == 0) {
        d->st.mat = mat;
        d->st.mat_state = 2;
        snprintf(d->st.mat_msg, sizeof d->st.mat_msg, "Material de %.0f x %.0f mm", mat.w, mat.h);
    } else {
        memset(&d->st.mat, 0, sizeof d->st.mat);
        d->st.mat_state = 3;
        snprintf(d->st.mat_msg, sizeof d->st.mat_msg, "%s", err);
    }
    pthread_mutex_unlock(&d->mu);
    return 0;
}

// Comprueba reposo y tapa cerrada antes de mover. 1 = se puede; 0 = no (con mensaje); -1 = conexión caída.
static int can_move(Dev *d, xt *x) {
    char st[40] = "";
    int lid = 0;
    if (machine_state(x, st, sizeof st, &lid) < 0) return -1;
    if (strcasecmp(st, "Idle")) { setmsg(d, "No se puede mover: la máquina está ocupada (%s).", st); return 0; }
    if (lid) { setmsg(d, "No se puede mover con la tapa abierta. Ciérrala."); return 0; }
    return 1;
}

static void toolmsg(Dev *d, int busy, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void toolmsg(Dev *d, int busy, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    pthread_mutex_lock(&d->mu);
    vsnprintf(d->st.tool_msg, sizeof d->st.tool_msg, fmt, ap);
    d->st.tool_busy = busy;
    pthread_mutex_unlock(&d->mu);
    va_end(ap);
}

static int do_control(Dev *d, xt *x, Cmd c) {
    char err[XT_ERRLEN] = "";
    int rc = 0;
    switch (c.type) {
    case C_HOME: { int m = can_move(d, x); if (m <= 0) return m; rc = xt_home(x, "ALL", 40000, err); break; }
    case C_GOTO: { int m = can_move(d, x); if (m <= 0) return m; rc = xt_goto(x, c.x, c.y, 6000, 60000, err); break; }
    case C_AIR: rc = xt_air_pump(x, c.a, err); if (!rc) { pthread_mutex_lock(&d->mu); d->st.air_on = c.a; pthread_mutex_unlock(&d->mu); } break;
    case C_SMOKE: rc = xt_smoke_fan(x, c.a, err); if (!rc) { pthread_mutex_lock(&d->mu); d->st.smoke_on = c.a; pthread_mutex_unlock(&d->mu); } break;
    case C_HEADFAN: rc = xt_head_fan(x, c.a, err); if (!rc) { pthread_mutex_lock(&d->mu); d->st.headfan_on = c.a; pthread_mutex_unlock(&d->mu); } break;
    case C_PAUSE: rc = xt_job_pause(x, err); if (!rc) toolmsg(d, 0, "Trabajo en pausa."); break;
    case C_RESUME: rc = xt_job_resume(x, err); if (!rc) toolmsg(d, 0, "Trabajo reanudado."); break;
    case C_GUIDE:
        if (c.a) { int m = can_move(d, x); if (m <= 0) return m; }
        rc = xt_weak_laser(x, c.a, err);
        if (!rc) { pthread_mutex_lock(&d->mu); d->st.guide_on = c.a; pthread_mutex_unlock(&d->mu); toolmsg(d, 0, c.a ? "Luz de guía encendida." : "Luz de guía apagada."); }
        break;
    case C_MEASURE: {
        int m = can_move(d, x); if (m <= 0) return m;
        toolmsg(d, 1, "Midiendo la altura…");
        char js[320] = "";
        rc = xt_measure_height(x, 40000, js, sizeof js, err);
        if (!rc) {
            const char *dp = strstr(js, "\"distance\":");
            if (dp) toolmsg(d, 0, "Distancia medida: %.1f mm (punto fijo de la máquina, no la altura de tu pieza).", atof(dp + 11));
            else toolmsg(d, 0, "Medición terminada: %s", js[0] ? js : "(sin datos)");
        }
        break; }
    case C_VIB: {
        int m = can_move(d, x); if (m <= 0) return m;
        toolmsg(d, 1, "Calibrando la vibración (puede tardar varios minutos)…");
        char js[320] = "";
        rc = xt_vibration_calibration(x, 1, 600000, js, sizeof js, err);
        if (!rc) toolmsg(d, 0, "Calibración terminada: %s", js[0] ? js : "(sin datos)");
        break; }
    case C_GYRO: {
        int m = can_move(d, x); if (m <= 0) return m;
        toolmsg(d, 1, "Calibrando el giroscopio. No toques la máquina…");
        rc = xt_gyro_calibration(x, err);
        if (!rc) toolmsg(d, 0, "Giroscopio calibrado.");
        break; }
    case C_CLEAN:
        rc = xt_reset_clean_time(x, c.a, err);
        if (!rc) toolmsg(d, 0, c.a ? "Contador de limpieza del toque a cero." : "Contador de limpieza del cabezal a cero.");
        break;
    case C_BEEP: {
        cJSON *v = cJSON_CreateBool(c.a);
        rc = xt_set_config(x, "beepEnable", v, err);
        cJSON_Delete(v);
        if (!rc) { pthread_mutex_lock(&d->mu); d->st.beep = c.a; pthread_mutex_unlock(&d->mu); }
        break; }
    }
    if (rc < 0) return -1;
    if (rc > 0) { setmsg(d, "La máquina no aceptó la orden: %s", err); toolmsg(d, 0, "La máquina no aceptó la orden: %s", err); }
    else if (rc < 0) toolmsg(d, 0, "Se perdió la conexión.");
    return 0;
}


// ---------------------------------------------------------------- vídeo en vivo (H.264 por media_stream)
typedef struct {
    XtVideo *decoder;
    int cam;
    int n_sec;
    long long t_sec;
} Video;

static void video_close(Video *v) {
    xt_video_free(v->decoder);
    v->decoder = NULL;
    v->cam = -1;
}

static int video_open(Video *v, int cam) {
    v->decoder = xt_video_new();
    if (!v->decoder) return -1;
    v->cam = cam;
    v->n_sec = 0;
    v->t_sec = mono_ms();
    return 0;
}

typedef struct { Dev *device; int camera; } VideoDestination;

static void video_image(uint8_t *rgba, int width, int height, void *user) {
    VideoDestination *destination = user;
    Dev *d = destination->device;
    int camera = destination->camera;
    pthread_mutex_lock(&d->mu);
    free(d->img[camera].rgba);
    d->img[camera] = (DevImage){rgba, width, height, ++d->seq[camera]};
    d->img_ready[camera] = 1;
    pthread_mutex_unlock(&d->mu);
}

// Decodifica una trama del canal de vídeo y publica la imagen más reciente (<=1280 px de ancho).
static void video_feed(Dev *d, Video *v, const uint8_t *p, size_t len) {
    VideoDestination destination = {d, v->cam};
    v->n_sec += xt_video_feed(v->decoder, p, len, video_image, &destination);
    long long t = mono_ms();
    if (t - v->t_sec >= 1000) {
        pthread_mutex_lock(&d->mu);
        d->vid_fps = v->n_sec * 1000.0 / (t - v->t_sec);
        pthread_mutex_unlock(&d->mu);
        v->n_sec = 0; v->t_sec = t;
    }
}

static void *worker(void *arg) {
    Dev *d = arg;
    long long backoff = 0;
    while (!d->quit) {
        char ip[64];
        pthread_mutex_lock(&d->mu);
        int want = d->want_connect;
        snprintf(ip, sizeof ip, "%s", d->ip);
        pthread_mutex_unlock(&d->mu);
        if (!want) { usleep(100000); continue; }

        char err[XT_ERRLEN] = "";
        setmsg(d, "conectando a %s...", ip);
        xt *x = xt_open(ip, 0, "instruction", err);
        if (x) {
            xt_set_event_cb(x, on_event, d);
            char saved[96] = "";
            int have = xt_token_load(ip, saved, sizeof saved);
            int lr = xt_login_ex(x, have ? saved : NULL, 8000, 60000, on_login_event, d, err);
            if (lr != 0 && have) {
                // El token guardado puede haber caducado: reintenta como sesión nueva.
                xt_close(x);
                x = xt_open(ip, 0, "instruction", err);
                if (x) { xt_set_event_cb(x, on_event, d); lr = xt_login_ex(x, NULL, 8000, 60000, on_login_event, d, err); }
            }
            pthread_mutex_lock(&d->mu);
            d->st.pairing = 0;
            pthread_mutex_unlock(&d->mu);
            if (x && lr == 0) { if (xt_token(x)[0]) xt_token_save(ip, xt_token(x)); }
            else if (x) { xt_close(x); x = NULL; }
        }
        if (!x) {
            setmsg(d, "sin conexión (%s). Reintentando...", err);
            backoff = backoff < 4000 ? backoff + 1000 : 4000;
            for (long long t = 0; t < backoff && !d->quit; t += 100) usleep(100000);
            continue;
        }
        backoff = 0;
        pthread_mutex_lock(&d->mu);
        d->st.connected = 1;
        pthread_mutex_unlock(&d->mu);
        setmsg(d, "conectado a %s", ip);
        fetch_info(d, x);

        long long last_poll = 0;
        Video vid = {0};
        vid.cam = -1;
        int streaming = 0;
        int alive = 1;
        while (alive && !d->quit) {
            pthread_mutex_lock(&d->mu);
            int re = !d->want_connect || strcmp(ip, d->ip) != 0;
            int live = d->live_cam;
            pthread_mutex_unlock(&d->mu);
            if (re) break;

            Cmd c;
            while (alive && pop(d, &c)) {
                if (c.type == C_SNAP) { if (do_snap(d, x, c.a) < 0) alive = 0; }
                else if (c.type >= C_HOME && c.type <= C_CLEAN) { if (do_control(d, x, c) < 0) alive = 0; }
                else if (c.type == C_DETECT) { if (do_detect(d, x) < 0) alive = 0; }
                else if (c.type == C_INK_PREPARE) { if (do_ink_prepare(d, x) < 0) alive = 0; }
                else if (c.type == C_JOB_PREPARE) { if (do_job_prepare(d, x) < 0) alive = 0; }
                else if (c.type == C_JOB_START) { if (do_job_start(d, x) < 0) alive = 0; }
                else if (c.type == C_JOB_CANCEL) { if (do_job_cancel(d, x) < 0) alive = 0; }
                else if (c.type == C_LIGHT) {
                    if (do_light(x, c.a, c.b) < 0) alive = 0;
                    else { pthread_mutex_lock(&d->mu); d->st.light[c.a] = c.b; pthread_mutex_unlock(&d->mu); }
                }
            }
            if (!alive) break;
            if (live != vid.cam) {                       // cambio de cámara o parada del vídeo
                if (vid.cam >= 0 && streaming) { char e2[XT_ERRLEN]; xt_camera_live(x, CAM_NAME[vid.cam], 0, e2); }
                video_close(&vid);
                streaming = 0;
                if (live >= 0) {
                    char e2[XT_ERRLEN] = "";
                    if (video_open(&vid, live) == 0 && xt_media_channel(x, e2) && xt_camera_live(x, CAM_NAME[live], 1, e2) == 0) {
                        streaming = 1;
                    } else { setmsg(d, "no se pudo iniciar el vídeo: %s", e2); video_close(&vid); pthread_mutex_lock(&d->mu); d->live_cam = -1; pthread_mutex_unlock(&d->mu); }
                }
            }
            if (streaming) {
                for (int k = 0; k < 6; k++) {
                    uint8_t *p = NULL; size_t l = 0; int ty = 0;
                    int r = xt_media_recv(x, k ? 1 : 15, &p, &l, &ty);
                    if (r < 0) { alive = 0; break; }
                    if (r == 0) break;
                    video_feed(d, &vid, p, l);
                    free(p);
                }
                if (!alive) break;
            }
            if (mono_ms() - last_poll > 1000) {
                if (poll_status(d, x) < 0) alive = 0;
                last_poll = mono_ms();
            }
            if (xt_pump(x, streaming ? 0 : 100) < 0) alive = 0;
        }
        video_close(&vid);
        xt_close(x);
        pthread_mutex_lock(&d->mu);
        d->st.connected = 0;
        pthread_mutex_unlock(&d->mu);
        if (!d->quit) setmsg(d, "conexión perdida");
    }
    return NULL;
}

Dev *dev_create(void) {
    Dev *d = calloc(1, sizeof *d);
    pthread_mutex_init(&d->mu, NULL);
    d->live_cam = -1;
    cam_default_model(&d->cam);
    d->detect_margin = 4.0;
    for (int i = 0; i < 4; i++) d->st.light[i] = -1;
    snprintf(d->st.msg, sizeof d->st.msg, "desconectado");
    pthread_create(&d->th, NULL, worker, d);
    d->started = 1;
    return d;
}

void dev_destroy(Dev *d) {
    if (!d) return;
    d->quit = 1;
    if (d->started) pthread_join(d->th, NULL);
    for (int i = 0; i < DEV_CAMS; i++) free(d->img[i].rgba);
    pthread_mutex_destroy(&d->mu);
    free(d);
}

void dev_connect(Dev *d, const char *ip) {
    pthread_mutex_lock(&d->mu);
    snprintf(d->ip, sizeof d->ip, "%s", ip);
    d->want_connect = 1;
    pthread_mutex_unlock(&d->mu);
}

void dev_disconnect(Dev *d) {
    pthread_mutex_lock(&d->mu);
    d->want_connect = 0;
    d->live_cam = -1;
    pthread_mutex_unlock(&d->mu);
}

void dev_get_status(Dev *d, DevStatus *out) {
    pthread_mutex_lock(&d->mu);
    *out = d->st;
    pthread_mutex_unlock(&d->mu);
}

void dev_request_snap(Dev *d, int cam) { if (cam >= 0 && cam < DEV_CAMS) push(d, (Cmd){C_SNAP, cam, 0, 0, 0}); }

void dev_set_live(Dev *d, int cam, int on) {
    pthread_mutex_lock(&d->mu);
    d->live_cam = on ? cam : -1;
    pthread_mutex_unlock(&d->mu);
}

int dev_take_image(Dev *d, int cam, DevImage *out) {
    int ok = 0;
    pthread_mutex_lock(&d->mu);
    if (d->img_ready[cam]) {
        *out = d->img[cam];
        d->img[cam] = (DevImage){0};
        d->img_ready[cam] = 0;
        ok = 1;
    }
    pthread_mutex_unlock(&d->mu);
    return ok;
}

void dev_set_light(Dev *d, int which, int b) {
    if (which < 0 || which > 3) return;
    if (b < 0) b = 0;
    if (b > 100) b = 100;
    push(d, (Cmd){C_LIGHT, which, b, 0, 0});
}


// ---- trabajos
void dev_job_prepare(Dev *d, const char *gcode, double est_seconds, double thickness_mm) {
    pthread_mutex_lock(&d->mu);
    free(d->job_gcode);
    d->job_gcode = strdup(gcode);
    d->job_thickness = thickness_mm;
    d->st.job_est = est_seconds;
    d->st.job_elapsed = 0;
    d->st.job_state = JS_PREPARING;
    snprintf(d->st.job_msg, sizeof d->st.job_msg, "Preparando el trabajo...");
    pthread_mutex_unlock(&d->mu);
    push(d, (Cmd){C_JOB_PREPARE, 0, 0, 0, 0});
}

void dev_job_start(Dev *d) { push(d, (Cmd){C_JOB_START, 0, 0, 0, 0}); }
void dev_job_cancel(Dev *d) { push(d, (Cmd){C_JOB_CANCEL, 0, 0, 0, 0}); }

void dev_job_clear(Dev *d) {
    pthread_mutex_lock(&d->mu);
    if (d->st.job_state == JS_DONE || d->st.job_state == JS_FAILED || d->st.job_state == JS_NONE) {
        d->st.job_state = JS_NONE;
        d->st.job_msg[0] = 0;
    }
    pthread_mutex_unlock(&d->mu);
}

void dev_detect_material(Dev *d, double margin) {
    pthread_mutex_lock(&d->mu);
    d->detect_margin = margin;
    d->st.mat_state = 1;
    pthread_mutex_unlock(&d->mu);
    push(d, (Cmd){C_DETECT, 0, 0, 0, 0});
}

int dev_take_rect(Dev *d, DevImage *out) {
    int ok = 0;
    pthread_mutex_lock(&d->mu);
    if (d->rect_ready) { *out = d->rect_img; d->rect_img = (DevImage){0}; d->rect_ready = 0; ok = 1; }
    pthread_mutex_unlock(&d->mu);
    return ok;
}

void dev_home(Dev *d) { push(d, (Cmd){C_HOME, 0, 0, 0, 0}); }
void dev_goto(Dev *d, double x, double y) {
    x = x < 0 ? 0 : x > 432 ? 432 : x;
    y = y < 0 ? 0 : y > 339 ? 339 : y;
    push(d, (Cmd){C_GOTO, 0, 0, x, y});
}
void dev_air(Dev *d, int pct) { push(d, (Cmd){C_AIR, pct < 0 ? 0 : pct > 100 ? 100 : pct, 0, 0, 0}); }
void dev_smoke(Dev *d, int pct) { push(d, (Cmd){C_SMOKE, pct < 0 ? 0 : pct > 100 ? 100 : pct, 0, 0, 0}); }
void dev_headfan(Dev *d, int on) { push(d, (Cmd){C_HEADFAN, on ? 1 : 0, 0, 0, 0}); }
void dev_set_beep(Dev *d, int on) { push(d, (Cmd){C_BEEP, on ? 1 : 0, 0, 0, 0}); }

double dev_video_fps(Dev *d) { pthread_mutex_lock(&d->mu); double v = d->live_cam >= 0 ? d->vid_fps : 0; pthread_mutex_unlock(&d->mu); return v; }

void dev_pause(Dev *d) { push(d, (Cmd){C_PAUSE, 0, 0, 0, 0}); }
void dev_resume(Dev *d) { push(d, (Cmd){C_RESUME, 0, 0, 0, 0}); }
void dev_guide(Dev *d, int on) { push(d, (Cmd){C_GUIDE, on ? 1 : 0, 0, 0, 0}); }
void dev_measure(Dev *d) { push(d, (Cmd){C_MEASURE, 0, 0, 0, 0}); }
void dev_vibration(Dev *d) { push(d, (Cmd){C_VIB, 0, 0, 0, 0}); }
void dev_gyro(Dev *d) { push(d, (Cmd){C_GYRO, 0, 0, 0, 0}); }
void dev_clean_reset(Dev *d, int touch) { push(d, (Cmd){C_CLEAN, touch ? 1 : 0, 0, 0, 0}); }

void dev_ink_prepare(Dev *d, const char *image, double x_mm, double y_mm, double w_mm, double h_mm) {
    pthread_mutex_lock(&d->mu);
    snprintf(d->ink_img, sizeof d->ink_img, "%s", image);
    d->ink_x = x_mm; d->ink_y = y_mm; d->ink_w = w_mm; d->ink_h = h_mm;
    pthread_mutex_unlock(&d->mu);
    push(d, (Cmd){C_INK_PREPARE, 0, 0, 0, 0});
}
