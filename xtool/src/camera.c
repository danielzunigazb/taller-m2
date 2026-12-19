#define _GNU_SOURCE
#include "camera.h"

#include <cjson/cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <turbojpeg.h>

void cam_default_model(CamModel *m) {
    *m = (CamModel){
        .fx = 894.4210205078125, .fy = 894.403076171875, .cx = 1262.6651611328125, .cy = 994.6060180664063,
        .k1 = 0.4394034147262573, .k2 = 0.023649174720048904, .k3 = 8.2811588072218e-05,
        .k4 = 0.7148724794387817, .k5 = 0.08760623633861542, .k6 = 0.0012984124477952719,
        .p1 = -3.7332947613322176e-06, .p2 = -5.2541508921422064e-05,
        // medido con un corte circular de 73 mm centrado en (216,170); validado después con un marcado: desviación < 0,5 mm
        .u0 = -0.022253, .v0 = 0.092549, .scale = 0.007039,
        .image_w = 2592, .image_h = 1944};
}

int cam_load_intrinsics(CamModel *m, const char *json) {
    cJSON *j = cJSON_Parse(json);
    if (!j) return -1;
#define GET(f, key) do { const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key); if (!cJSON_IsNumber(v)) { cJSON_Delete(j); return -1; } m->f = v->valuedouble; } while (0)
    GET(fx, "fx"); GET(fy, "fy"); GET(cx, "cx"); GET(cy, "cy");
    GET(k1, "k1"); GET(k2, "k2"); GET(k3, "k3"); GET(k4, "k4"); GET(k5, "k5"); GET(k6, "k6");
    GET(p1, "p1"); GET(p2, "p2");
#undef GET
    cJSON_Delete(j);
    return 0;
}

// píxel de la imagen -> coordenadas normalizadas sin distorsión (iterativo)
static void undistort(const CamModel *m, double u, double v, double *xo, double *yo) {
    double xd = (u - m->cx) / m->fx, yd = (v - m->cy) / m->fy, x = xd, y = yd;
    for (int i = 0; i < 40; i++) {
        double r2 = x * x + y * y;
        double num = 1 + m->k1 * r2 + m->k2 * r2 * r2 + m->k3 * r2 * r2 * r2;
        double den = 1 + m->k4 * r2 + m->k5 * r2 * r2 + m->k6 * r2 * r2 * r2;
        double rad = num / den;
        double dx = 2 * m->p1 * x * y + m->p2 * (r2 + 2 * x * x);
        double dy = m->p1 * (r2 + 2 * y * y) + 2 * m->p2 * x * y;
        x = (xd - dx) / rad;
        y = (yd - dy) / rad;
    }
    *xo = x; *yo = y;
}

void cam_px_to_mm(const CamModel *m, double u, double v, double *x, double *y) {
    double nx, ny;
    undistort(m, u, v, &nx, &ny);
    *x = (nx - m->u0) / m->scale + 216.0;
    *y = (ny - m->v0) / m->scale + 170.0;
}

void cam_mm_to_px(const CamModel *m, double x, double y, double *u, double *v) {
    double nx = (x - 216.0) * m->scale + m->u0, ny = (y - 170.0) * m->scale + m->v0;
    double r2 = nx * nx + ny * ny;
    double num = 1 + m->k1 * r2 + m->k2 * r2 * r2 + m->k3 * r2 * r2 * r2;
    double den = 1 + m->k4 * r2 + m->k5 * r2 * r2 + m->k6 * r2 * r2 * r2;
    double rad = num / den;
    double xd = nx * rad + 2 * m->p1 * nx * ny + m->p2 * (r2 + 2 * nx * nx);
    double yd = ny * rad + m->p1 * (r2 + 2 * ny * ny) + 2 * m->p2 * nx * ny;
    *u = xd * m->fx + m->cx;
    *v = yd * m->fy + m->cy;
}

static void seterr(char *e, size_t n, const char *s) { if (e && n) snprintf(e, n, "%s", s); }

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static double percentile(double *v, int n, double p) {
    if (n <= 0) return 0;
    qsort(v, (size_t)n, sizeof *v, cmp_d);
    double idx = p / 100.0 * (n - 1);
    int lo = (int)floor(idx), hi = (int)ceil(idx);
    return v[lo] + (v[hi] - v[lo]) * (idx - lo);
}

// erosión/dilatación 3x3 sobre máscara binaria w*h
static void morph(uint8_t *m, uint8_t *tmp, int w, int h, int dilate) {
    memcpy(tmp, m, (size_t)w * h);
    for (int y = 1; y < h - 1; y++)
        for (int x = 1; x < w - 1; x++) {
            int any = 0, all = 1;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) { uint8_t v = tmp[(y + dy) * w + x + dx]; any |= v; all &= v; }
            m[y * w + x] = dilate ? any : all;
        }
}

int cam_detect_material(const CamModel *cm, const uint8_t *jpg, size_t n, double margin, Material *out, char *err, size_t errn) {
    memset(out, 0, sizeof *out);
    tjhandle tj = tj3Init(TJINIT_DECOMPRESS);
    if (!tj) { seterr(err, errn, "sin memoria"); return -1; }
    if (tj3DecompressHeader(tj, jpg, n) != 0) { tj3Destroy(tj); seterr(err, errn, "foto ilegible"); return -1; }
    int W = tj3Get(tj, TJPARAM_JPEGWIDTH), H = tj3Get(tj, TJPARAM_JPEGHEIGHT);
    tjscalingfactor sf = {1, 2};
    tj3SetScalingFactor(tj, sf);
    int sw = TJSCALED(W, sf), sh = TJSCALED(H, sf);
    uint8_t *g = malloc((size_t)sw * sh);
    if (!g || tj3Decompress8(tj, jpg, n, g, sw, TJPF_GRAY) != 0) { free(g); tj3Destroy(tj); seterr(err, errn, "no se pudo decodificar la foto"); return -1; }
    tj3Destroy(tj);
    double fx = (double)W / sw, fy = (double)H / sh;   // de la imagen reducida a píxeles completos

    // zona de búsqueda (en píxeles completos): la parte central de la mesa
    int rx0 = (int)(260 / fx), rx1 = (int)(2350 / fx), ry0 = (int)(450 / fy), ry1 = (int)(1500 / fy);
    if (rx1 > sw - 2) rx1 = sw - 2;
    if (ry1 > sh - 2) ry1 = sh - 2;
    int rw = rx1 - rx0, rh = ry1 - ry0;
    double *vals = malloc((size_t)rw * rh * sizeof *vals);
    for (int y = 0; y < rh; y++) for (int x = 0; x < rw; x++) vals[y * rw + x] = g[(ry0 + y) * sw + rx0 + x];
    double p20 = percentile(vals, rw * rh, 20), p95 = percentile(vals, rw * rh, 95);
    free(vals);
    double thr = p20 + 0.28 * (p95 - p20);   // bajo: el cartón en sombra sigue siendo mucho más claro que la rejilla negra
    if (p95 - p20 < 40) { free(g); seterr(err, errn, "no hay contraste suficiente (¿luz apagada?)"); return -1; }

    uint8_t *mask = calloc((size_t)sw * sh, 1), *tmp = malloc((size_t)sw * sh);
    for (int y = ry0; y < ry1; y++) for (int x = rx0; x < rx1; x++) mask[y * sw + x] = g[y * sw + x] > thr;
    free(g);
    for (int i = 0; i < 2; i++) morph(mask, tmp, sw, sh, 0);   // apertura: quita ruido fino
    for (int i = 0; i < 2; i++) morph(mask, tmp, sw, sh, 1);

    // mayor componente conexa (relleno por pila)
    int *lab = calloc((size_t)sw * sh, sizeof *lab), *stack = malloc((size_t)sw * sh * sizeof *stack);
    int best = 0, bestn = 0, cur = 0;
    for (int s0 = 0; s0 < sw * sh; s0++) {
        if (!mask[s0] || lab[s0]) continue;
        cur++;
        int sp = 0, cnt = 0;
        stack[sp++] = s0; lab[s0] = cur;
        while (sp) {
            int p = stack[--sp];
            cnt++;
            int px = p % sw, py = p / sw;
            const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int k = 0; k < 4; k++) {
                int qx = px + nb[k][0], qy = py + nb[k][1];
                if (qx < 0 || qy < 0 || qx >= sw || qy >= sh) continue;
                int q = qy * sw + qx;
                if (mask[q] && !lab[q]) { lab[q] = cur; stack[sp++] = q; }
            }
        }
        if (cnt > bestn) { bestn = cnt; best = cur; }
    }
    free(stack);
    out->area_pct = 100.0 * bestn / ((double)rw * rh);
    if (bestn < 0.02 * rw * rh) { free(mask); free(tmp); free(lab); seterr(err, errn, "no se ve material sobre la mesa"); return -1; }

    // relleno de huecos: lo que no se alcanza desde el borde de la zona de búsqueda, sin cruzar el material, es material
    // (los surcos de corte o el dibujo grabado no deben partir el contorno)
    uint8_t *bg = calloc((size_t)sw * sh, 1);
    int *st2 = malloc((size_t)sw * sh * sizeof *st2);
    int sp2 = 0;
    for (int y = ry0; y < ry1; y++)
        for (int x = rx0; x < rx1; x++)
            if ((x == rx0 || x == rx1 - 1 || y == ry0 || y == ry1 - 1) && lab[y * sw + x] != best && !bg[y * sw + x]) { bg[y * sw + x] = 1; st2[sp2++] = y * sw + x; }
    while (sp2) {
        int p = st2[--sp2], px = p % sw, py = p / sw;
        const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int k = 0; k < 4; k++) {
            int qx = px + nb[k][0], qy = py + nb[k][1];
            if (qx < rx0 || qy < ry0 || qx >= rx1 || qy >= ry1) continue;
            int q = qy * sw + qx;
            if (!bg[q] && lab[q] != best) { bg[q] = 1; st2[sp2++] = q; }
        }
    }
    free(st2);
    for (int y = ry0; y < ry1; y++) for (int x = rx0; x < rx1; x++) if (!bg[y * sw + x]) lab[y * sw + x] = best;

    // contorno de la componente -> mm (solo píxeles que tocan el exterior alcanzable: los huecos interiores no cuentan)
    size_t cap = 4096, np = 0;
    double *P = malloc(cap * 2 * sizeof *P);
    for (int y = 1; y < sh - 1; y++)
        for (int x = 1; x < sw - 1; x++) {
            if (lab[y * sw + x] != best) continue;
            if (!(bg[y * sw + x + 1] || bg[y * sw + x - 1] || bg[(y + 1) * sw + x] || bg[(y - 1) * sw + x])) continue;
            if (np + 1 > cap) { cap *= 2; P = realloc(P, cap * 2 * sizeof *P); }
            cam_px_to_mm(cm, (x + 0.5) * fx, (y + 0.5) * fy, &P[2 * np], &P[2 * np + 1]);
            np++;
        }
    free(bg);
    free(mask); free(tmp); free(lab);
    if (np < 100) { free(P); seterr(err, errn, "contorno demasiado pequeño"); return -1; }

    double mx = 0, my = 0;
    for (size_t i = 0; i < np; i++) { mx += P[2 * i]; my += P[2 * i + 1]; }
    mx /= np; my /= np;
    // giro: el de menor rectángulo envolvente
    double bestA = 1e300, theta = 0;
    for (int a = 0; a <= 240; a++) {
        double ang = -6.0 + 0.05 * a, t = ang * M_PI / 180, c = cos(t), s = sin(t);
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (size_t i = 0; i < np; i++) {
            double dx = P[2 * i] - mx, dy = P[2 * i + 1] - my;
            double qx = dx * c + dy * s, qy = -dx * s + dy * c;
            if (qx < x0) x0 = qx; if (qx > x1) x1 = qx; if (qy < y0) y0 = qy; if (qy > y1) y1 = qy;
        }
        double ar = (x1 - x0) * (y1 - y0);
        if (ar < bestA) { bestA = ar; theta = ang; }
    }
    double t = theta * M_PI / 180, c = cos(t), s = sin(t);
    double *Q = malloc(np * 2 * sizeof *Q);
    double qx0 = 1e300, qx1 = -1e300, qy0 = 1e300, qy1 = -1e300;
    for (size_t i = 0; i < np; i++) {
        double dx = P[2 * i] - mx, dy = P[2 * i + 1] - my;
        Q[2 * i] = dx * c + dy * s; Q[2 * i + 1] = -dx * s + dy * c;
        if (Q[2 * i] < qx0) qx0 = Q[2 * i]; if (Q[2 * i] > qx1) qx1 = Q[2 * i];
        if (Q[2 * i + 1] < qy0) qy0 = Q[2 * i + 1]; if (Q[2 * i + 1] > qy1) qy1 = Q[2 * i + 1];
    }
    double W0 = qx1 - qx0, H0 = qy1 - qy0, mqx = (qx0 + qx1) / 2, mqy = (qy0 + qy1) / 2;

    // borde de cada lado = percentil del tramo central (ignora esquinas rotas y lengüetas)
    double *buf = malloc(np * sizeof *buf);
    double edge[4];
    for (int side = 0; side < 4; side++) {
        int k = 0;
        for (size_t i = 0; i < np; i++) {
            double x = Q[2 * i], y = Q[2 * i + 1];
            int ok;
            if (side < 2) ok = fabs(y - mqy) < 0.30 * H0 && (side == 0 ? x < mqx : x > mqx);
            else ok = fabs(x - mqx) < 0.35 * W0 && (side == 2 ? y < mqy : y > mqy);
            if (ok) buf[k++] = side < 2 ? x : y;
        }
        edge[side] = k ? percentile(buf, k, (side == 0 || side == 2) ? 90 : 10) : 0;
    }
    if (getenv("CAM_DEBUG")) fprintf(stderr, "box q: x %.1f..%.1f y %.1f..%.1f  edges L%.1f R%.1f T%.1f B%.1f  np=%zu\n", qx0, qx1, qy0, qy1, edge[0], edge[1], edge[2], edge[3], np);
    free(buf); free(Q); free(P);
    double L = edge[0] + margin, R = edge[1] - margin, T = edge[2] + margin, B = edge[3] - margin;
    out->w = W0; out->h = H0; out->angle = theta;
    out->cx = mx + mqx * c - mqy * s;      // centro de la caja, no el centroide de los puntos del borde
    out->cy = my + mqx * s + mqy * c;
    out->rw = R - L; out->rh = B - T;
    double qcx = (L + R) / 2, qcy = (T + B) / 2;
    out->rx = mx + qcx * c - qcy * s;     // de vuelta al marco de la máquina (inversa de la rotación)
    out->ry = my + qcx * s + qcy * c;
    out->found = out->rw > 5 && out->rh > 5;
    if (!out->found) { seterr(err, errn, W0 < 40 || H0 < 40 ? "no se ve material sobre la mesa" : "el material es demasiado pequeño para el margen elegido"); return -1; }
    // coherencia: el material debe estar sobre la mesa (432 x 339 mm) y tener un tamaño razonable
    if (out->cx < 10 || out->cx > 422 || out->cy < 10 || out->cy > 329 || out->w < 15 || out->h < 15 || out->w > 430 || out->h > 345) {
        out->found = 0;
        seterr(err, errn, "lo que se ve no parece material sobre la mesa");
        return -1;
    }
    return 0;
}

void cam_rectify(const CamModel *m, const uint8_t *rgba, int w, int h, uint8_t *out, int ow, int oh, double pxmm) {
    for (int j = 0; j < oh; j++)
        for (int i = 0; i < ow; i++) {
            double u, v;
            cam_mm_to_px(m, (i + 0.5) / pxmm, (j + 0.5) / pxmm, &u, &v);
            // El modelo está calibrado a image_w x image_h; el vídeo llega a otra resolución con la misma proporción.
            u *= (double)w / m->image_w;
            v *= (double)h / m->image_h;
            uint8_t *o = out + ((size_t)j * ow + i) * 4;
            if (u < 0 || v < 0 || u >= w - 1 || v >= h - 1) { o[0] = o[1] = o[2] = 40; o[3] = 255; continue; }
            int x0 = (int)u, y0 = (int)v;
            double fx = u - x0, fy = v - y0;
            const uint8_t *p00 = rgba + ((size_t)y0 * w + x0) * 4, *p10 = p00 + 4, *p01 = p00 + (size_t)w * 4, *p11 = p01 + 4;
            for (int k = 0; k < 3; k++)
                o[k] = (uint8_t)((p00[k] * (1 - fx) + p10[k] * fx) * (1 - fy) + (p01[k] * (1 - fx) + p11[k] * fx) * fy + 0.5);
            o[3] = 255;
        }
}
