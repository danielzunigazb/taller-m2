#define _POSIX_C_SOURCE 200809L
#include "web-design.h"
#include "job.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool number(const struct evkeyvalq *headers, const char *key, double lo, double hi, double *out) {
    const char *text = evhttp_find_header(headers, key);
    if (!text || !*text) return false;
    char *end;
    double value = strtod(text, &end);
    if (*end || !isfinite(value) || value < lo || value > hi) return false;
    *out = value;
    return true;
}

static bool tag(const char *value, const char *literal) { return value && strcmp(value, literal) == 0; }

static int vector_job(const uint8_t *bytes, size_t size, double x, double y, double width,
                      double rotation, const JobParams *process, char **gcode, double *seconds, char err[256]) {
    if (size > 512 * 1024 || memchr(bytes, 0, size)) {
        snprintf(err, 256, "El SVG debe ser texto y ocupar como máximo 512 KB.");
        return -1;
    }
    char *text = malloc(size + 1);
    if (!text) return -1;
    memcpy(text, bytes, size);
    text[size] = 0;
    Paths source = {0}, placed = {0};
    int rc = svg_load_text(text, &source, err, 256);
    free(text);
    if (rc == 0) {
        size_t points = 0;
        for (int i = 0; i < source.n; ++i) points += (size_t)source.p[i].n;
        if (source.n > 4000 || points > 80000) {
            snprintf(err, 256, "El SVG tiene demasiados trazos. Simplifica el dibujo.");
        } else if (paths_place(&source, &placed, x, y, width, rotation) != 0) {
            snprintf(err, 256, "No pude colocar el dibujo.");
        } else {
            *gcode = gcode_build(&placed, process, seconds, err, 256);
        }
    }
    paths_free(&placed);
    paths_free(&source);
    return *gcode ? 0 : -1;
}

static int bitmap_job(const struct evkeyvalq *headers, const uint8_t *bytes, size_t size,
                      double x, double y, double width, const JobParams *process, char **gcode,
                      double *seconds, char err[256]) {
    double pitch, threshold;
    const char *method = evhttp_find_header(headers, "X-Mesa-Method");
    if (!number(headers, "X-Mesa-Pitch", 0.2, 0.6, &pitch) ||
        !number(headers, "X-Mesa-Threshold", 0, 255, &threshold) ||
        (!tag(method, "threshold") && !tag(method, "dither"))) {
        snprintf(err, 256, "Comprueba el tramado y el paso de grabado.");
        return -1;
    }
    Raster raster = {0};
    if (raster_from_bytes(bytes, size, width, pitch, tag(method, "dither") ? RASTER_DITHER : RASTER_THRESHOLD,
                         (int)threshold, 0, &raster, err, 256) == 0) {
        if ((size_t)raster.w * raster.h * process->passes > 1800000) {
            snprintf(err, 256, "El grabado tiene demasiados puntos. Reduce el ancho o aumenta el paso.");
        } else {
            double x0 = x - raster.w * pitch / 2;
            double y0 = y - raster.h * pitch / 2;
            *gcode = gcode_build_raster(&raster, x0, y0, pitch, process, seconds, err, 256);
        }
    }
    raster_free(&raster);
    return *gcode ? 0 : -1;
}

static int render_segments(char *gcode, struct evbuffer *preview) {
    if (evbuffer_add_printf(preview, "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 432 339\">"
                            "<path fill=\"none\" stroke=\"#62d7ff\" stroke-width=\".28\" "
                            "stroke-linecap=\"round\" d=\"") < 0) return -1;
    double x = 0, y = 0, power = 0;
    const size_t limit = 16 * 1024 * 1024;
    char *next_line;
    for (char *line = strtok_r(gcode, "\n", &next_line); line; line = strtok_r(NULL, "\n", &next_line)) {
        if (line[0] != 'G' || (line[1] != '0' && line[1] != '1')) continue;
        double nx = x, ny = y;
        for (const char *word = line + 2; *word; ++word) {
            if (*word == 'X') nx = strtod(word + 1, NULL);
            else if (*word == 'Y') ny = strtod(word + 1, NULL);
            else if (*word == 'S') power = strtod(word + 1, NULL);
        }
        if (line[1] == '1' && power > 0 && (nx != x || ny != y)) {
            if (evbuffer_get_length(preview) > limit ||
                evbuffer_add_printf(preview, "M%.3f %.3fL%.3f %.3f", x, y, nx, ny) < 0) return -1;
        }
        x = nx;
        y = ny;
    }
    return evbuffer_add_printf(preview, "\"/></svg>") < 0 ? -1 : 0;
}

int web_design_preview(const struct evkeyvalq *headers, const uint8_t *bytes, size_t size,
                       struct evbuffer *preview, WebPlan *plan, char err[256]) {
    *plan = (WebPlan){0};
    snprintf(err, 256, "No pude calcular este trabajo.");
    const char *format = evhttp_find_header(headers, "X-Mesa-Format");
    const char *operation = evhttp_find_header(headers, "X-Mesa-Operation");
    bool vector = tag(format, "svg");
    if (!bytes || !size || size > WEB_DESIGN_MAX || (!vector && !tag(format, "image"))) {
        snprintf(err, 256, "Elige un archivo SVG, PNG o JPG de hasta 8 MB.");
        return -1;
    }
    JobParams process = {.mode = tag(operation, "cut") ? JOB_CUT : JOB_ENGRAVE};
    double cx, cy, width, rotation, passes;
    if ((!tag(operation, "engrave") && !tag(operation, "cut")) || (!vector && process.mode == JOB_CUT) ||
        !number(headers, "X-Mesa-X", 0, BED_W, &cx) ||
        !number(headers, "X-Mesa-Y", 0, BED_H, &cy) ||
        !number(headers, "X-Mesa-Width", 1, BED_W, &width) ||
        !number(headers, "X-Mesa-Rotation", -180, 180, &rotation) || (!vector && rotation != 0) ||
        !number(headers, "X-Mesa-Thickness", 0, 30, &process.thickness) ||
        !number(headers, "X-Mesa-Power", 1, job_max_power(process.mode), &process.power_pct) ||
        !number(headers, "X-Mesa-Speed", job_min_speed(process.mode), job_max_speed(), &process.speed_mms) ||
        !number(headers, "X-Mesa-Passes", 1, 10, &passes) || floor(passes) != passes) {
        snprintf(err, 256, "Revisa la colocación, la operación y los límites de sus ajustes.");
        return -1;
    }
    process.passes = (int)passes;
    char *gcode = NULL;
    double seconds = 0;
    int rc = vector ? vector_job(bytes, size, cx, cy, width, rotation, &process, &gcode, &seconds, err)
                    : bitmap_job(headers, bytes, size, cx, cy, width, &process, &gcode, &seconds, err);
    if (rc == 0) {
        const double box[] = {0, 0, BED_W, BED_H};
        rc = gcode_lint(gcode, box, job_max_power(process.mode) * 10, job_min_speed(process.mode) * 60,
                        job_max_speed() * 60, err, 256);
    }
    if (rc == 0) {
        char *copy = strdup(gcode);
        if (!copy || render_segments(copy, preview)) {
            snprintf(err, 256, "No pude dibujar la vista previa del trazado.");
            rc = -1;
        }
        free(copy);
    }
    if (rc == 0) *plan = (WebPlan){gcode, process, cx, cy, seconds};
    else free(gcode);
    return rc;
}
