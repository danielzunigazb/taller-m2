#define _GNU_SOURCE
#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <turbojpeg.h>
#include <unistd.h>

int scene_from_jpeg(const uint8_t *jpg, size_t n, Scene *out) {
    tjhandle tj = tj3Init(TJINIT_DECOMPRESS);
    if (!tj) return -1;
    int rc = -1;
    uint8_t *px = NULL;
    if (tj3DecompressHeader(tj, jpg, n) == 0) {
        int w = tj3Get(tj, TJPARAM_JPEGWIDTH), h = tj3Get(tj, TJPARAM_JPEGHEIGHT);
        tjscalingfactor sf = {1, 8};
        tj3SetScalingFactor(tj, sf);
        int sw = TJSCALED(w, sf), sh = TJSCALED(h, sf);
        px = malloc((size_t)sw * sh);
        if (px && tj3Decompress8(tj, jpg, n, px, sw, TJPF_GRAY) == 0) {
            // solo la zona central de la mesa (x 10-90 %, y 23-77 % de la imagen): ahí va el material y no llega el cabezal parado
            int rx0 = sw * 10 / 100, rx1 = sw * 90 / 100, ry0 = sh * 23 / 100, ry1 = sh * 77 / 100;
            uint8_t *roi = malloc((size_t)(rx1 - rx0) * (ry1 - ry0));
            if (roi) {
                for (int y = ry0; y < ry1; y++) memcpy(roi + (size_t)(y - ry0) * (rx1 - rx0), px + (size_t)y * sw + rx0, (size_t)(rx1 - rx0));
                free(px);
                px = roi; sw = rx1 - rx0; sh = ry1 - ry0;
            }
            // reducción por promedio de caja a 80x60
            for (int cy = 0; cy < SCENE_H; cy++)
                for (int cx = 0; cx < SCENE_W; cx++) {
                    int x0 = cx * sw / SCENE_W, x1 = (cx + 1) * sw / SCENE_W, y0 = cy * sh / SCENE_H, y1 = (cy + 1) * sh / SCENE_H;
                    if (x1 <= x0) x1 = x0 + 1;
                    if (y1 <= y0) y1 = y0 + 1;
                    long sum = 0, cnt = 0;
                    for (int y = y0; y < y1 && y < sh; y++)
                        for (int x = x0; x < x1 && x < sw; x++) { sum += px[(size_t)y * sw + x]; cnt++; }
                    out->g[cy * SCENE_W + cx] = (uint8_t)(cnt ? sum / cnt : 0);
                }
            rc = 0;
        }
    }
    free(px);
    tj3Destroy(tj);
    return rc;
}

double scene_diff(const Scene *a, const Scene *b) {
    // normaliza brillo y contraste globales (la exposición automática de la cámara varía entre fotos)
    const int N = SCENE_W * SCENE_H;
    double ma = 0, mb = 0, va = 0, vb = 0;
    for (int i = 0; i < N; i++) { ma += a->g[i]; mb += b->g[i]; }
    ma /= N; mb /= N;
    for (int i = 0; i < N; i++) { va += (a->g[i] - ma) * (a->g[i] - ma); vb += (b->g[i] - mb) * (b->g[i] - mb); }
    va = sqrt(va / N); vb = sqrt(vb / N);
    if (va < 1) va = 1;
    if (vb < 1) vb = 1;
    int changed = 0;
    for (int i = 0; i < N; i++) {
        double d = fabs((a->g[i] - ma) / va - (b->g[i] - mb) / vb);
        if (d > 0.45) changed++;
    }
    return (double)changed / N;
}

static int light_get(xt *x, int *v) {
    char err[XT_ERRLEN];
    cJSON *p = cJSON_CreateObject(), *r = NULL;
    cJSON_AddStringToObject(p, "name", "far");
    int rc = xt_request(x, "GET", "/v1/project/peripheral/fill-light", p, NULL, 5000, &r, err);
    cJSON_Delete(p);
    *v = 0;
    if (rc == 0) {
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(r, "data"), "brightness");
        if (cJSON_IsNumber(b)) *v = (int)b->valuedouble; else if (cJSON_IsString(b)) *v = atoi(b->valuestring);
    }
    cJSON_Delete(r);
    return rc;
}

static int light_set(xt *x, int v) {
    char err[XT_ERRLEN];
    cJSON *p = cJSON_CreateObject(), *d = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "name", "far");
    cJSON_AddNumberToObject(d, "brightness", v);
    int rc = xt_request(x, "PUT", "/v1/project/peripheral/fill-light", p, d, 5000, NULL, err);
    cJSON_Delete(p);
    cJSON_Delete(d);
    return rc;
}

int scene_camera_jpeg(xt *x, const char *camera, uint8_t **jpg_out, size_t *n_out, char *err) {
    cJSON *pa = cJSON_CreateObject(), *resp = NULL;
    cJSON_AddStringToObject(pa, "name", camera);
    int rc = xt_request(x, "POST", "/v1/platform/camera/snap", pa, NULL, 60000, &resp, err);
    cJSON_Delete(pa);
    int ret = -1;
    if (rc == 0) {
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(resp, "data"), "filename");
        if (cJSON_IsString(fn)) ret = xt_download(x, 5, fn->valuestring, jpg_out, n_out, NULL, NULL, err) == 0 ? 0 : -1;
        else snprintf(err, XT_ERRLEN, "la cámara no devolvió el nombre de la foto");
    }
    cJSON_Delete(resp);
    return ret;
}

int scene_capture_jpeg(xt *x, uint8_t **jpg_out, size_t *n_out, char *err) {
    int old = 0;
    light_get(x, &old);
    if (light_set(x, 100) < 0) { snprintf(err, XT_ERRLEN, "no se pudo encender la luz de la mesa"); return -1; }
    usleep(900000);
    int rc = scene_camera_jpeg(x, "far", jpg_out, n_out, err);
    light_set(x, old);
    return rc;
}

int scene_capture(xt *x, Scene *out, char *err) {
    uint8_t *jpg = NULL;
    size_t n = 0;
    if (scene_capture_jpeg(x, &jpg, &n, err) != 0) return -1;
    int rc = scene_from_jpeg(jpg, n, out);
    free(jpg);
    if (rc) snprintf(err, XT_ERRLEN, "foto de la mesa ilegible");
    return rc;
}

static int cache_path(char *out, size_t n, const char *key, int mk) {
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char dir[300];
    if (xdg && *xdg) snprintf(dir, sizeof dir, "%s/xtool-studio", xdg);
    else if (home) snprintf(dir, sizeof dir, "%s/.cache/xtool-studio", home);
    else return -1;
    if (mk) {
        char parent[300];
        snprintf(parent, sizeof parent, "%s", dir);
        char *sl = strrchr(parent, '/');
        if (sl) { *sl = 0; mkdir(parent, 0700); }
        mkdir(dir, 0700);
    }
    snprintf(out, n, "%s/scene-%s.bin", dir, key);
    return 0;
}

int scene_save(const Scene *s, const char *key) {
    char p[400];
    if (cache_path(p, sizeof p, key, 1)) return -1;
    FILE *f = fopen(p, "wb");
    if (!f) return -1;
    size_t w = fwrite(s->g, 1, sizeof s->g, f);
    fclose(f);
    return w == sizeof s->g ? 0 : -1;
}

int scene_load(Scene *s, const char *key) {
    char p[400];
    if (cache_path(p, sizeof p, key, 0)) return -1;
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    size_t r = fread(s->g, 1, sizeof s->g, f);
    fclose(f);
    return r == sizeof s->g ? 0 : -1;
}
