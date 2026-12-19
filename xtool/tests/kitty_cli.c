// kitty_cli dir x0 y0 : genera engrave.gcode, holes.gcode, outer.gcode a partir de los SVG de dir
#include "../src/job.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int emit(const char *dir, const char *name, char *g) {
    char p[600]; snprintf(p, sizeof p, "%s/%s.gcode", dir, name);
    FILE *f = fopen(p, "w"); if (!f) return 1; fputs(g, f); fclose(f); free(g); return 0;
}
int main(int c, char **v) {
    if (c < 4) return 2;
    const char *dir = v[1]; double X = atof(v[2]), Y = atof(v[3]); char e[200], p[600];
    JobParams en = {JOB_ENGRAVE, 30, 40, 1, 3.0}, cut = {JOB_CUT, 100, 5, 3, 3.0};
    double est;
    Raster r; snprintf(p, sizeof p, "%s/engrave.png", dir);
    if (raster_from_image(p, 38.5, 0.1, RASTER_THRESHOLD, 128, 0, &r, e, sizeof e)) { fprintf(stderr, "%s\n", e); return 1; }
    char *g = gcode_build_raster(&r, X, Y, 0.1, &en, &est, e, sizeof e);
    if (!g) { fprintf(stderr, "grabado: %s\n", e); return 1; }
    int on = 0; for (int i = 0; i < r.w * r.h; i++) on += r.m[i];
    printf("grabado: %dx%d px, %d a quemar, est %.0f s\n", r.w, r.h, on, est); emit(dir, "engrave", g); raster_free(&r);
    const char *names[2] = {"holes", "outer"}; double w[2] = {3.5, 38.5}, cx[2] = {19.25, 19.25}, cy[2] = {26.95, 41.25};
    for (int i = 0; i < 2; i++) {
        Paths a = {0}, b = {0}; snprintf(p, sizeof p, "%s/%s.svg", dir, names[i]);
        if (svg_load(p, &a, e, sizeof e)) { fprintf(stderr, "%s: %s\n", names[i], e); return 1; }
        double x0, y0, x1, y1; paths_bbox(&a, &x0, &y0, &x1, &y1);
        printf("%s: %d trazados, caja %.2f x %.2f\n", names[i], a.n, x1 - x0, y1 - y0);
        if (paths_place(&a, &b, X + cx[i], Y + cy[i], w[i], 0)) { fprintf(stderr, "colocar\n"); return 1; }
        g = gcode_build(&b, &cut, &est, e, sizeof e);
        if (!g) { fprintf(stderr, "%s: %s\n", names[i], e); return 1; }
        printf("%s: est %.0f s\n", names[i], est); emit(dir, names[i], g);
        paths_free(&a); paths_free(&b);
    }
    return 0;
}
