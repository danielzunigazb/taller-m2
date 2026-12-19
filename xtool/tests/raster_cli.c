// raster_cli imagen ancho_mm modo(0 umbral|1 difuminado) potencia velocidad x y salida.gcode mascara.png
#include "../src/job.h"
#include <stdio.h>
#include <stdlib.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"
int main(int c, char **v) {
    if (c < 10) return 2;
    Raster r; char e[200];
    if (raster_from_image(v[1], atof(v[2]), 0.1, atoi(v[3]), 128, 0, &r, e, sizeof e)) { fprintf(stderr, "%s\n", e); return 1; }
    JobParams jp = {JOB_ENGRAVE, atof(v[4]), atof(v[5]), 1, 1.0};
    double est;
    char *g = gcode_build_raster(&r, atof(v[6]), atof(v[7]), 0.1, &jp, &est, e, sizeof e);
    if (!g) { fprintf(stderr, "%s\n", e); return 1; }
    FILE *f = fopen(v[8], "w"); fputs(g, f); fclose(f);
    uint8_t *png = malloc((size_t)r.w * r.h);
    for (int i = 0; i < r.w * r.h; i++) png[i] = r.m[i] ? 0 : 255;
    stbi_write_png(v[9], r.w, r.h, 1, png, r.w);
    int on = 0; for (int i = 0; i < r.w * r.h; i++) on += r.m[i];
    printf("imagen %dx%d px (%.1f x %.1f mm), %d px a quemar, estimado %.0f s\n", r.w, r.h, r.w * 0.1, r.h * 0.1, on, est);
    return 0;
}
