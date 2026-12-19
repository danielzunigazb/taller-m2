// Cadena completa del ajuste (foto JPEG de la cámara -> vista cenital -> alineación) con una foto real de la M2
// (tests/data/table_small.jpg) a la que se le "imprime" encima una capa conocida.
#include "../src/camera.h"
#include "../src/job.h"
#include "../src/web-fit.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <turbojpeg.h>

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

// Pinta `ref` sobre la foto en coordenadas de cámara: centro, ancho (mm) y giro dados, sobre la mesa.
static uint8_t *print_layer(const uint8_t *jpeg, size_t n, const uint8_t *ref, int rw, int rh,
                            double cx, double cy, double width, double angle, size_t *out_size) {
    tjhandle d = tj3Init(TJINIT_DECOMPRESS);
    tj3DecompressHeader(d, jpeg, n);
    int w = tj3Get(d, TJPARAM_JPEGWIDTH), h = tj3Get(d, TJPARAM_JPEGHEIGHT);
    uint8_t *px = malloc((size_t)w * h * 3);
    tj3Decompress8(d, jpeg, n, px, 0, TJPF_RGB);
    tj3Destroy(d);
    CamModel m;
    cam_default_model(&m);
    double s = width / rw, t = angle * M_PI / 180, c = cos(t), sn = sin(t), reach = hypot(width, rh * s) / 2 + 2;
    for (int v = 0; v < h; ++v)
        for (int u = 0; u < w; ++u) {
            double x, y;
            cam_px_to_mm(&m, u * (double)m.image_w / w, v * (double)m.image_h / h, &x, &y);
            double ox = x - cx, oy = y - cy;
            if (fabs(ox) > reach || fabs(oy) > reach) continue;
            double qx = (ox * c + oy * sn) / s + rw / 2.0, qy = (-ox * sn + oy * c) / s + rh / 2.0;
            if (qx < 0 || qy < 0 || qx >= rw - 1 || qy >= rh - 1) continue;
            const uint8_t *r = ref + ((size_t)(int)qy * rw + (int)qx) * 4;
            uint8_t *o = px + ((size_t)v * w + u) * 3;
            for (int k = 0; k < 3; ++k) {
                double blended = (r[k] * r[3] + 255.0 * (255 - r[3])) / 255.0;
                o[k] = (uint8_t)(o[k] * (0.15 + 0.85 * blended / 255.0));
            }
        }
    tjhandle e = tj3Init(TJINIT_COMPRESS);
    tj3Set(e, TJPARAM_QUALITY, 90);
    tj3Set(e, TJPARAM_SUBSAMP, TJSAMP_420);
    uint8_t *jpg = NULL;
    size_t jn = 0;
    tj3Compress8(e, px, w, 0, h, TJPF_RGB, &jpg, &jn);
    tj3Destroy(e);
    free(px);
    uint8_t *copy = malloc(jn);
    memcpy(copy, jpg, jn);
    tj3Free(jpg);
    *out_size = jn;
    return copy;
}

int main(void) {
    size_t n, pn;
    uint8_t *photo = rd("tests/data/table_small.jpg", &n), *png = rd("tests/data/prueba.png", &pn);
    CHECK(photo && png);
    if (!photo || !png) return 1;
    AlignMaterial surface;
    char err[XT_ERRLEN] = "";
    CHECK(web_find_surface(photo, n, &surface, err) == 0);
    if (surface.found) {
        CHECK(fabs(fmax(surface.w, surface.h) - 125.8) < 4.0);
        CHECK(fabs(fmin(surface.w, surface.h) - 89.4) < 4.0);
    }
    size_t empty_size;
    uint8_t *empty = rd("tests/data/table_empty.jpg", &empty_size);
    CHECK(empty);
    if (empty) {
        CHECK(web_find_surface(empty, empty_size, &surface, err) != 0);
        free(empty);
    }
    err[0] = '\0';
    int rw, rh;
    uint8_t *ref = job_image_rgba(png, pn, &rw, &rh);
    CamModel model;
    cam_default_model(&model);
    Material mat;
    CHECK(cam_detect_material(&model, photo, n, 4.0, &mat, err, sizeof err) == 0);
    double cx = mat.cx + 3, cy = mat.cy - 2, width = 75, angle = 4;
    size_t printed_size;
    uint8_t *printed = print_layer(photo, n, ref, rw, rh, cx, cy, width, angle, &printed_size);

    AlignFit fit;
    bool used = false;
    clock_t t0 = clock();
    int rc = web_color_fit(printed, printed_size, png, pn, png, pn, &fit, &used, err);
    printf("foto real + capa  rc=%d ref=%d  centro (%.2f, %.2f) [real %.2f, %.2f] ancho %.2f [%.0f] giro %.2f [%.0f]  ncc %.2f conf %.2f  %.1f s  %s\n",
           rc, used, fit.cx, fit.cy, cx, cy, fit.width, width, fit.angle, angle, fit.ncc, fit.confidence,
           (double)(clock() - t0) / CLOCKS_PER_SEC, rc ? err : "");
    CHECK(rc == 0 && used);
    if (!rc) {
        CHECK(hypot(fit.cx - cx, fit.cy - cy) < 2.0);
        CHECK(fabs(fit.width / width - 1) < 0.03);
        CHECK(fabs(fit.angle - angle) < 1.5);
        CHECK(fit.confidence > 0.6);
    }
    // Una capa que no está en la foto no debe dar una colocación fiable. Este cartón lleva grabado el dibujo de
    // prueba (que sí se encuentra), así que se usa otra imagen cualquiera como referencia equivocada.
    size_t wn;
    uint8_t *wrong = rd("tests/data/table_strip.jpg", &wn);
    CHECK(wrong);
    if (wrong) {
        CHECK(web_find_surface(wrong, wn, &surface, err) == 0);
        if (surface.found) {
            CHECK(fabs(fmax(surface.w, surface.h) - 353.3) < 4.0);
            CHECK(fabs(fmin(surface.w, surface.h) - 88.4) < 4.0);
        }
        rc = web_color_fit(photo, n, wrong, wn, wrong, wn, &fit, &used, err);
        printf("referencia ajena  rc=%d  conf %.2f  %s\n", rc, fit.confidence, rc ? err : fit.note);
        CHECK(rc != 0 || fit.confidence < 0.5);
        free(wrong);
    }
    // Sin archivo de la capa impresa se ajusta al rectángulo de la tinta.
    rc = web_color_fit(printed, printed_size, NULL, 0, png, pn, &fit, &used, err);
    printf("sin referencia    rc=%d ref=%d  conf %.2f  %s\n", rc, used, fit.confidence, rc ? err : fit.note);
    CHECK(!used);
    free(printed); free(ref); free(png); free(photo);
    if (fails) return 1;
    printf("test_web_fit: todo OK\n");
    return 0;
}
