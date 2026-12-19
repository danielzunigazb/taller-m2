// Regresión de la detección del material con fotos reales de la M2 (tests/data).
#include "../src/camera.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
static uint8_t *rd(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) { free(b); b = NULL; } fclose(f); return b; }
int main(void) {
    CamModel m; cam_default_model(&m);
    Material t; char e[200];
    size_t n; uint8_t *b;
    // ida y vuelta de la conversión
    double u, v, x, y;
    cam_mm_to_px(&m, 100, 250, &u, &v); cam_px_to_mm(&m, u, v, &x, &y);
    CHECK(fabs(x - 100) < 0.01 && fabs(y - 250) < 0.01);
    // tira de cartón: medida con Python y verificada con un marcado real (desviación < 0,5 mm)
    b = rd("tests/data/table_strip.jpg", &n); CHECK(b);
    if (b) {
        CHECK(cam_detect_material(&m, b, n, 4.0, &t, e, sizeof e) == 0);
        CHECK(fabs(t.w - 353.3) < 2.0 && fabs(t.h - 88.4) < 2.0);
        CHECK(fabs(t.rw - 341.9) < 2.0 && fabs(t.rh - 75.5) < 2.0);
        CHECK(fabs(t.rx - 206.5) < 1.5 && fabs(t.ry - 156.7) < 1.5);
        CHECK(fabs(t.angle - 0.8) < 0.4);
        free(b);
    }
    // mesa vacía: no debe inventarse material
    b = rd("tests/data/table_empty.jpg", &n); CHECK(b);
    if (b) { CHECK(cam_detect_material(&m, b, n, 4.0, &t, e, sizeof e) != 0); free(b); }
    // cartón pequeño con dibujo grabado y surcos
    b = rd("tests/data/table_small.jpg", &n); CHECK(b);
    if (b) { CHECK(cam_detect_material(&m, b, n, 4.0, &t, e, sizeof e) == 0); CHECK(fabs(t.w - 125.8) < 3 && fabs(t.h - 89.4) < 3); free(b); }
    if (fails) return 1;
    printf("test_detect: todo OK\n");
    return 0;
}
