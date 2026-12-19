#define _GNU_SOURCE
#include "job.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../third_party/stb_image.h"
#define NANOSVG_IMPLEMENTATION
#include "../third_party/nanosvg.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

double job_max_power(JobMode m) { return m == JOB_CUT ? 100.0 : 60.0; }
double job_min_speed(JobMode m) { return m == JOB_CUT ? 3.0 : 8.0; }
double job_max_speed(void) { return 100.0; }

static void seterr(char *err, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void seterr(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

// ------------------------------------------------------------------ rutas
void paths_free(Paths *p) {
    if (!p) return;
    for (int i = 0; i < p->n; i++) free(p->p[i].xy);
    free(p->p);
    p->p = NULL;
    p->n = 0;
}

void paths_bbox(const Paths *p, double *x0, double *y0, double *x1, double *y1) {
    double ax = 1e30, ay = 1e30, bx = -1e30, by = -1e30;
    for (int i = 0; i < p->n; i++)
        for (int k = 0; k < p->p[i].n; k++) {
            double x = p->p[i].xy[2 * k], y = p->p[i].xy[2 * k + 1];
            if (x < ax) ax = x;
            if (x > bx) bx = x;
            if (y < ay) ay = y;
            if (y > by) by = y;
        }
    *x0 = ax; *y0 = ay; *x1 = bx; *y1 = by;
}

static int add_poly(Paths *o, float *xy, int n, int closed) {
    Poly *np = realloc(o->p, (size_t)(o->n + 1) * sizeof *np);
    if (!np) return -1;
    o->p = np;
    o->p[o->n++] = (Poly){xy, n, closed};
    return 0;
}

// Douglas-Peucker (iterativo): quita puntos alineados dentro de la tolerancia
static int simplify(float *xy, int n, double tol, float *out) {
    if (n < 3) { memcpy(out, xy, (size_t)n * 2 * sizeof *xy); return n; }
    char *keep = calloc((size_t)n, 1);
    int (*stk)[2] = malloc((size_t)n * sizeof *stk);
    if (!keep || !stk) {
        free(keep);
        free(stk);
        return -1;
    }
    int sp = 0;
    keep[0] = keep[n - 1] = 1;
    stk[sp][0] = 0; stk[sp][1] = n - 1; sp++;
    while (sp) {
        sp--;
        int a = stk[sp][0], b = stk[sp][1];
        double ax = xy[2 * a], ay = xy[2 * a + 1], bx = xy[2 * b], by = xy[2 * b + 1];
        double dx = bx - ax, dy = by - ay, L = hypot(dx, dy), md = -1;
        int mi = -1;
        for (int i = a + 1; i < b; i++) {
            double d = L < 1e-9 ? hypot(xy[2 * i] - ax, xy[2 * i + 1] - ay) : fabs(dy * (xy[2 * i] - ax) - dx * (xy[2 * i + 1] - ay)) / L;
            if (d > md) { md = d; mi = i; }
        }
        if (md > tol && mi > 0) {
            keep[mi] = 1;
            stk[sp][0] = a; stk[sp][1] = mi; sp++;
            stk[sp][0] = mi; stk[sp][1] = b; sp++;
        }
    }
    int m = 0;
    for (int i = 0; i < n; i++) if (keep[i]) { out[2 * m] = xy[2 * i]; out[2 * m + 1] = xy[2 * i + 1]; m++; }
    free(keep); free(stk);
    return m;
}

static int flatten_cubic(const float *pts, float tol_mm, float k, float **buf, int *n, int *cap) {
    // pts: 4 puntos (x,y) en px de SVG; k convierte a mm
    for (int i = 0; i < 8; i++) if (!isfinite(pts[i])) return -1;
    double chord = 0;
    for (int i = 0; i < 3; i++)
        chord += hypot((double)pts[2 * i + 2] - pts[2 * i],
                       (double)pts[2 * i + 3] - pts[2 * i + 1]) * k;
    int steps = (int)ceil(fmin(400, fmax(4, chord / (tol_mm * 8.0f))));
    for (int s = 1; s <= steps; s++) {
        float t = (float)s / steps, u = 1 - t;
        float x = u * u * u * pts[0] + 3 * u * u * t * pts[2] + 3 * u * t * t * pts[4] + t * t * t * pts[6];
        float y = u * u * u * pts[1] + 3 * u * u * t * pts[3] + 3 * u * t * t * pts[5] + t * t * t * pts[7];
        if (!isfinite(x) || !isfinite(y) || *n >= 1000000) return -1;
        if (*n + 1 > *cap) {
            int next_cap = *cap * 2;
            float *next = realloc(*buf, (size_t)next_cap * 2 * sizeof(float));
            if (!next) return -1;
            *buf = next;
            *cap = next_cap;
        }
        (*buf)[2 * *n] = x * k;
        (*buf)[2 * *n + 1] = y * k;
        (*n)++;
    }
    return 0;
}

static int svg_load_parsed(NSVGimage *img, Paths *out, char *err, size_t errn) {
    memset(out, 0, sizeof *out);
    if (!img) { seterr(err, errn, "no se pudo leer el SVG"); return -1; }
    const float k = 25.4f / 96.0f;   // px de SVG -> mm
    for (NSVGshape *sh = img->shapes; sh; sh = sh->next) {
        if (!(sh->flags & NSVG_FLAGS_VISIBLE)) continue;
        for (NSVGpath *pa = sh->paths; pa; pa = pa->next) {
            if (pa->npts < 4) continue;
            int cap = 64, n = 0;
            float *buf = malloc((size_t)cap * 2 * sizeof(float));
            if (!buf) { paths_free(out); nsvgDelete(img); seterr(err, errn, "sin memoria"); return -1; }
            buf[0] = pa->pts[0] * k; buf[1] = pa->pts[1] * k; n = 1;
            for (int i = 0; i + 3 < pa->npts; i += 3) {
                if (flatten_cubic(&pa->pts[2 * i], 0.05f, k, &buf, &n, &cap) != 0) {
                    free(buf); paths_free(out); nsvgDelete(img);
                    seterr(err, errn, "trazo SVG inválido, demasiado complejo o sin memoria");
                    return -1;
                }
            }
            if (n < 2) { free(buf); continue; }
            float *sm = malloc((size_t)n * 2 * sizeof(float));
            int simplified = sm ? simplify(buf, n, 0.004, sm) : -1;
            free(buf);
            if (simplified < 0) {
                free(sm); paths_free(out); nsvgDelete(img); seterr(err, errn, "sin memoria"); return -1;
            }
            buf = sm;
            n = simplified;
            if (add_poly(out, buf, n, pa->closed ? 1 : 0)) { free(buf); paths_free(out); nsvgDelete(img); seterr(err, errn, "sin memoria"); return -1; }
        }
    }
    nsvgDelete(img);
    if (out->n == 0) { seterr(err, errn, "el SVG no tiene trazos dibujables"); return -1; }
    double x0, y0, x1, y1;
    paths_bbox(out, &x0, &y0, &x1, &y1);
    if (!(x1 - x0 > 0.01 || y1 - y0 > 0.01)) { paths_free(out); seterr(err, errn, "el dibujo es demasiado pequeño"); return -1; }
    for (int i = 0; i < out->n; i++)
        for (int j = 0; j < out->p[i].n; j++) { out->p[i].xy[2 * j] -= (float)x0; out->p[i].xy[2 * j + 1] -= (float)y0; }
    return 0;
}

int svg_load(const char *file, Paths *out, char *err, size_t errn) {
    return svg_load_parsed(nsvgParseFromFile(file, "px", 96.0f), out, err, errn);
}

int svg_load_text(char *text, Paths *out, char *err, size_t errn) {
    return svg_load_parsed(nsvgParse(text, "px", 96.0f), out, err, errn);
}

int paths_place(const Paths *src, Paths *dst, double cx, double cy, double w, double rot_deg) {
    memset(dst, 0, sizeof *dst);
    double x0, y0, x1, y1;
    paths_bbox(src, &x0, &y0, &x1, &y1);
    double sw = x1 - x0;
    if (sw < 1e-6) sw = 1e-6;
    double s = w / sw, mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
    double a = rot_deg * M_PI / 180.0, ca = cos(a), sa = sin(a);
    for (int i = 0; i < src->n; i++) {
        float *xy = malloc((size_t)src->p[i].n * 2 * sizeof(float));
        if (!xy) { paths_free(dst); return -1; }
        for (int j = 0; j < src->p[i].n; j++) {
            double x = (src->p[i].xy[2 * j] - mx) * s, y = (src->p[i].xy[2 * j + 1] - my) * s;
            xy[2 * j] = (float)(cx + x * ca - y * sa);
            xy[2 * j + 1] = (float)(cy + x * sa + y * ca);
            if (!isfinite(xy[2 * j]) || !isfinite(xy[2 * j + 1])) { free(xy); paths_free(dst); return -1; }
        }
        if (add_poly(dst, xy, src->p[i].n, src->p[i].closed)) { free(xy); paths_free(dst); return -1; }
    }
    return 0;
}

// ------------------------------------------------------------------ orden de trazos
static double poly_area(const Poly *p) {
    double a = 0;
    for (int i = 0; i + 1 < p->n; i++) a += (double)p->xy[2 * i] * p->xy[2 * i + 3] - (double)p->xy[2 * i + 2] * p->xy[2 * i + 1];
    return fabs(a) / 2;
}

static int point_in_poly(const Poly *p, double x, double y) {
    int in = 0;
    for (int i = 0, j = p->n - 1; i < p->n; j = i++) {
        double xi = p->xy[2 * i], yi = p->xy[2 * i + 1], xj = p->xy[2 * j], yj = p->xy[2 * j + 1];
        if (((yi > y) != (yj > y)) && (x < (xj - xi) * (y - yi) / (yj - yi) + xi)) in = !in;
    }
    return in;
}

static int cmp_depth_desc(const void *a, const void *b) {
    const int *x = a, *y = b;
    return y[1] - x[1];
}

// ------------------------------------------------------------------ G-code
static void fmt_num(char *out, size_t n, double v) {
    char t[40];
    snprintf(t, sizeof t, "%.3f", v);
    char *e = t + strlen(t) - 1;
    while (e > t && *e == '0') *e-- = 0;
    if (*e == '.') *e = 0;
    if (!strcmp(t, "-0")) strcpy(t, "0");
    snprintf(out, n, "%s", t);
}

typedef struct { char *s; size_t n, cap; int failed; } Buf;
static void bput(Buf *b, const char *t) {
    if (b->failed) return;
    size_t l = strlen(t);
    if (b->n + l + 1 > b->cap) {
        size_t capacity = (b->cap + l + 1) * 2;
        char *next = realloc(b->s, capacity);
        if (!next) { b->failed = 1; return; }
        b->s = next;
        b->cap = capacity;
    }
    memcpy(b->s + b->n, t, l + 1);
    b->n += l;
}

char *gcode_build(const Paths *pl, const JobParams *jp, double *est, char *err, size_t errn) {
    if (!pl || pl->n == 0) { seterr(err, errn, "no hay dibujo"); return NULL; }
    if (jp->power_pct <= 0 || jp->power_pct > job_max_power(jp->mode)) { seterr(err, errn, "potencia fuera de rango (máx. %.0f %%)", job_max_power(jp->mode)); return NULL; }
    if (jp->speed_mms < job_min_speed(jp->mode) || jp->speed_mms > job_max_speed()) { seterr(err, errn, "velocidad fuera de rango (%.0f-%.0f mm/s)", job_min_speed(jp->mode), job_max_speed()); return NULL; }
    if (jp->passes < 1 || jp->passes > 10) { seterr(err, errn, "pasadas fuera de rango (1-10)"); return NULL; }
    double x0, y0, x1, y1;
    paths_bbox(pl, &x0, &y0, &x1, &y1);
    if (x0 < 0 || y0 < 0 || x1 > BED_W || y1 > BED_H) { seterr(err, errn, "el dibujo se sale de la mesa"); return NULL; }

    int cut = jp->mode == JOB_CUT;
    int S = (int)lround(jp->power_pct * 10), F = (int)lround(jp->speed_mms * 60);

    // orden: corte = de dentro hacia fuera (profundidad de anidamiento); luego vecino más cercano
    int n = pl->n;
    int (*ord)[2] = malloc((size_t)n * sizeof *ord);
    char *used = calloc((size_t)n, 1);
    if (!ord || !used) { free(ord); free(used); seterr(err, errn, "sin memoria"); return NULL; }
    for (int i = 0; i < n; i++) {
        int depth = 0;
        if (cut && pl->p[i].closed)
            for (int j = 0; j < n; j++)
                if (j != i && pl->p[j].closed && poly_area(&pl->p[j]) > poly_area(&pl->p[i]) &&
                    point_in_poly(&pl->p[j], pl->p[i].xy[0], pl->p[i].xy[1])) depth++;
        ord[i][0] = i; ord[i][1] = depth;
    }
    if (cut) qsort(ord, (size_t)n, sizeof *ord, cmp_depth_desc);

    Buf b = {0};
    char t[256], a1[40], a2[40];
    char bbox[96];
    snprintf(bbox, sizeof bbox, "[%.1f, %.1f, %.1f, %.1f]", x0, y0, x1, y1);
    snprintf(t, sizeof t, "# JS002 HEAD\nG0 X0 Y0 U0 F7200\n# WorkingInfo={\"head\":1}\n# WorkingInfo={\"proc_mode\":%s}\n", cut ? "[1]" : "[0]");
    bput(&b, t);
    snprintf(t, sizeof t, "# WorkingInfo={\"thickness\":%.1f}\n# WorkingInfo={\"process_bbox\":%s}\n", jp->thickness, bbox);
    bput(&b, t);
    snprintf(t, sizeof t, "# WorkingInfo={\"max_power\":%d}\n# WorkingInfo={\"min_speed\":%d}\n", (int)lround(jp->power_pct), (int)lround(jp->speed_mms));
    bput(&b, t);
    // cabecera de elemento (plantilla vectorHead de xTool Studio para plano, azul 10 W)
    snprintf(t, sizeof t, "# JS002 VECTOR HEAD\n# motion_start\nM1001 S1P0%s%d\nM1002 S0P%dA%d\nM32 X1000Y1000\n# blockConfig={\"powerFactor\": %g, \"isVector\": true}\n",
             cut ? "A" : "B", cut ? 150 : 1, cut ? 1 : 0, cut ? 1000 : 150, S / 1000.0);
    bput(&b, t);

    double len_on = 0, len_travel = 0, px = 0, py = 0;
    for (int pass = 0; pass < jp->passes; pass++) {
        memset(used, 0, (size_t)n);
        int cur_depth = n > 0 ? ord[0][1] : 0;
        (void)cur_depth;
        for (int done = 0; done < n; done++) {
            // candidato: dentro del mismo nivel de profundidad (en corte), el más cercano a la posición actual
            int level = -1;
            if (cut) { for (int k = 0; k < n; k++) if (!used[ord[k][0]]) { level = ord[k][1]; break; } }
            int best = -1, bestv = 0; double bd = 1e30;
            for (int k = 0; k < n; k++) {
                int i = ord[k][0];
                if (used[i] || (cut && ord[k][1] != level)) continue;
                const Poly *p = &pl->p[i];
                int cnt = p->closed ? p->n - 1 : p->n;   // en cerrados el último punto repite el primero
                if (cnt < 1) cnt = p->n;
                if (p->closed) {
                    for (int v = 0; v < cnt; v++) {
                        double d = hypot(p->xy[2 * v] - px, p->xy[2 * v + 1] - py);
                        if (d < bd) { bd = d; best = i; bestv = v; }
                    }
                } else {
                    double d0 = hypot(p->xy[0] - px, p->xy[1] - py), d1 = hypot(p->xy[2 * (p->n - 1)] - px, p->xy[2 * (p->n - 1) + 1] - py);
                    if (d0 < bd) { bd = d0; best = i; bestv = 0; }
                    if (d1 < bd) { bd = d1; best = i; bestv = -1; }
                }
            }
            if (best < 0) break;
            used[best] = 1;
            const Poly *p = &pl->p[best];
            int cnt = p->closed ? p->n - 1 : p->n;
            if (cnt < 1) cnt = p->n;
            // lista de puntos recorrida
            int total = p->closed ? cnt + 1 : p->n;
            int rev = (!p->closed && bestv == -1);
            for (int q = 0; q < total; q++) {
                int idx;
                if (p->closed) idx = (bestv + q) % cnt;
                else idx = rev ? p->n - 1 - q : q;
                double x = p->xy[2 * idx], y = p->xy[2 * idx + 1];
                fmt_num(a1, sizeof a1, x); fmt_num(a2, sizeof a2, y);
                if (q == 0) {
                    snprintf(t, sizeof t, "G0X%sY%s\n", a1, a2);
                    len_travel += hypot(x - px, y - py);
                } else if (q == 1) {
                    snprintf(t, sizeof t, "G1X%sY%sS%dF%d\n", a1, a2, S, F);
                    len_on += hypot(x - px, y - py);
                } else {
                    snprintf(t, sizeof t, "G1X%sY%s\n", a1, a2);
                    len_on += hypot(x - px, y - py);
                }
                bput(&b, t);
                px = x; py = y;
            }
        }
    }
    bput(&b, "# JS002 END\nG1 Z0 F1200 S0\nG1 X0 Y0 U0 F18000\n");
    free(ord);
    free(used);
    if (b.failed) { free(b.s); seterr(err, errn, "sin memoria"); return NULL; }
    if (est) *est = len_on / jp->speed_mms + len_travel / 150.0 + 6.0;
    return b.s;
}

// ------------------------------------------------------------------ verificador
int gcode_lint(const char *g, const double box[4], double max_s, double min_f, double max_f, char *err, size_t errn) {
    double px = 0, py = 0, s = 0, f = 0;
    int segs = 0, line = 0;
    int prev_travel = 1;
    const char *p = g;
    while (*p) {
        line++;
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char buf[512];
        if (len >= sizeof buf) { seterr(err, errn, "L%d: línea demasiado larga", line); return -1; }
        memcpy(buf, p, len); buf[len] = 0;
        p = e ? e + 1 : p + len;
        char *st = buf;
        while (*st == ' ' || *st == '\t' || *st == '\r') st++;
        if (!*st) continue;
        if (*st == '#') {
            if (strstr(st, "G0X") || strstr(st, "G1X") || strstr(st, "} G0") || strstr(st, "} G1")) { seterr(err, errn, "L%d: comando dentro de un comentario", line); return -1; }
            continue;
        }
        if (!strncmp(st, "M1001", 5) || !strncmp(st, "M1002", 5) || !strncmp(st, "M32", 3)) continue;
        int is0 = !strncmp(st, "G0", 2), is1 = !strncmp(st, "G1", 2);
        if (!is0 && !is1) { seterr(err, errn, "L%d: comando no permitido: %.40s", line, st); return -1; }
        double nx = px, ny = py;
        int has_s = 0, has_zu = 0;
        for (char *q = st + 2; *q; ) {
            if (*q >= 'A' && *q <= 'Z') {
                char c = *q++;
                char *endp;
                double v = strtod(q, &endp);
                if (endp == q) { seterr(err, errn, "L%d: número inválido", line); return -1; }
                q = endp;
                if (c == 'X') nx = v; else if (c == 'Y') ny = v; else if (c == 'S') { s = v; has_s = 1; }
                else if (c == 'F') f = v; else if (c == 'Z' || c == 'U') has_zu = 1;
            } else q++;
        }
        (void)has_s;
        if (nx < 0 || nx > BED_W || ny < 0 || ny > BED_H) { seterr(err, errn, "L%d: destino fuera de la máquina", line); return -1; }
        if (is1 && s > 0) {
            if (has_zu) { seterr(err, errn, "L%d: movimiento Z/U con láser encendido", line); return -1; }
            segs++;
            if (px < box[0] || px > box[2] || py < box[1] || py > box[3] || nx < box[0] || nx > box[2] || ny < box[1] || ny > box[3]) {
                seterr(err, errn, "L%d: láser encendido fuera de la zona permitida", line); return -1; }
            if (prev_travel && (px < box[0] || px > box[2] || py < box[1] || py > box[3])) { seterr(err, errn, "L%d: el corte empieza lejos del dibujo", line); return -1; }
            if (s > max_s) { seterr(err, errn, "L%d: potencia S%.0f supera el máximo %.0f", line, s, max_s); return -1; }
            if (f > max_f || f < min_f) { seterr(err, errn, "L%d: velocidad F%.0f fuera de %.0f-%.0f", line, f, min_f, max_f); return -1; }
            prev_travel = 0;
        } else prev_travel = 1;
        px = nx; py = ny;
    }
    if (s != 0) { seterr(err, errn, "el trabajo no termina con el láser apagado"); return -1; }
    if (segs == 0) { seterr(err, errn, "no hay ningún trazo con láser"); return -1; }
    return 0;
}

// ------------------------------------------------------------------ imágenes
void raster_free(Raster *r) { if (r) { free(r->m); r->m = NULL; r->w = r->h = 0; } }

static int raster_from_pixels(uint8_t *src, int w, int h, double width_mm, double pitch,
                              RasterMode mode, int thr, int invert, Raster *out, char *err, size_t errn) {
    memset(out, 0, sizeof *out);
    if (!src) { seterr(err, errn, "no se pudo leer la imagen"); return -1; }
    int tw = (int)lround(width_mm / pitch), th = (int)lround(width_mm / pitch * h / w);
    if (tw < 2 || th < 2 || tw > 6000 || th > 6000) { stbi_image_free(src); seterr(err, errn, "tamaño de imagen fuera de rango"); return -1; }
    float *g = malloc((size_t)tw * th * sizeof *g);
    if (!g) { stbi_image_free(src); seterr(err, errn, "sin memoria"); return -1; }
    // gris por promedio de caja (compuesto sobre blanco)
    for (int y = 0; y < th; y++)
        for (int x = 0; x < tw; x++) {
            double sx0 = (double)x * w / tw, sx1 = (double)(x + 1) * w / tw, sy0 = (double)y * h / th, sy1 = (double)(y + 1) * h / th;
            int ix0 = (int)sx0, ix1 = (int)ceil(sx1), iy0 = (int)sy0, iy1 = (int)ceil(sy1);
            if (ix1 <= ix0) ix1 = ix0 + 1;
            if (iy1 <= iy0) iy1 = iy0 + 1;
            if (ix1 > w) ix1 = w;
            if (iy1 > h) iy1 = h;
            double sum = 0; int cnt = 0;
            for (int yy = iy0; yy < iy1; yy++)
                for (int xx = ix0; xx < ix1; xx++) {
                    const uint8_t *p = src + ((size_t)yy * w + xx) * 4;
                    double a = p[3] / 255.0, lum = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
                    sum += lum * a + 255.0 * (1 - a);
                    cnt++;
                }
            g[(size_t)y * tw + x] = (float)(sum / (cnt ? cnt : 1));
        }
    stbi_image_free(src);
    uint8_t *m = calloc((size_t)tw * th, 1);
    if (!m) { free(g); seterr(err, errn, "sin memoria"); return -1; }
    if (mode == RASTER_DITHER) {
        for (int y = 0; y < th; y++)
            for (int x = 0; x < tw; x++) {
                float old = g[(size_t)y * tw + x], nw = old < 128 ? 0 : 255, e = old - nw;
                m[(size_t)y * tw + x] = (nw == 0) != (invert != 0);
                if (x + 1 < tw) g[(size_t)y * tw + x + 1] += e * 7 / 16;
                if (y + 1 < th) {
                    if (x > 0) g[(size_t)(y + 1) * tw + x - 1] += e * 3 / 16;
                    g[(size_t)(y + 1) * tw + x] += e * 5 / 16;
                    if (x + 1 < tw) g[(size_t)(y + 1) * tw + x + 1] += e * 1 / 16;
                }
            }
    } else {
        for (size_t i = 0; i < (size_t)tw * th; i++) m[i] = (g[i] < thr) != (invert != 0);
    }
    free(g);
    out->m = m; out->w = tw; out->h = th;
    return 0;
}

int raster_from_image(const char *file, double width_mm, double pitch, RasterMode mode,
                      int thr, int invert, Raster *out, char *err, size_t errn) {
    int w = 0, h = 0, ch;
    uint8_t *pixels = stbi_load(file, &w, &h, &ch, 4);
    return raster_from_pixels(pixels, w, h, width_mm, pitch, mode, thr, invert, out, err, errn);
}

uint8_t *job_image_rgba(const uint8_t *bytes, size_t size, int *width, int *height) {
    int w, h, ch;
    if (!bytes || !size || size > 16 * 1024 * 1024 ||
        !stbi_info_from_memory(bytes, (int)size, &w, &h, &ch) ||
        w <= 0 || h <= 0 || (size_t)w * h > 24000000) return NULL;
    return stbi_load_from_memory(bytes, (int)size, width, height, &ch, 4);
}

int raster_from_bytes(const uint8_t *bytes, size_t size, double width_mm, double pitch,
                      RasterMode mode, int thr, int invert, Raster *out, char *err, size_t errn) {
    int w = 0, h = 0;
    uint8_t *pixels = job_image_rgba(bytes, size, &w, &h);
    if (!pixels) {
        memset(out, 0, sizeof *out);
        seterr(err, errn, "imagen ilegible o de más de 24 megapíxeles");
        return -1;
    }
    return raster_from_pixels(pixels, w, h, width_mm, pitch, mode, thr, invert, out, err, errn);
}

static void f3(char *o, size_t n, double v) { snprintf(o, n, "%.3f", v); }

char *gcode_build_raster(const Raster *r, double x0, double y0, double pitch, const JobParams *jp, double *est, char *err, size_t errn) {
    if (!r || !r->m || r->w < 1 || r->h < 1) { seterr(err, errn, "no hay imagen"); return NULL; }
    if (jp->power_pct <= 0 || jp->power_pct > job_max_power(JOB_ENGRAVE)) { seterr(err, errn, "potencia fuera de rango (máx. %.0f %%)", job_max_power(JOB_ENGRAVE)); return NULL; }
    if (jp->speed_mms < job_min_speed(JOB_ENGRAVE) || jp->speed_mms > job_max_speed()) { seterr(err, errn, "velocidad fuera de rango"); return NULL; }
    double wmm = r->w * pitch, hmm = r->h * pitch;
    if (x0 < 0 || y0 < 0 || x0 + wmm > BED_W || y0 + hmm > BED_H) { seterr(err, errn, "la imagen se sale de la mesa"); return NULL; }
    int S = (int)lround(jp->power_pct * 10), F = (int)lround(jp->speed_mms * 60);
    Buf b = {0};
    char t[300], a[40], c2[40];
    snprintf(t, sizeof t, "# JS002 HEAD\nG0 X0 Y0 U0 F7200\n# WorkingInfo={\"head\":1}\n# WorkingInfo={\"proc_mode\":[3]}\n# WorkingInfo={\"thickness\":%.1f}\n", jp->thickness);
    bput(&b, t);
    snprintf(t, sizeof t, "# WorkingInfo={\"process_bbox\":[%.1f, %.1f, %.1f, %.1f]}\n# WorkingInfo={\"max_power\":%d}\n# WorkingInfo={\"min_speed\":%d}\n",
             x0, y0, x0 + wmm, y0 + hmm, (int)lround(jp->power_pct), (int)lround(jp->speed_mms));
    bput(&b, t);
    snprintf(t, sizeof t, "# JS002 BITMAP HEAD\n# motion_start\nM1001 S1P0B1\nM1002 S0P3A150\nM32 X2300Y2300\n# blockConfig={\"powerFactor\": %g, \"density\": \"%.2f\", \"power\": [0, 100], \"bitmapMode\": \"grayscale\"}\n\n\n",
             S / 1000.0, 1.0 / pitch);
    bput(&b, t);
    snprintf(t, sizeof t, "G1F%dS0\n", F);
    bput(&b, t);
    double curx = 0, cury = 0, sec = 0;
    int curS = 0, first = 1, dir = 0;
    for (int pass = 0; pass < jp->passes; pass++) {
        first = 1; dir = 0;
        for (int row = 0; row < r->h; row++) {
            const uint8_t *m = r->m + (size_t)row * r->w;
            int cmin = -1, cmax = -1;
            for (int c = 0; c < r->w; c++) if (m[c]) { if (cmin < 0) cmin = c; cmax = c; }
            if (cmin < 0) continue;                         // fila vacía: se salta
            double y = y0 + row * pitch, L = x0 + cmin * pitch, R = x0 + (cmax + 1) * pitch;
            double startx = dir == 0 ? L : R, endx = dir == 0 ? R : L;
            f3(a, sizeof a, startx); f3(c2, sizeof c2, y);
            if (first) { snprintf(t, sizeof t, "G0X%sY%s\n", a, c2); bput(&b, t); first = 0; sec += hypot(startx - curx, y - cury) / 150.0; curS = 0; }
            else {
                // salto vertical con láser apagado, y movimiento al extremo de arranque de la fila
                f3(c2, sizeof c2, y);
                if (curS != 0) { snprintf(t, sizeof t, "G1Y%sS0\n", c2); curS = 0; } else snprintf(t, sizeof t, "G1Y%s\n", c2);
                bput(&b, t);
                if (fabs(startx - curx) > 1e-6) { f3(a, sizeof a, startx); snprintf(t, sizeof t, "G1X%s\n", a); bput(&b, t); }
                sec += (fabs(y - cury) + fabs(startx - curx)) / 150.0;
            }
            // recorrido de la fila: tramos negros y huecos
            int c = dir == 0 ? cmin : cmax, step = dir == 0 ? 1 : -1, end = dir == 0 ? cmax : cmin;
            double x = startx;
            while (1) {
                int on = m[c];
                int c1 = c;
                while (c1 != end && m[c1 + step] == on) c1 += step;
                double nx = dir == 0 ? x0 + (c1 + 1) * pitch : x0 + c1 * pitch;
                f3(a, sizeof a, nx);
                if (on) { if (curS != S) { snprintf(t, sizeof t, "G1X%sS%d\n", a, S); curS = S; } else snprintf(t, sizeof t, "G1X%s\n", a); sec += fabs(nx - x) / jp->speed_mms + 0.002; }
                else { if (curS != 0) { snprintf(t, sizeof t, "G1X%sS0\n", a); curS = 0; } else snprintf(t, sizeof t, "G1X%s\n", a); sec += fabs(nx - x) / jp->speed_mms; }
                bput(&b, t);
                x = nx;
                if (c1 == end) break;
                c = c1 + step;
            }
            (void)endx;
            curx = x; cury = y; dir = !dir;
            sec += 0.03;   // aceleración/inversión por fila
        }
    }
    bput(&b, "# JS002 BITMAP TAIL\n# motion_end\n\n# JS002 END\nG1 Z0 F1200 S0\nG1 X0 Y0 U0 F18000\n");
    if (b.failed) { free(b.s); seterr(err, errn, "sin memoria"); return NULL; }
    if (est) *est = sec + 6.0;
    return b.s;
}
