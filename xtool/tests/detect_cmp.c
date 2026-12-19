// detect_cmp foto.jpg [margen] -> detección del material
#include "../src/camera.h"
#include <stdio.h>
#include <stdlib.h>
int main(int c, char **v) {
    if (c < 2) return 2;
    FILE *f = fopen(v[1], "rb"); if (!f) { perror(v[1]); return 1; }
    fseek(f, 0, SEEK_END); size_t n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n); if (fread(b, 1, n, f) != n) return 1; fclose(f);
    CamModel m; cam_default_model(&m);
    Material mat; char e[200] = "";
    int rc = cam_detect_material(&m, b, n, c > 2 ? atof(v[2]) : 4.0, &mat, e, sizeof e);
    if (rc) { printf("no detectado: %s\n", e); return 1; }
    printf("material %.1f x %.1f mm  giro %.2f°  centro (%.1f, %.1f)  ocupa %.1f%%\n", mat.w, mat.h, mat.angle, mat.cx, mat.cy, mat.area_pct);
    printf("rectángulo limpio %.1f x %.1f mm en (%.1f, %.1f)\n", mat.rw, mat.rh, mat.rx, mat.ry);
    double u, w2, x, y; cam_mm_to_px(&m, 216, 170, &u, &w2); cam_px_to_mm(&m, u, w2, &x, &y);
    printf("ida y vuelta px<->mm de (216,170): (%.3f, %.3f)\n", x, y);
    return 0;
}
