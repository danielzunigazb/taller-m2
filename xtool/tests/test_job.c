// Tests del módulo de trabajos: verificador de seguridad y generador. Uso: test_job [svg mode power speed passes cx cy w rot]
// Con argumentos, imprime el G-code generado por stdout (para compararlo con el motor original).
#include "../src/job.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FALLO %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *GOOD =
    "# JS002 HEAD\nG0 X0 Y0 U0 F7200\n# JS002 VECTOR HEAD\nM1001 S1P0B1\nM1002 S0P0A150\nM32 X1000Y1000\n"
    "G0X100Y100\nG1X110Y100S150F3000\nG1X110Y110\nG0X100Y100\nG1X100Y110S150F3000\n"
    "# JS002 END\nG1 Z0 F1200 S0\nG1 X0 Y0 U0 F18000\n";
static const double BOX[4] = {95, 95, 115, 115};

static void lint_cases(void) {
    char e[200];
    CHECK(gcode_lint(GOOD, BOX, 200, 180, 3600, e, sizeof e) == 0);

    // el defecto real que tuve: comentario fusionado con el primer movimiento
    const char *fused = "# JS002 HEAD\n# blockConfig={\"a\": 1} G0X100Y100\nG1X110Y100S150F3000\nG1 Z0 F1200 S0\n";
    CHECK(gcode_lint(fused, BOX, 200, 180, 3600, e, sizeof e) != 0);

    // láser encendido desde el origen (sin G0 de posicionamiento)
    const char *fromorigin = "G0 X0 Y0 U0 F7200\nG1X110Y100S150F3000\nG1 Z0 F1200 S0\n";
    CHECK(gcode_lint(fromorigin, BOX, 200, 180, 3600, e, sizeof e) != 0);

    // potencia, velocidad y zona
    CHECK(gcode_lint(GOOD, BOX, 100, 180, 3600, e, sizeof e) != 0);            // S150 > 100
    CHECK(gcode_lint(GOOD, BOX, 200, 180, 1000, e, sizeof e) != 0);            // F3000 > 1000
    CHECK(gcode_lint(GOOD, BOX, 200, 4000, 6000, e, sizeof e) != 0);           // F3000 < 4000
    const double small[4] = {95, 95, 105, 115};
    CHECK(gcode_lint(GOOD, small, 200, 180, 3600, e, sizeof e) != 0);          // X110 fuera de la zona
    // sin apagar al final
    const char *noend = "G0X100Y100\nG1X110Y100S150F3000\n";
    CHECK(gcode_lint(noend, BOX, 200, 180, 3600, e, sizeof e) != 0);
    // comando desconocido
    const char *bad = "G0X100Y100\nM3 S1000\nG1X110Y100S150F3000\nG1 Z0 F1200 S0\n";
    CHECK(gcode_lint(bad, BOX, 200, 180, 3600, e, sizeof e) != 0);
    // fuera de la mesa
    const char *oob = "G0X100Y100\nG1X500Y100S150F3000\nG1 Z0 F1200 S0\n";
    const double wide[4] = {0, 0, 600, 600};
    CHECK(gcode_lint(oob, wide, 200, 180, 3600, e, sizeof e) != 0);
}

static void build_cases(const char *svg) {
    Paths src, placed;
    char e[200];
    CHECK(svg_load(svg, &src, e, sizeof e) == 0);
    if (!src.n) return;
    CHECK(paths_place(&src, &placed, 216, 170, 68, 0) == 0);
    double x0, y0, x1, y1;
    paths_bbox(&placed, &x0, &y0, &x1, &y1);
    CHECK(fabs((x0 + x1) / 2 - 216) < 0.01 && fabs((y0 + y1) / 2 - 170) < 0.01);
    CHECK(fabs((x1 - x0) - 68) < 0.01);

    JobParams jp = {JOB_MARK, 15, 50, 1, 1.0};
    double est = 0;
    char *g = gcode_build(&placed, &jp, &est, e, sizeof e);
    CHECK(g != NULL);
    if (g) {
        double box[4] = {x0 - 1, y0 - 1, x1 + 1, y1 + 1};
        CHECK(gcode_lint(g, box, 150, 180, 6000, e, sizeof e) == 0);
        CHECK(est > 10 && est < 600);
        free(g);
    }
    // límites del generador
    JobParams bad = {JOB_MARK, 90, 50, 1, 1.0};
    CHECK(gcode_build(&placed, &bad, NULL, e, sizeof e) == NULL);          // 90 % marcando: no
    bad = (JobParams){JOB_CUT, 80, 1, 1, 1.0};
    CHECK(gcode_build(&placed, &bad, NULL, e, sizeof e) == NULL);          // 1 mm/s: demasiado lento
    Paths off;
    paths_place(&src, &off, 420, 170, 68, 0);                               // se sale de la mesa por la derecha
    CHECK(gcode_build(&off, &jp, NULL, e, sizeof e) == NULL);
    paths_free(&off);
    paths_free(&placed);
    paths_free(&src);
}

static void raster_cases(void) {
    Raster r; char e[200];
    CHECK(raster_from_image("tests/data/prueba.png", 30, 0.1, RASTER_DITHER, 128, 0, &r, e, sizeof e) == 0);
    if (!r.m) return;
    CHECK(r.w == 300 && r.h == 225);
    JobParams jp = {JOB_ENGRAVE, 30, 80, 1, 1.0};
    double est = 0;
    char *g = gcode_build_raster(&r, 60, 60, 0.1, &jp, &est, e, sizeof e);
    CHECK(g != NULL);
    if (g) {
        double box[4] = {58.5, 58.5, 91.5, 84.0};
        CHECK(gcode_lint(g, box, 300.5, 4799, 4801, e, sizeof e) == 0);
        CHECK(est > 20 && est < 400);
        CHECK(strstr(g, "# JS002 BITMAP HEAD") && strstr(g, "G1F4800S0"));
        free(g);
    }
    CHECK(gcode_build_raster(&r, 420, 60, 0.1, &jp, NULL, e, sizeof e) == NULL);          // se sale de la mesa
    JobParams bad = {JOB_ENGRAVE, 90, 80, 1, 1.0};
    CHECK(gcode_build_raster(&r, 60, 60, 0.1, &bad, NULL, e, sizeof e) == NULL);          // potencia excesiva
    raster_free(&r);
    CHECK(raster_from_image("tests/data/no_existe.png", 30, 0.1, RASTER_THRESHOLD, 128, 0, &r, e, sizeof e) != 0);
}

int main(int argc, char **argv) {
    if (argc >= 10) {
        Paths src, placed;
        char e[200];
        if (svg_load(argv[1], &src, e, sizeof e)) { fprintf(stderr, "%s\n", e); return 1; }
        paths_place(&src, &placed, atof(argv[6]), atof(argv[7]), atof(argv[8]), atof(argv[9]));
        JobParams jp = {atoi(argv[2]), atof(argv[3]), atof(argv[4]), atoi(argv[5]), 1.0};
        double est;
        char *g = gcode_build(&placed, &jp, &est, e, sizeof e);
        if (!g) { fprintf(stderr, "%s\n", e); return 1; }
        fputs(g, stdout);
        double x0, y0, x1, y1;
        paths_bbox(&placed, &x0, &y0, &x1, &y1);
        double box[4] = {x0 - 1, y0 - 1, x1 + 1, y1 + 1};
        int r = gcode_lint(g, box, jp.mode == JOB_CUT ? 1000 : 600, 180, 6000, e, sizeof e);
        fprintf(stderr, "lint: %s %s | tiempo estimado %.0f s\n", r ? "FALLA" : "OK", r ? e : "", est);
        return r ? 1 : 0;
    }
    lint_cases();
    raster_cases();
    if (argc >= 2) build_cases(argv[1]);
    if (fails) { fprintf(stderr, "%d fallos\n", fails); return 1; }
    printf("test_job: todo OK\n");
    return 0;
}
