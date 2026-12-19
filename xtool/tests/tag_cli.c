// tag_cli dir X Y W H holeX holeY holeD grosor : etiqueta = grabado (engrave.png) + agujero (holes.svg) + contorno (outer.svg)
#include "../src/job.h"
#include <stdio.h>
#include <stdlib.h>
static int emit(const char *dir, const char *name, char *g) {
    char p[600]; snprintf(p, sizeof p, "%s/%s.gcode", dir, name);
    FILE *f = fopen(p, "w"); if (!f) return 1; fputs(g, f); fclose(f); free(g); return 0;
}
int main(int c, char **v) {
    if (c < 10) return 2;
    const char *dir = v[1]; double X = atof(v[2]), Y = atof(v[3]), W = atof(v[4]), H = atof(v[5]), hx = atof(v[6]), hy = atof(v[7]), hd = atof(v[8]), th = atof(v[9]);
    char e[200], p[600]; double est;
    double enp = getenv("EN_P") ? atof(getenv("EN_P")) : 60, env_ = getenv("EN_V") ? atof(getenv("EN_V")) : 80;
    int cutn = getenv("CUT_N") ? atoi(getenv("CUT_N")) : 2;
    JobParams en = {JOB_ENGRAVE, enp, env_, 1, th}, cut = {JOB_CUT, 100, 5, cutn, th};
    Raster r; snprintf(p, sizeof p, "%s/engrave.png", dir);
    if (raster_from_image(p, W, 0.1, RASTER_THRESHOLD, 128, 0, &r, e, sizeof e)) { fprintf(stderr, "%s\n", e); return 1; }
    char *g = gcode_build_raster(&r, X, Y, 0.1, &en, &est, e, sizeof e);
    if (!g) { fprintf(stderr, "grabado: %s\n", e); return 1; }
    int on = 0; for (int i = 0; i < r.w * r.h; i++) on += r.m[i];
    printf("grabado: %dx%d px, %d a quemar, est %.0f s\n", r.w, r.h, on, est); emit(dir, "engrave", g); raster_free(&r);
    const char *nm[2] = {"holes", "outer"}; double w[2] = {hd, W}, cx[2] = {hx, W / 2}, cy[2] = {hy, H / 2};
    for (int i = 0; i < 2; i++) {
        Paths a = {0}, b = {0}; snprintf(p, sizeof p, "%s/%s.svg", dir, nm[i]);
        if (svg_load(p, &a, e, sizeof e)) { fprintf(stderr, "%s: %s\n", nm[i], e); return 1; }
        if (paths_place(&a, &b, X + cx[i], Y + cy[i], w[i], 0)) { fprintf(stderr, "colocar\n"); return 1; }
        g = gcode_build(&b, &cut, &est, e, sizeof e);
        if (!g) { fprintf(stderr, "%s: %s\n", nm[i], e); return 1; }
        printf("%s: est %.0f s\n", nm[i], est); emit(dir, nm[i], g);
        paths_free(&a); paths_free(&b);
    }
    return 0;
}
