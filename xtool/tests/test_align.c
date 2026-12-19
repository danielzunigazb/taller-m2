// Prueba de la alineación con fotos cenitales sintéticas: se "imprime" una capa conocida sobre el material
// (posición, escala y giro exactos) y se comprueba que align_* la recupera.
#include "../src/align.h"
#include "../src/job.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { PW = 864, PH = 678 };
static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static uint8_t *rd(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*n);
    if (fread(b, 1, *n, f) != *n) { free(b); b = NULL; }
    fclose(f);
    return b;
}

static double lcg_state = 12345;
static double noise(void) { lcg_state = fmod(lcg_state * 1103515245.0 + 12345.0, 2147483648.0); return lcg_state / 2147483648.0 - 0.5; }

// Mesa oscura con una pieza de papel y una capa impresa encima (ref sobre el rectángulo cx,cy,width,angle).
static uint8_t *make_photo(AlignMaterial *mat, const uint8_t *ref, int rw, int rh, double cx, double cy, double width, double angle) {
    uint8_t *p = malloc((size_t)PW * PH * 4);
    *mat = (AlignMaterial){true, 216, 170, 260, 190, 2.0};
    double mt = mat->angle * M_PI / 180, mc = cos(mt), ms = sin(mt);
    double s = width / rw, t = angle * M_PI / 180, c = cos(t), sn = sin(t);
    for (int j = 0; j < PH; ++j)
        for (int i = 0; i < PW; ++i) {
            double x = (i + 0.5) / 2, y = (j + 0.5) / 2;
            uint8_t *o = p + ((size_t)j * PW + i) * 4;
            double dx = x - mat->cx, dy = y - mat->cy, u = dx * mc + dy * ms, v = -dx * ms + dy * mc;
            double paper[3] = {232, 226, 214};
            double light = 1.0 - 0.14 * (x / 432.0) - 0.06 * (y / 339.0);
            double rgb[3];
            if (fabs(u) > mat->w / 2 || fabs(v) > mat->h / 2) { rgb[0] = rgb[1] = rgb[2] = 38 + 8 * ((int)(x / 10) % 2); }
            else {
                for (int k = 0; k < 3; ++k) rgb[k] = paper[k] * light;
                if (ref) {
                    double ox = x - cx, oy = y - cy, qx = (ox * c + oy * sn) / s + rw / 2.0, qy = (-ox * sn + oy * c) / s + rh / 2.0;
                    if (qx >= 0 && qy >= 0 && qx < rw - 1 && qy < rh - 1) {
                        const uint8_t *r = ref + ((size_t)(int)qy * rw + (int)qx) * 4;
                        for (int k = 0; k < 3; ++k) {
                            double blended = (r[k] * r[3] + 255.0 * (255 - r[3])) / 255.0;
                            rgb[k] *= 0.15 + 0.85 * blended / 255.0;   // la tinta nunca llega a negro puro sobre papel
                        }
                    }
                }
                for (int k = 0; k < 3; ++k) rgb[k] += 5 * noise();
            }
            for (int k = 0; k < 3; ++k) o[k] = (uint8_t)fmax(0, fmin(255, rgb[k]));
            o[3] = 255;
        }
    return p;
}

static void check_reference(const char *name, const uint8_t *ref, int rw, int rh, double cx, double cy, double width, double angle) {
    AlignMaterial mat;
    uint8_t *photo = make_photo(&mat, ref, rw, rh, cx, cy, width, angle);
    AlignFit fit;
    char err[200] = "";
    clock_t t0 = clock();
    int rc = align_reference(photo, PW, PH, 2.0, &mat, ref, rw, rh, &fit, err, sizeof err);
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("%-22s rc=%d  centro (%.2f, %.2f) ancho %.2f giro %.2f  ncc %.2f conf %.2f  %.1f s  %s\n",
           name, rc, fit.cx, fit.cy, fit.width, fit.angle, fit.ncc, fit.confidence, secs, rc ? err : "");
    CHECK(rc == 0);
    if (!rc) {
        CHECK(hypot(fit.cx - cx, fit.cy - cy) < 1.5);
        CHECK(fabs(fit.width / width - 1) < 0.02);
        CHECK(fabs(fit.angle - angle) < 1.0);
        CHECK(fit.confidence > 0.6);
    }
    CHECK(secs < 6.0);
    free(photo);
}

int main(void) {
    size_t n;
    uint8_t *file = rd("tests/data/prueba.png", &n);
    CHECK(file);
    if (!file) return 1;
    int rw, rh;
    uint8_t *ref = job_image_rgba(file, n, &rw, &rh);
    CHECK(ref);
    if (!ref) return 1;
    check_reference("capa 120 mm +7°", ref, rw, rh, 200, 160, 120, 7);
    check_reference("capa 80 mm -12°", ref, rw, rh, 250, 190, 80, -12);
    check_reference("capa 200 mm 0°", ref, rw, rh, 215, 175, 200, 0);

    // Sin la capa en la foto no debe inventarse una colocación fiable.
    AlignMaterial mat;
    uint8_t *empty = make_photo(&mat, NULL, rw, rh, 0, 0, 1, 0);
    AlignFit fit;
    char err[200] = "";
    int rc = align_reference(empty, PW, PH, 2.0, &mat, ref, rw, rh, &fit, err, sizeof err);
    printf("%-22s rc=%d  ncc %.2f conf %.2f  %s\n", "foto sin tinta", rc, fit.ncc, fit.confidence, err);
    CHECK(rc != 0 || fit.confidence < 0.35);
    free(empty);

    // Detección de la pieza: una hoja de 136 x 98 mm girada 3° con borde nítido, entre manchas de luz anchas y claras
    // (las del LED) que no son rectangulares y que antes se confundían con el material.
    {
        uint8_t *img = calloc((size_t)PW * PH, 4);
        const double glares[4][2] = {{80, 90}, {790, 110}, {70, 560}, {800, 540}};
        double c3 = cos(3 * M_PI / 180), s3 = sin(3 * M_PI / 180);
        for (int j = 0; j < PH; ++j)
            for (int i = 0; i < PW; ++i) {
                double v = 6;
                for (int g = 0; g < 4; ++g) {
                    double dx = (i - glares[g][0]) / 190.0, dy = (j - glares[g][1]) / 110.0;
                    v += 240 * exp(-(dx * dx + dy * dy) * 1.6);
                }
                double dx = i - 430, dy = j - 303, u = dx * c3 + dy * s3, w = -dx * s3 + dy * c3;
                if (fabs(u) <= 136 && fabs(w) <= 98) v = 215;   // 2 px/mm: 136 x 98 mm
                if (v > 255) v = 255;
                uint8_t *o = img + ((size_t)j * PW + i) * 4;
                o[0] = o[1] = o[2] = (uint8_t)v; o[3] = 255;
            }
        AlignMaterial piece;
        int prc = align_find_piece(img, PW, PH, 2.0, NULL, &piece);
        printf("%-22s rc=%d  centro (%.1f, %.1f) %.1f x %.1f giro %.1f\n", "pieza entre luces", prc, piece.cx, piece.cy, piece.w, piece.h, piece.angle);
        CHECK(prc == 0);
        if (!prc) {
            CHECK(hypot(piece.cx - 215, piece.cy - 151.5) < 2.0);
            CHECK((fabs(piece.w - 136) < 4 && fabs(piece.h - 98) < 4) || (fabs(piece.w - 98) < 4 && fabs(piece.h - 136) < 4));
        }
        free(img);
    }

    // Modo rectángulo: bloque sólido de 110 x 70 mm girado -5° y una imagen cuyo contenido tiene proporción 1,5.
    int sw = 300, sh = 200;
    uint8_t *solid = malloc((size_t)sw * sh * 4), *plain = malloc((size_t)sw * sh * 4);
    for (int j = 0; j < sh; ++j)
        for (int i = 0; i < sw; ++i) {
            uint8_t *o = solid + ((size_t)j * sw + i) * 4, *q = plain + ((size_t)j * sw + i) * 4;
            int inside = i >= 30 && i < 270 && j >= 20 && j < 180;
            o[0] = o[1] = o[2] = inside ? 20 : 255; o[3] = 255;
            memcpy(q, o, 4);
        }
    uint8_t *photo = make_photo(&mat, solid, sw, sh, 230, 150, 110.0 / 240 * 300, -5);   // el bloque mide 110 mm de ancho
    rc = align_rectangle(photo, PW, PH, 2.0, &mat, plain, sw, sh, &fit, err, sizeof err);
    printf("%-22s rc=%d  centro (%.2f, %.2f) ancho %.2f giro %.2f conf %.2f  %s\n", "rectángulo", rc, fit.cx, fit.cy, fit.width, fit.angle, fit.confidence, rc ? err : fit.note);
    CHECK(rc == 0);
    if (!rc) {
        CHECK(hypot(fit.cx - 230, fit.cy - 150) < 2.0);
        CHECK(fabs(fit.width - 110.0 / 240 * 300) < 4.0);
        CHECK(fabs(fit.angle + 5) < 1.5);
    }
    free(photo); free(solid); free(plain); free(ref); free(file);
    if (fails) return 1;
    printf("test_align: todo OK\n");
    return 0;
}
