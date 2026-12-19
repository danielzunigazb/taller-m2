// xtool: CLI para el xTool M2 (protocolo V2, USB/WiFi).
#define _GNU_SOURCE
#include "xtool.h"
#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define DEFAULT_IP "172.25.3.1"   // IP fija del M2 en el enlace USB (RNDIS)

static void on_event(const cJSON *msg, void *user) {
    (void)user;
    char *s = cJSON_PrintUnformatted(msg);
    printf("[evento] %s\n", s ? s : "?");
    fflush(stdout);
    free(s);
}

static void on_login(int ev, void *user) {
    (void)user;
    if (ev == XT_LOGIN_NEED_BUTTON)
        fprintf(stderr, "La máquina pide confirmación: pulsa el botón de la máquina para autorizar este ordenador…\n");
}

static void usage(const char *a0) {
    fprintf(stderr,
        "uso: %s [-i IP] [-p PUERTO] [-b SEGUNDOS] <comando>\n\n"
        "  ping                       comprobar conexión\n"
        "  info                       info de la máquina (modelo, SN, firmware)\n"
        "  status                     estado: ejecución, tapa, temperatura, estadísticas\n"
        "  get <url> [json-data]      GET de solo lectura a cualquier ruta /v1/...\n"
        "  monitor [segundos=900]      vigila el trabajo con UNA sola conexión (sin pitidos por reconexión); cancela si se abre la tapa grabando\n"
        "  pos                        posición del cabezal (mm)\n"
        "  home [all|z]               llevar el cabezal al origen\n"
        "  goto X Y [mm/min]          mover el cabezal (láser apagado) a una coordenada de la mesa\n"
        "  air N | smoke N | headfan on|off   bomba de aire, extractor (0-100) y ventilador del cabezal\n"
        "  config CLAVE JSON          cambiar un ajuste de la máquina (p. ej. config beepEnable false)\n"
        "  watch [segundos=30]        mostrar eventos que empuja la máquina\n"
        "  raw <MÉTODO> <url> [json] --yes   petición arbitraria (POST/PUT pueden mover la máquina)\n"
        "  upload-job <fichero.gcode> [grosor_mm]   sube un trabajo a la máquina SIN iniciarlo\n"
        "  pause | resume | cancel     pausar, reanudar o cancelar el trabajo en curso\n"
        "  guide on|off --yes          luz de guía (emite luz débil; tapa cerrada)\n"
        "  measure --yes               medir la altura del material (mueve Z, sin láser)\n"
        "  vibration start|stop --yes  calibración de vibración (mueve el cabezal; hasta 10 min)\n"
        "  gyro --yes                  calibración del giroscopio (máquina quieta)\n"
        "  cleanreset head|touch --yes pone a cero el contador de limpieza\n"
        "  name <nombre>               cambia el nombre de la máquina\n"
        "  start --yes                inicia el trabajo subido (el láser se enciende; con la tapa cerrada y tú delante)\n\n"
        "IP por defecto: %s (enlace USB). -b: espera máxima del botón de la máquina (por defecto 60).\n", a0, DEFAULT_IP);
}

static int print_get(xt *x, const char *url, const cJSON *data, const char *label) {
    char err[XT_ERRLEN] = "";
    cJSON *resp = NULL;
    int r = xt_request(x, "GET", url, NULL, data, 8000, &resp, err);
    if (label) printf("== %s (%s)\n", label, url);
    if (resp) {
        const cJSON *d = cJSON_GetObjectItemCaseSensitive(resp, "data");
        char *s = cJSON_Print(r == 0 && d ? d : resp);
        printf("%s\n", s ? s : "");
        free(s);
        cJSON_Delete(resp);
    }
    if (r) fprintf(stderr, "error: %s\n", err[0] ? err : "fallo");
    return r;
}

int main(int argc, char **argv) {
    const char *ip = DEFAULT_IP;
    int port = XT_DEFAULT_PORT, i = 1, btn_s = 60;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-i") && i + 1 < argc) ip = argv[++i];
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) btn_s = atoi(argv[++i]);
        else { usage(argv[0]); return 2; }
    }
    if (i >= argc) { usage(argv[0]); return 2; }
    const char *cmd = argv[i++];

    char err[XT_ERRLEN] = "";
    xt *x = xt_open(ip, port, "instruction", err);
    if (!x) { fprintf(stderr, "no se pudo conectar a %s:%d: %s\n", ip, port, err); return 1; }
    xt_set_event_cb(x, on_event, NULL);
    char saved[96] = "";
    int have = xt_token_load(ip, saved, sizeof saved);
    int lr = xt_login_ex(x, have ? saved : NULL, 8000, btn_s * 1000, on_login, NULL, err);
    if (lr != 0 && have) {   // token guardado caducado: sesión nueva
        xt_close(x);
        x = xt_open(ip, port, "instruction", err);
        if (!x) { fprintf(stderr, "no se pudo reconectar: %s\n", err); return 1; }
        xt_set_event_cb(x, on_event, NULL);
        lr = xt_login_ex(x, NULL, 8000, btn_s * 1000, on_login, NULL, err);
    }
    if (lr != 0) { fprintf(stderr, "login: %s\n", err); xt_close(x); return 1; }
    if (xt_token(x)[0]) xt_token_save(ip, xt_token(x));

    int rc = 0;
    if (!strcmp(cmd, "ping")) {
        cJSON *resp = NULL;
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        rc = xt_request(x, "GET", "/v1/user/ping", NULL, NULL, 5000, &resp, err);
        clock_gettime(CLOCK_MONOTONIC, &b);
        if (rc) fprintf(stderr, "error: %s\n", err);
        else printf("pong de %s en %.1f ms\n", ip, (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6);
        cJSON_Delete(resp);
    } else if (!strcmp(cmd, "info")) {
        rc = print_get(x, "/v1/platform/device/machine-info", NULL, NULL);
    } else if (!strcmp(cmd, "status")) {
        static const struct { const char *url, *label; } q[] = {
            {"/v1/project/running/status", "ejecución"},
            {"/v1/project/peripheral/lid", "tapa"},
            {"/v1/project/laser-head/get-temp", "temperatura cabezal"},
            {"/v1/project/process/statistics", "estadísticas"},
        };
        for (size_t k = 0; k < sizeof q / sizeof *q; k++)
            if (print_get(x, q[k].url, NULL, q[k].label)) rc = 1;
        xt_pump(x, 400);   // recoge el REPORT de estado si llega
    } else if (!strcmp(cmd, "get") && i < argc) {
        cJSON *data = i + 1 < argc ? cJSON_Parse(argv[i + 1]) : NULL;
        if (i + 1 < argc && !data) { fprintf(stderr, "json-data inválido\n"); rc = 2; }
        else rc = print_get(x, argv[i], data, NULL);
        cJSON_Delete(data);
    } else if (!strcmp(cmd, "ink-zcal")) {   // mide 4 puntos de la mesa como la calibración de Z del original; NO guarda nada
        int yes = 0; for (int k = i; k < argc; k++) if (!strcmp(argv[k], "--yes")) yes = 1;
        if (!yes) { fprintf(stderr, "ink-zcal: mueve el cabezal y baja Z en 4 puntos de la mesa; repítelo con --yes (tapa cerrada, mesa con una superficie plana)\n"); rc = 2; goto done; }
        {   cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo\n"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        static const double pts[4][2] = {{179, 122}, {245, 122}, {245, 188}, {179, 188}};
        double rspeed = 35, mn = 1e9, mx = -1e9, sum = 0;
        if (i < argc && strcmp(argv[i], "--yes")) rspeed = atof(argv[i]);
        rc = xt_home(x, "ALL", 40000, err);
        if (rc) { fprintf(stderr, "origen: %s\n", err); goto done; }
        for (int k = 0; k < 4 && !rc; k++) {
            double dv = 0; int cd = 0;
            rc = xt_measure_at_mode(x, getenv("XT_CALIB_MODE") != NULL, pts[k][0], pts[k][1], rspeed, &dv, &cd, err);
            if (rc) { fprintf(stderr, "punto %d: %s\n", k + 1, err); break; }
            printf("punto %d (%.0f, %.0f): distancia %.3f mm (código %d)\n", k + 1, pts[k][0], pts[k][1], dv, cd);
            if (dv < mn) mn = dv; if (dv > mx) mx = dv; sum += dv;
        }
        if (!rc) printf("media %.3f mm, mín %.3f, máx %.3f, rango %.3f (el original exige rango <= 2 y mín >= 28)\n", sum / 4, mn, mx, mx - mn);
        char e2[XT_ERRLEN]; xt_goto(x, 0, 0, 6000, 60000, e2);
    } else if (!strcmp(cmd, "calib-show")) {   // calib-show [SN]: lee <SN>/calib.json del cabezal instalado (solo lectura) y comprueba su MD5
        char sn[64] = "", ht[48] = "";
        cJSON *ri = NULL;
        if (i < argc) snprintf(sn, sizeof sn, "%s", argv[i]);
        else if (xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &ri, err) == 0) {
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(ri, "data");
            const cJSON *q = cJSON_GetObjectItemCaseSensitive(d, "sn"), *ty = cJSON_GetObjectItemCaseSensitive(d, "type");
            if (cJSON_IsString(q)) snprintf(sn, sizeof sn, "%s", q->valuestring);
            if (cJSON_IsString(ty)) snprintf(ht, sizeof ht, "%s", ty->valuestring);
        }
        cJSON_Delete(ri);
        if (!sn[0]) { fprintf(stderr, "calib-show: no pude saber el número de serie del cabezal\n"); rc = 1; goto done; }
        cJSON *cal = NULL;
        rc = xt_calib_read(x, sn, &cal, err);
        if (rc) { fprintf(stderr, "calib-show: %s\n", err); goto done; }
        char *tx = cJSON_Print(cal), md5[33];
        xt_calib_md5_of(cal, md5);
        printf("cabezal %s (%s)\n%s\nmd5 compacto: %s\n", sn, ht[0] ? ht : "?", tx ? tx : "{}", md5);
        free(tx); cJSON_Delete(cal);
    } else if (!strcmp(cmd, "ink-offset") && i + 1 < argc) {   // ink-offset <x_mm> <y_mm> [--yes]: guarda touch_offset_x/y en la calibración del cabezal instalado
        double ox = atof(argv[i]), oy = atof(argv[i + 1]);
        int yes = 0; for (int k = i; k < argc; k++) if (!strcmp(argv[k], "--yes")) yes = 1;
        if (fabs(ox) > 10 || fabs(oy) > 10) { fprintf(stderr, "ink-offset: desplazamiento fuera de rango (máx. 10 mm)\n"); rc = 2; goto done; }
        char sn[64] = "", ht[48] = "";
        cJSON *ri = NULL;
        if (xt_request(x, "GET", "/v1/project/laser-head/info", NULL, NULL, 5000, &ri, err) == 0) {
            const cJSON *d = cJSON_GetObjectItemCaseSensitive(ri, "data");
            const cJSON *q = cJSON_GetObjectItemCaseSensitive(d, "sn"), *ty = cJSON_GetObjectItemCaseSensitive(d, "type");
            if (cJSON_IsString(q)) snprintf(sn, sizeof sn, "%s", q->valuestring);
            if (cJSON_IsString(ty)) snprintf(ht, sizeof ht, "%s", ty->valuestring);
        }
        cJSON_Delete(ri);
        if (!sn[0]) { fprintf(stderr, "ink-offset: no pude saber el número de serie del cabezal\n"); rc = 1; goto done; }
        cJSON *cal = NULL;
        rc = xt_calib_read(x, sn, &cal, err);
        if (rc) { fprintf(stderr, "ink-offset: %s\n", err); goto done; }
        if (!cJSON_GetObjectItemCaseSensitive(cal, "sn")) cJSON_AddStringToObject(cal, "sn", sn);
        cJSON_DeleteItemFromObjectCaseSensitive(cal, "touch_offset_x"); cJSON_DeleteItemFromObjectCaseSensitive(cal, "touch_offset_y");
        cJSON_AddNumberToObject(cal, "touch_offset_x", ox); cJSON_AddNumberToObject(cal, "touch_offset_y", oy);
        cJSON_DeleteItemFromObjectCaseSensitive(cal, "timestamp"); cJSON_AddNumberToObject(cal, "timestamp", (double)time(NULL) * 1000.0);
        if (!cJSON_GetObjectItemCaseSensitive(cal, "headType")) cJSON_AddStringToObject(cal, "headType", ht[0] ? ht : "PRINT");
        char *tx = cJSON_Print(cal);
        printf("%s/calib.json quedaría así:\n%s\n", sn, tx ? tx : "{}");
        free(tx);
        if (!yes) { printf("(simulación: no se ha escrito nada; repite con --yes para guardarlo)\n"); cJSON_Delete(cal); rc = 0; goto done; }
        rc = xt_calib_write(x, sn, cal, err);
        cJSON_Delete(cal);
        if (rc) fprintf(stderr, "ink-offset: %s\n", err); else printf("guardado en la máquina\n");
    } else if (!strcmp(cmd, "ink-ztest") && i + 1 < argc) {   // ink-ztest <x> <y> <zmax> --yes: baja Z por pasos (3, 6, ... zmax) y vuelve; sin tinta
        double tx = atof(argv[i]), ty = atof(argv[i + 1]), zmax = i + 2 < argc && strcmp(argv[i + 2], "--yes") ? atof(argv[i + 2]) : 9;
        int yes = 0; for (int k = i; k < argc; k++) if (!strcmp(argv[k], "--yes")) yes = 1;
        if (zmax > 31 || zmax < 1) { fprintf(stderr, "ink-ztest: zmax debe estar entre 1 y 31 mm\n"); rc = 2; goto done; }
        if (!yes) { fprintf(stderr, "ink-ztest: baja el cabezal sobre la mesa; repítelo con --yes (tapa cerrada, mirando por la ventana)\n"); rc = 2; goto done; }
        {   cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo\n"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        rc = xt_goto3(x, tx, ty, 0, 6000, 60000, err);
        if (rc) { fprintf(stderr, "ir al punto: %s\n", err); goto done; }
        printf("sobre (%.0f, %.0f), arriba. Empiezo a bajar.\n", tx, ty); fflush(stdout);
        double steps[16]; int ns = 0;
        if (getenv("XT_ZSTEPS")) { char *cp = strdup(getenv("XT_ZSTEPS")), *tok = strtok(cp, ","); while (tok && ns < 16) { steps[ns++] = atof(tok); tok = strtok(NULL, ","); } free(cp); }
        else for (double z = 3; ns < 16; z += 3) { steps[ns++] = z > zmax ? zmax : z; if (z >= zmax) break; }
        for (int si = 0; si < ns; si++) {
            double zz = steps[si];
            if (zz > zmax) zz = zmax;
            rc = xt_goto3(x, tx, ty, zz, 300, 60000, err);
            double a, b, c3; xt_position(x, &a, &b, &c3, err);
            printf("z pedida %.1f -> posición leída x=%.2f y=%.2f z=%.2f (rc=%d)\n", zz, a, b, c3, rc); fflush(stdout);
            if (rc) break;
            sleep(zz >= zmax - 0.01 ? 12 : 6);
            if (zz >= zmax) break;
        }
        char e2[XT_ERRLEN];
        int r2 = xt_goto3(x, tx, ty, 0, 600, 60000, e2);
        double a, b, c3; xt_position(x, &a, &b, &c3, e2);
        printf("subida a z=0 (rc=%d); posición x=%.2f y=%.2f z=%.2f\n", r2, a, b, c3);
        xt_goto3(x, 0, 0, 0, 6000, 60000, e2);
    } else if (!strcmp(cmd, "ink-upload") && i < argc) {   // ink-upload <gcode.zip>: sube un trabajo de TINTA sin iniciarlo
        char ht[48] = "";
        if (xt_head_type(x, ht, sizeof ht, err) != 0 || strcmp(ht, "PRINT") != 0) { fprintf(stderr, "ink-upload: el cabezal puesto no es el de tinta (%s)\n", ht[0] ? ht : "no detectado"); rc = 1; goto done; }
        {   cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo (%s)\n", cJSON_IsString(stt) ? stt->valuestring : "?"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        FILE *zf = fopen(argv[i], "rb");
        if (!zf) { fprintf(stderr, "ink-upload: no se pudo abrir %s\n", argv[i]); rc = 1; goto done; }
        fseek(zf, 0, SEEK_END); long zn = ftell(zf); fseek(zf, 0, SEEK_SET);
        uint8_t *zb = malloc((size_t)zn);
        if (!zb || fread(zb, 1, (size_t)zn, zf) != (size_t)zn) { fprintf(stderr, "ink-upload: lectura incompleta\n"); fclose(zf); free(zb); rc = 1; goto done; }
        fclose(zf);
        rc = xt_home(x, "ALL", 40000, err);
        if (rc) { fprintf(stderr, "origen: %s\n", err); free(zb); goto done; }
        rc = xt_upload(x, 1, "gcode.zip", zb, (size_t)zn, NULL, NULL, err);
        free(zb);
        if (rc) { fprintf(stderr, "subida: %s\n", err); goto done; }
        printf("fichero aceptado por la máquina (%ld bytes)\n", zn);
        cJSON *pd = cJSON_CreateObject();
        cJSON_AddStringToObject(pd, "taskID", "");
        cJSON_AddStringToObject(pd, "workhead", "INKJET");
        cJSON_AddStringToObject(pd, "processMode", "PLANE");
        cJSON_AddStringToObject(pd, "type", "PROCESS");
        cJSON_AddStringToObject(pd, "mode", "MOTOR");
        cJSON_AddStringToObject(pd, "filetype", "ZIP");
        cJSON_AddStringToObject(pd, "filename", "gcode.zip");
        cJSON *pr = NULL;
        rc = xt_request(x, "PUT", "/v1/project/process/parameter", NULL, pd, 60000, &pr, err);
        cJSON_Delete(pd);
        { char *ps = pr ? cJSON_PrintUnformatted(pr) : NULL; printf("parámetros: %s\n", ps ? ps : "(sin respuesta)"); free(ps); }
        cJSON_Delete(pr);
        if (rc) { fprintf(stderr, "ink-upload: %s\n", err); goto done; }
        {   Scene sc;
            if (scene_capture(x, &sc, err) == 0 && scene_save(&sc, "cli") == 0)
                printf("huella de la mesa guardada: si el material se mueve antes de iniciar, start se negará.\n");
            else fprintf(stderr, "AVISO: no se pudo guardar la huella de la mesa (%s). start no podrá comprobar el material.\n", err);
        }
        { cJSON *rs = NULL; if (xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0) { const cJSON *st2 = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state"); printf("estado: %s (NO iniciado)\n", cJSON_IsString(st2) ? st2->valuestring : "?"); } cJSON_Delete(rs); }
    } else if (!strcmp(cmd, "ink-measure") && i + 1 < argc) {   // ink-measure <x> <y> --yes: mide la distancia sobre el punto (x,y) de la MESA (aplica el desfase del cabezal de tinta)
        double tx = atof(argv[i]), ty = atof(argv[i + 1]);
        int yes = 0; for (int k = i; k < argc; k++) if (!strcmp(argv[k], "--yes")) yes = 1;
        if (!yes) { fprintf(stderr, "ink-measure: baja Z sobre la pieza; repítelo con --yes (tapa cerrada)\n"); rc = 2; goto done; }
        {   cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo\n"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        double offx = getenv("INK_OFF_X") ? atof(getenv("INK_OFF_X")) : 19.73, offy = getenv("INK_OFF_Y") ? atof(getenv("INK_OFF_Y")) : 2.26;
        double dv = 0; int cd = 0;
        rc = xt_measure_at_mode(x, 0, tx - offx, ty - offy, 35, &dv, &cd, err);
        if (rc) { fprintf(stderr, "ink-measure: %s\n", err); }
        else printf("distancia sobre (%.1f, %.1f) [cabezal en %.2f, %.2f]: %.3f mm (código %d)\n", tx, ty, tx - offx, ty - offy, dv, cd);
        char e2[XT_ERRLEN]; xt_goto(x, 0, 0, 6000, 60000, e2);
    } else if (!strcmp(cmd, "fetch") && i + 2 < argc) {   // fetch <tipo> <nombre en la máquina> <fichero local>: descarga (solo lectura)
        uint8_t *buf = NULL; size_t n = 0;
        rc = xt_download(x, atoi(argv[i]), argv[i + 1], &buf, &n, NULL, NULL, err);
        if (rc) fprintf(stderr, "fetch: %s\n", err);
        else { FILE *f = fopen(argv[i + 2], "wb"); if (f) { fwrite(buf, 1, n, f); fclose(f); printf("%zu bytes -> %s\n", n, argv[i + 2]); } else { fprintf(stderr, "no se pudo escribir\n"); rc = 1; } }
        free(buf);
    } else if (!strcmp(cmd, "snap") && i + 1 < argc) {
        const char *cam = argv[i], *path = argv[i + 1];
        if (strcmp(cam, "far") && strcmp(cam, "near") && strcmp(cam, "side")) { fprintf(stderr, "cámara: far|near|side\n"); rc = 2; goto done; }
        cJSON *pa = cJSON_CreateObject();
        cJSON_AddStringToObject(pa, "name", cam);
        cJSON *resp = NULL;
        rc = xt_request(x, "POST", "/v1/platform/camera/snap", pa, NULL, 60000, &resp, err);
        cJSON_Delete(pa);
        if (rc) { fprintf(stderr, "snap: %s\n", err); cJSON_Delete(resp); goto done; }
        char *rs = cJSON_PrintUnformatted(resp);
        printf("snap -> %s\n", rs ? rs : "?");
        free(rs);
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "data"), "filename");
        if (!cJSON_IsString(fn)) { fprintf(stderr, "la respuesta no trae filename\n"); cJSON_Delete(resp); rc = 1; goto done; }
        uint8_t *img = NULL; size_t n = 0;
        rc = xt_download(x, 5, fn->valuestring, &img, &n, NULL, NULL, err);
        cJSON_Delete(resp);
        if (rc) { fprintf(stderr, "descarga: %s\n", err); goto done; }
        FILE *fo = fopen(path, "wb");
        if (!fo || fwrite(img, 1, n, fo) != n) { perror(path); rc = 1; }
        else printf("guardada %s (%zu bytes)\n", path, n);
        if (fo) fclose(fo);
        free(img);
    } else if (!strcmp(cmd, "upload-job") && i < argc) {
        {   char ht[48] = "", e3[XT_ERRLEN] = "";
            if (xt_head_type(x, ht, sizeof ht, e3) != 0 || strcmp(ht, "LASER_BLUE_10W") != 0) { fprintf(stderr, "upload-job: el cabezal puesto no es el láser azul de 10 W (%s). No se envía.\n", ht[0] ? ht : "no detectado"); rc = 1; goto done; }
        }
        double thick = i + 1 < argc ? atof(argv[i + 1]) : 1.0;
        {   // solo se sube con la máquina en reposo: con un trabajo ya cargado, los parámetros fallan y el estado queda ambiguo
            cJSON *rs0 = NULL;
            char e0[XT_ERRLEN] = "";
            int ok0 = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs0, e0) == 0;
            const cJSON *st0 = ok0 ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs0, "data"), "state") : NULL;
            int idle = cJSON_IsString(st0) && strcasecmp(st0->valuestring, "Idle") == 0;
            if (!idle) fprintf(stderr, "la máquina no está en reposo (%s): hay un trabajo pendiente. Cancélalo antes con: xtool raw POST /v1/project/device/control --params '{\"action\":\"CANCEL\"}' --yes\n", cJSON_IsString(st0) ? st0->valuestring : "?");
            cJSON_Delete(rs0);
            if (!idle) { rc = 1; goto done; }
        }
        FILE *fi = fopen(argv[i], "rb");
        if (!fi) { perror(argv[i]); rc = 1; goto done; }
        fseek(fi, 0, SEEK_END); long n = ftell(fi); fseek(fi, 0, SEEK_SET);
        uint8_t *buf = malloc((size_t)n + 1);
        if (!buf || fread(buf, 1, (size_t)n, fi) != (size_t)n) { fprintf(stderr, "no se pudo leer el fichero\n"); fclose(fi); free(buf); rc = 1; goto done; }
        fclose(fi);
        printf("subiendo %ld bytes como gcode.txt...\n", n);
        rc = xt_upload(x, 1, "gcode.txt", buf, (size_t)n, NULL, NULL, err);
        free(buf);
        if (rc) { fprintf(stderr, "subida: %s\n", err); rc = 1; goto done; }
        printf("fichero aceptado por la máquina\n");
        char tid[24];
        snprintf(tid, sizeof tid, "%08x%08x", (unsigned)time(NULL), (unsigned)(clock() ^ 0x5bd1e995));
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
        cJSON *pr = NULL;
        rc = xt_request(x, "PUT", "/v1/project/process/parameter", NULL, pd, 15000, &pr, err);
        cJSON_Delete(pd);
        char *ps = pr ? cJSON_Print(pr) : NULL;
        if (ps) printf("parámetros -> %s\n", ps);
        free(ps);
        cJSON_Delete(pr);
        if (rc) { fprintf(stderr, "parámetros: %s\n", err); rc = 1; }
        else {
            Scene sc;
            if (scene_capture(x, &sc, err) == 0 && scene_save(&sc, "cli") == 0)
                printf("huella de la mesa guardada: si el material se mueve antes de iniciar, start se negará.\n");
            else fprintf(stderr, "AVISO: no se pudo guardar la huella de la mesa (%s). start no podrá comprobar el material.\n", err);
            printf("trabajo %s listo en la máquina (NO iniciado). Usa «start --yes» para grabar.\n", tid);
        }
    } else if (!strcmp(cmd, "start")) {
        int yes = i < argc && !strcmp(argv[i], "--yes");
        if (!yes) { fprintf(stderr, "start enciende el láser y mueve la máquina. Repite con --yes si la tapa está cerrada y estás delante.\n"); rc = 2; goto done; }
        // comprobaciones previas: reposo y tapa cerrada
        cJSON *rs = NULL, *ls = NULL;
        int ok = 1;
        if (xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) != 0) ok = 0;
        else {
            const cJSON *stt = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state");
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "WorkReady") != 0) { fprintf(stderr, "no hay un trabajo listo para iniciar (estado: %s). Sube uno con upload-job\n", cJSON_IsString(stt) ? stt->valuestring : "?"); ok = 0; }
        }
        if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
            const cJSON *lid = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state");
            if (cJSON_IsTrue(lid)) { fprintf(stderr, "la tapa está ABIERTA: ciérrala antes de grabar\n"); ok = 0; }
        } else if (ok) ok = 0;
        cJSON_Delete(rs); cJSON_Delete(ls);
        if (!ok) { rc = 1; goto done; }
        {   // el material no debe haberse movido desde que se preparó el trabajo
            Scene base, now;
            if (scene_load(&base, "cli") != 0) { fprintf(stderr, "no hay huella de la mesa: vuelve a preparar el trabajo con upload-job.\n"); rc = 1; goto done; }
            if (scene_capture(x, &now, err) != 0) { fprintf(stderr, "no se pudo comprobar la mesa: %s\n", err); rc = 1; goto done; }
            double dd = scene_diff(&base, &now);
            printf("comprobación del material: cambio %.1f %% (límite %.0f %%)\n", dd * 100, SCENE_MOVED_THRESHOLD * 100);
            if (dd > SCENE_MOVED_THRESHOLD) {
                fprintf(stderr, "EL MATERIAL SE HA MOVIDO O CAMBIADO desde que se preparó el trabajo. No se graba.\nColócalo, revisa la posición y VUELVE A PREPARAR el trabajo (upload-job).\n");
                rc = 1; goto done;
            }
        }
        cJSON *pa = cJSON_CreateObject();
        cJSON_AddStringToObject(pa, "action", "START");
        cJSON *sr = NULL;
        rc = xt_request(x, "POST", "/v1/project/device/control", pa, NULL, 15000, &sr, err);
        cJSON_Delete(pa);
        char *ss = sr ? cJSON_Print(sr) : NULL;
        if (ss) printf("%s\n", ss);
        free(ss);
        cJSON_Delete(sr);
        if (rc) { fprintf(stderr, "start: %s\n", err); rc = 1; }
        else printf("inicio solicitado. Para parar de inmediato: «xtool raw POST /v1/project/device/control --params '{\"action\":\"CANCEL\"}' --yes» o abre la tapa.\n");
    } else if (!strcmp(cmd, "pos")) {
        double a, b, c2;
        rc = xt_position(x, &a, &b, &c2, err);
        if (rc) fprintf(stderr, "pos: %s\n", err); else printf("x=%.3f y=%.3f z=%.3f\n", a, b, c2);
    } else if (!strcmp(cmd, "home") || !strcmp(cmd, "goto") || !strcmp(cmd, "air") || !strcmp(cmd, "smoke") || !strcmp(cmd, "headfan") || !strcmp(cmd, "config")) {
        int moves = !strcmp(cmd, "home") || !strcmp(cmd, "goto");
        if (moves) {   // el cabezal solo se mueve con la máquina en reposo y la tapa cerrada
            cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo (%s)\n", cJSON_IsString(stt) ? stt->valuestring : "?"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta: ciérrala\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        if (!strcmp(cmd, "home")) {
            const char *ax = i < argc && !strcasecmp(argv[i], "z") ? "Z" : "ALL";
            rc = xt_home(x, ax, 30000, err);
        } else if (!strcmp(cmd, "goto") && i + 1 < argc) {
            rc = xt_goto(x, atof(argv[i]), atof(argv[i + 1]), i + 2 < argc ? atof(argv[i + 2]) : 6000, 60000, err);
        } else if (!strcmp(cmd, "air") && i < argc) rc = xt_air_pump(x, atoi(argv[i]), err);
        else if (!strcmp(cmd, "smoke") && i < argc) rc = xt_smoke_fan(x, atoi(argv[i]), err);
        else if (!strcmp(cmd, "headfan") && i < argc) rc = xt_head_fan(x, !strcasecmp(argv[i], "on"), err);
        else if (!strcmp(cmd, "config") && i + 1 < argc) {
            cJSON *v = cJSON_Parse(argv[i + 1]);
            if (!v) { fprintf(stderr, "valor JSON inválido\n"); rc = 2; }
            else { rc = xt_set_config(x, argv[i], v, err); cJSON_Delete(v); }
        } else { usage(argv[0]); rc = 2; }
        if (rc == 0) printf("ok\n"); else if (rc != 2) fprintf(stderr, "%s: %s\n", cmd, err);
    } else if (!strcmp(cmd, "pause") || !strcmp(cmd, "resume") || !strcmp(cmd, "cancel")) {
        rc = !strcmp(cmd, "pause") ? xt_job_pause(x, err) : !strcmp(cmd, "resume") ? xt_job_resume(x, err) : xt_job_cancel(x, err);
        if (rc) fprintf(stderr, "%s: %s\n", cmd, err); else printf("ok\n");
    } else if (!strcmp(cmd, "name") && i < argc) {
        rc = xt_set_name(x, argv[i], err);
        if (rc) fprintf(stderr, "name: %s\n", err); else printf("ok\n");
    } else if (!strcmp(cmd, "guide") || !strcmp(cmd, "measure") || !strcmp(cmd, "vibration") || !strcmp(cmd, "gyro") || !strcmp(cmd, "cleanreset")) {
        int yes = 0; for (int k = i; k < argc; k++) if (!strcmp(argv[k], "--yes")) yes = 1;
        int off = !strcmp(cmd, "guide") && i < argc && !strcmp(argv[i], "off");
        int stop = !strcmp(cmd, "vibration") && i < argc && !strcmp(argv[i], "stop");
        if (!yes && !off && !stop) { fprintf(stderr, "%s: esta orden actúa sobre la máquina; repítela con --yes\n", cmd); rc = 2; goto done; }
        if (!off && !stop && strcmp(cmd, "cleanreset")) {   // necesita reposo y tapa cerrada
            cJSON *rs = NULL, *ls = NULL;
            int ok = xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) == 0;
            const cJSON *stt = ok ? cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state") : NULL;
            if (!cJSON_IsString(stt) || strcasecmp(stt->valuestring, "Idle")) { fprintf(stderr, "la máquina no está en reposo (%s)\n", cJSON_IsString(stt) ? stt->valuestring : "?"); ok = 0; }
            if (ok && xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0) {
                if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"))) { fprintf(stderr, "la tapa está abierta: ciérrala\n"); ok = 0; }
            } else if (ok) ok = 0;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (!ok) { rc = 1; goto done; }
        }
        char js[320] = "";
        if (!strcmp(cmd, "guide")) rc = xt_weak_laser(x, !off, err);
        else if (!strcmp(cmd, "measure")) rc = xt_measure_height(x, 40000, js, sizeof js, err);
        else if (!strcmp(cmd, "vibration")) rc = xt_vibration_calibration(x, !stop, 600000, js, sizeof js, err);
        else if (!strcmp(cmd, "gyro")) rc = xt_gyro_calibration(x, err);
        else rc = xt_reset_clean_time(x, i < argc && !strcmp(argv[i], "touch"), err);
        if (rc) fprintf(stderr, "%s: %s\n", cmd, err); else printf("ok %s\n", js);
    } else if (!strcmp(cmd, "media") && i < argc) {
        const char *cam = argv[i];
        int secs = i + 1 < argc ? atoi(argv[i + 1]) : 5;
        if (!xt_media_channel(x, err)) { fprintf(stderr, "media: %s\n", err); rc = 1; goto done; }
        rc = xt_camera_live(x, cam, 1, err);
        printf("camera/live start %s -> %s\n", cam, rc ? err : "ok");
        struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
        int n = 0, bins[64] = {0}; size_t bytes = 0;
        for (;;) {
            struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
            double el = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
            if (el > secs) break;
            uint8_t *p; size_t l; int ty;
            int r = xt_media_recv(x, 200, &p, &l, &ty);
            if (r < 0) { printf("canal cerrado\n"); break; }
            if (r == 0) continue;
            n++; bytes += l;
            { int sec = (int)el; if (sec >= 0 && sec < 64) bins[sec]++; }
            if (n <= 4) { printf("trama %d tipo=%d len=%zu:", n, ty, l); for (size_t k = 0; k < l && k < 16; k++) printf(" %02x", p[k]); printf("\n"); }
            free(p);
        }
        struct timespec t2; clock_gettime(CLOCK_MONOTONIC, &t2);
        double el = (t2.tv_sec - t0.tv_sec) + (t2.tv_nsec - t0.tv_nsec) / 1e9;
        printf("%d tramas en %.1f s = %.1f fps, %.2f MB/s\n", n, el, n / el, bytes / el / 1e6);
        printf("tramas por segundo:"); for (int k = 0; k < secs && k < 64; k++) printf(" %d", bins[k]); printf("\n");
        xt_camera_live(x, cam, 0, err);
    } else if (!strcmp(cmd, "monitor")) {
        int secs = i < argc ? atoi(argv[i]) : 900, seen_play = 0;
        char last[40] = "";
        for (int t = 0; t < secs && rc == 0; t++) {
            cJSON *rs = NULL, *ls = NULL;
            if (xt_request(x, "GET", "/v1/project/running/status", NULL, NULL, 5000, &rs, err) != 0) { fprintf(stderr, "se perdió la conexión: %s\n", err); rc = 1; cJSON_Delete(rs); break; }
            const cJSON *st = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(rs, "data"), "state");
            int lid = 0;
            if (xt_request(x, "GET", "/v1/project/peripheral/lid", NULL, NULL, 5000, &ls, err) == 0)
                lid = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(ls, "data"), "state"));
            const char *name = cJSON_IsString(st) ? st->valuestring : "?";
            if (strcmp(name, last)) { printf("%s tapa=%s\n", name, lid ? "ABIERTA" : "cerrada"); fflush(stdout); snprintf(last, sizeof last, "%s", name); }
            int playing = !strcasecmp(name, "WorkPlay");
            if (playing) seen_play = 1;
            if (playing && lid) {
                fprintf(stderr, "TAPA ABIERTA grabando: cancelo\n");
                cJSON *pa = cJSON_CreateObject(); cJSON_AddStringToObject(pa, "action", "CANCEL");
                xt_request(x, "POST", "/v1/project/device/control", pa, NULL, 10000, NULL, err);
                cJSON_Delete(pa); cJSON_Delete(rs); cJSON_Delete(ls); rc = 1; break;
            }
            int fin = seen_play && !playing;
            cJSON_Delete(rs); cJSON_Delete(ls);
            if (fin) { printf("fin\n"); break; }
            xt_pump(x, 1000);
        }
    } else if (!strcmp(cmd, "watch")) {
        int secs = i < argc ? atoi(argv[i]) : 30;
        printf("escuchando %d s (Ctrl+C para salir)\n", secs);
        if (xt_pump(x, secs * 1000) < 0) { fprintf(stderr, "conexión cerrada por la máquina\n"); rc = 1; }
    } else if (!strcmp(cmd, "raw") && i + 1 < argc) {
        const char *method = argv[i], *url = argv[i + 1];
        int yes = 0;
        const char *json = NULL, *params_json = NULL;
        for (int k = i + 2; k < argc; k++) {
            if (!strcmp(argv[k], "--yes")) yes = 1;
            else if (!strcmp(argv[k], "--params") && k + 1 < argc) params_json = argv[++k];
            else json = argv[k];
        }
        if (strcmp(method, "GET") != 0 && !yes) {
            fprintf(stderr, "%s %s puede mover o modificar la máquina. Repite con --yes si estás seguro.\n", method, url);
            rc = 2;
        } else {
            cJSON *data = json ? cJSON_Parse(json) : NULL;
            cJSON *pa = params_json ? cJSON_Parse(params_json) : NULL;
            cJSON *resp = NULL;
            rc = xt_request(x, method, url, pa, data, 15000, &resp, err);
            cJSON_Delete(pa);
            char *s = resp ? cJSON_Print(resp) : NULL;
            if (s) printf("%s\n", s);
            if (rc) fprintf(stderr, "error: %s\n", err);
            free(s);
            cJSON_Delete(resp);
            cJSON_Delete(data);
        }
    } else {
        usage(argv[0]);
        rc = 2;
    }
done:
    xt_close(x);
    return rc ? 1 : 0;
}
