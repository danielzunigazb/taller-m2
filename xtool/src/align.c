#define _GNU_SOURCE
#include "align.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG (M_PI / 180.0)

typedef struct { int w, h; float *v; } Map;
typedef struct { Map lv[16]; int n; } Pyramid;

static int fail(char *err, size_t errn, const char *text) {
    if (err && errn) snprintf(err, errn, "%s", text);
    return -1;
}

static double clampd(double x, double lo, double hi) { return x < lo ? lo : x > hi ? hi : x; }

static Map map_new(int w, int h) {
    Map m = {w, h, calloc((size_t)w * h, sizeof(float))};
    return m;
}
static void map_free(Map *m) { free(m->v); m->v = NULL; }

// Cuánta tinta hay, de 0 a 1, a partir de cuánto más oscuro que el fondo es el píxel.
static float ink_of(double deficit) { return (float)clampd((deficit - 12.0) / 80.0, 0, 1); }

// ---------------------------------------------------------------- mapas de tinta

// Foto de la mesa: el fondo de cada zona es el percentil 85 de cada canal en celdas de 48 px dentro del material.
// La tinta solo oscurece, así que el percentil alto sigue al papel aunque la tinta ocupe parte de la celda.
static int photo_ink(const uint8_t *px, int w, int h, double pxmm, const AlignMaterial *mat, Map *out) {
    enum { CELL = 48 };
    size_t n = (size_t)w * h;
    uint8_t *mask = calloc(n, 1);
    if (!mask) return -1;
    if (mat && mat->found) {
        double t = mat->angle * DEG, c = cos(t), s = sin(t), hw = mat->w / 2 - 2.5, hh = mat->h / 2 - 2.5;
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                double dx = (i + 0.5) / pxmm - mat->cx, dy = (j + 0.5) / pxmm - mat->cy;
                double u = dx * c + dy * s, v = -dx * s + dy * c;
                mask[(size_t)j * w + i] = fabs(u) <= hw && fabs(v) <= hh;
            }
    } else {
        for (size_t k = 0; k < n; ++k) mask[k] = (px[4 * k] + px[4 * k + 1] + px[4 * k + 2]) / 3 > 95;
    }
    int gw = (w + CELL - 1) / CELL, gh = (h + CELL - 1) / CELL;
    float *base = malloc((size_t)gw * gh * 3 * sizeof *base);
    uint8_t *valid = calloc((size_t)gw * gh, 1);
    if (!base || !valid) { free(mask); free(base); free(valid); return -1; }
    int any = 0;
    for (int cy = 0; cy < gh; ++cy)
        for (int cx = 0; cx < gw; ++cx) {
            int hist[3][256] = {{0}}, count = 0;
            for (int j = cy * CELL; j < (cy + 1) * CELL && j < h; ++j)
                for (int i = cx * CELL; i < (cx + 1) * CELL && i < w; ++i) {
                    size_t k = (size_t)j * w + i;
                    if (!mask[k]) continue;
                    for (int c = 0; c < 3; ++c) ++hist[c][px[4 * k + c]];
                    ++count;
                }
            if (count < CELL * CELL / 4) continue;
            for (int c = 0; c < 3; ++c) {
                int sum = 0, v = 0;
                while (v < 255 && sum + hist[c][v] < 0.85 * count) sum += hist[c][v++];
                base[((size_t)cy * gw + cx) * 3 + c] = (float)v;
            }
            valid[(size_t)cy * gw + cx] = 1;
            any = 1;
        }
    if (!any) { free(mask); free(base); free(valid); return -1; }
    // Una celda casi cubierta de tinta tendría como "fondo" la propia tinta y la ocultaría. Se descartan las
    // celdas mucho más oscuras que el papel típico (mediana de las celdas), que absorbe la variación de luz.
    float typical[3];
    for (int c = 0; c < 3; ++c) {
        int hist[256] = {0}, cells = 0;
        for (int k = 0; k < gw * gh; ++k) if (valid[k]) { ++hist[(int)base[(size_t)k * 3 + c]]; ++cells; }
        int sum = 0, v = 0;
        while (v < 255 && sum + hist[v] < 0.5 * cells) sum += hist[v++];
        typical[c] = (float)v;
    }
    int kept = 0;
    for (int k = 0; k < gw * gh; ++k) {
        if (!valid[k]) continue;
        for (int c = 0; c < 3; ++c) if (base[(size_t)k * 3 + c] < 0.7f * typical[c]) valid[k] = 0;
        kept += valid[k];
    }
    if (!kept) { free(mask); free(base); free(valid); return -1; }
    for (int cy = 0; cy < gh; ++cy)
        for (int cx = 0; cx < gw; ++cx) {
            if (valid[(size_t)cy * gw + cx]) continue;
            int best = -1;
            double bd = 1e30;
            for (int y = 0; y < gh; ++y)
                for (int x = 0; x < gw; ++x)
                    if (valid[(size_t)y * gw + x] && (double)(x - cx) * (x - cx) + (double)(y - cy) * (y - cy) < bd) {
                        bd = (double)(x - cx) * (x - cx) + (double)(y - cy) * (y - cy);
                        best = y * gw + x;
                    }
            memcpy(base + ((size_t)cy * gw + cx) * 3, base + (size_t)best * 3, 3 * sizeof *base);
        }
    *out = map_new(w, h);
    if (!out->v) { free(mask); free(base); free(valid); return -1; }
    for (int j = 0; j < h; ++j) {
        double fy = clampd((j + 0.5) / CELL - 0.5, 0, gh - 1);
        int y0 = (int)fy, y1 = y0 + 1 < gh ? y0 + 1 : y0;
        double ty = fy - y0;
        for (int i = 0; i < w; ++i) {
            size_t k = (size_t)j * w + i;
            if (!mask[k]) continue;
            double fx = clampd((i + 0.5) / CELL - 0.5, 0, gw - 1);
            int x0 = (int)fx, x1 = x0 + 1 < gw ? x0 + 1 : x0;
            double tx = fx - x0, sq = 0;
            for (int c = 0; c < 3; ++c) {
                double b = (base[((size_t)y0 * gw + x0) * 3 + c] * (1 - tx) + base[((size_t)y0 * gw + x1) * 3 + c] * tx) * (1 - ty) +
                           (base[((size_t)y1 * gw + x0) * 3 + c] * (1 - tx) + base[((size_t)y1 * gw + x1) * 3 + c] * tx) * ty;
                double d = b - px[4 * k + c];
                if (d > 0) sq += d * d;
            }
            out->v[k] = ink_of(sqrt(sq));
        }
    }
    free(mask); free(base); free(valid);
    return 0;
}

// Imagen a imprimir: se mezcla sobre blanco, igual que hace la impresión; la tinta es lo que se aparta del blanco.
static int image_ink(const uint8_t *px, int w, int h, Map *out) {
    *out = map_new(w, h);
    if (!out->v) return -1;
    for (size_t k = 0; k < (size_t)w * h; ++k) {
        double a = px[4 * k + 3] / 255.0, sq = 0;
        for (int c = 0; c < 3; ++c) {
            double d = 255.0 - (px[4 * k + c] * a + 255.0 * (1 - a));
            sq += d * d;
        }
        out->v[k] = ink_of(sqrt(sq));
    }
    return 0;
}

static int map_halve(const Map *src, Map *dst) {
    int w = src->w / 2, h = src->h / 2;
    *dst = map_new(w, h);
    if (!dst->v) return -1;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const float *p = src->v + (size_t)2 * j * src->w + 2 * i;
            dst->v[(size_t)j * w + i] = (p[0] + p[1] + p[src->w] + p[src->w + 1]) * 0.25f;
        }
    return 0;
}

// Reduce por un factor entero k promediando bloques.
static int map_down(const Map *src, int k, Map *dst) {
    if (k <= 1) {
        *dst = map_new(src->w, src->h);
        if (!dst->v) return -1;
        memcpy(dst->v, src->v, (size_t)src->w * src->h * sizeof(float));
        return 0;
    }
    int w = src->w / k, h = src->h / k;
    *dst = map_new(w, h);
    if (!dst->v) return -1;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            double sum = 0;
            for (int y = 0; y < k; ++y)
                for (int x = 0; x < k; ++x) sum += src->v[(size_t)(j * k + y) * src->w + i * k + x];
            dst->v[(size_t)j * w + i] = (float)(sum / (k * k));
        }
    return 0;
}

static int pyramid_build(Pyramid *p, Map base) {
    memset(p, 0, sizeof *p);
    p->lv[0] = base;
    p->n = 1;
    while (p->n < 16 && p->lv[p->n - 1].w >= 8 && p->lv[p->n - 1].h >= 8) {
        if (map_halve(&p->lv[p->n - 1], &p->lv[p->n])) return -1;
        ++p->n;
    }
    return 0;
}
static void pyramid_free(Pyramid *p) { for (int i = 0; i < p->n; ++i) map_free(&p->lv[i]); p->n = 0; }

static float texel(const Map *m, int x, int y) {
    return x < 0 || y < 0 || x >= m->w || y >= m->h ? 0.0f : m->v[(size_t)y * m->w + x];
}

// Muestreo bilinear; (x, y) en píxeles con el centro del primer texel en 0,5.
static double sample(const Map *m, double x, double y) {
    x -= 0.5; y -= 0.5;
    double fx = floor(x), fy = floor(y);
    int ix = (int)fx, iy = (int)fy;
    double tx = x - fx, ty = y - fy;
    return (texel(m, ix, iy) * (1 - tx) + texel(m, ix + 1, iy) * tx) * (1 - ty) +
           (texel(m, ix, iy + 1) * (1 - tx) + texel(m, ix + 1, iy + 1) * tx) * ty;
}

static double sample_level(const Pyramid *p, int level, double u, double v) {
    double f = 1.0 / (double)(1 << level);
    return sample(&p->lv[level], u * f, v * f);
}

// ---------------------------------------------------------------- FFT

typedef struct { int n; double *c, *s; int *rev; } Fft;

static int fft_init(Fft *f, int n) {
    f->n = n;
    f->c = malloc((size_t)n / 2 * sizeof(double));
    f->s = malloc((size_t)n / 2 * sizeof(double));
    f->rev = malloc((size_t)n * sizeof(int));
    if (!f->c || !f->s || !f->rev) return -1;
    for (int i = 0; i < n / 2; ++i) { f->c[i] = cos(2 * M_PI * i / n); f->s[i] = -sin(2 * M_PI * i / n); }
    int bits = 0;
    while ((1 << bits) < n) ++bits;
    for (int i = 0; i < n; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        f->rev[i] = r;
    }
    return 0;
}
static void fft_free(Fft *f) { free(f->c); free(f->s); free(f->rev); }

static void fft_row(const Fft *f, double *re, double *im, int inverse) {
    int n = f->n;
    for (int i = 0; i < n; ++i) {
        int j = f->rev[i];
        if (j > i) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        int half = len / 2, step = n / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < half; ++k) {
                double wr = f->c[k * step], wi = inverse ? -f->s[k * step] : f->s[k * step];
                double *a = re + i + k, *b = re + i + k + half, *ai = im + i + k, *bi = im + i + k + half;
                double xr = *b * wr - *bi * wi, xi = *b * wi + *bi * wr;
                *b = *a - xr; *bi = *ai - xi;
                *a += xr; *ai += xi;
            }
    }
    if (inverse) for (int i = 0; i < n; ++i) { re[i] /= n; im[i] /= n; }
}

static void transpose(double *a, int n) {
    for (int j = 0; j < n; ++j)
        for (int i = j + 1; i < n; ++i) { double t = a[(size_t)j * n + i]; a[(size_t)j * n + i] = a[(size_t)i * n + j]; a[(size_t)i * n + j] = t; }
}

static void fft2(const Fft *f, double *re, double *im, int inverse) {
    int n = f->n;
    for (int j = 0; j < n; ++j) fft_row(f, re + (size_t)j * n, im + (size_t)j * n, inverse);
    transpose(re, n); transpose(im, n);
    for (int j = 0; j < n; ++j) fft_row(f, re + (size_t)j * n, im + (size_t)j * n, inverse);
    transpose(re, n); transpose(im, n);
}

// ---------------------------------------------------------------- búsqueda gruesa (correlación por FFT)

typedef struct { double ncc, width, theta, cx, cy, score, cover; } Pose;   // score = ncc ponderada por la tinta de la foto que abarca

enum { COARSE_MAX = 400 };
#define COARSE_PXMM 0.5

typedef struct { int w, h; double *s1, *s2; } Integral;   // sumas de A y A^2, (w+1) x (h+1)

static int integral_build(const Map *a, Integral *g) {
    g->w = a->w; g->h = a->h;
    g->s1 = calloc((size_t)(a->w + 1) * (a->h + 1), sizeof(double));
    g->s2 = calloc((size_t)(a->w + 1) * (a->h + 1), sizeof(double));
    if (!g->s1 || !g->s2) return -1;
    for (int j = 0; j < a->h; ++j) {
        double r1 = 0, r2 = 0;
        for (int i = 0; i < a->w; ++i) {
            double v = a->v[(size_t)j * a->w + i];
            r1 += v; r2 += v * v;
            g->s1[(size_t)(j + 1) * (a->w + 1) + i + 1] = g->s1[(size_t)j * (a->w + 1) + i + 1] + r1;
            g->s2[(size_t)(j + 1) * (a->w + 1) + i + 1] = g->s2[(size_t)j * (a->w + 1) + i + 1] + r2;
        }
    }
    return 0;
}
static double box(const double *s, int w, int x, int y, int bw, int bh) {
    size_t st = (size_t)w + 1;
    return s[(size_t)(y + bh) * st + x + bw] - s[(size_t)y * st + x + bw] - s[(size_t)(y + bh) * st + x] + s[(size_t)y * st + x];
}

// Plantilla de la referencia a COARSE_PXMM con ancho `width` mm y giro `theta`. Devuelve su tamaño en píxeles.

// Peso por cobertura: fracción de la tinta de la foto que cae dentro del lienzo de la capa. Un trozo diminuto de la
// capa puede correlacionar muy bien, pero abarca poca tinta; la capa completa abarca casi toda.
static double cover_weight(double cover) { return clampd(cover / 0.75, 0, 1); }

static double cover_fine(const Map *fine, double cx, double cy, double width, double theta, int rw, int rh) {
    double inside = 0, total = 0, t = theta * DEG, c = cos(t), s = sin(t);
    double hw = width / 2, hh = width * rh / rw / 2;
    for (int j = 0; j < fine->h; ++j)
        for (int i = 0; i < fine->w; ++i) {
            double v = fine->v[(size_t)j * fine->w + i];
            if (v <= 0) continue;
            total += v;
            double dx = i + 0.5 - cx, dy = j + 0.5 - cy;
            if (fabs(dx * c + dy * s) <= hw && fabs(-dx * s + dy * c) <= hh) inside += v;
        }
    return total > 0 ? inside / total : 0;
}

static int make_template(const Pyramid *ref, int rw, int rh, double width, double theta, double pxmm,
                         float *out, int cap, int *tw, int *th) {
    double s = width / rw, t = theta * DEG, c = cos(t), sn = sin(t);
    double wm = width, hm = rh * s;
    double bw = fabs(wm * c) + fabs(hm * sn), bh = fabs(wm * sn) + fabs(hm * c);
    int w = (int)ceil(bw * pxmm), h = (int)ceil(bh * pxmm);
    if (w < 4 || h < 4 || w * h > cap) return -1;
    double footprint = 1.0 / (pxmm * s);
    int level = footprint > 1 ? (int)floor(log2(footprint)) : 0;
    if (level >= ref->n) level = ref->n - 1;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            double ox = (i + 0.5 - w / 2.0) / pxmm, oy = (j + 0.5 - h / 2.0) / pxmm;
            double qx = ox * c + oy * sn, qy = -ox * sn + oy * c;
            double u = qx / s + rw / 2.0, v = qy / s + rh / 2.0;
            out[(size_t)j * w + i] = u < 0 || v < 0 || u >= rw || v >= rh ? 0.0f : (float)sample_level(ref, level, u, v);
        }
    *tw = w; *th = h;
    return 0;
}

static int cmp_pose(const void *a, const void *b) {
    double x = ((const Pose *)a)->score, y = ((const Pose *)b)->score;
    return (x < y) - (x > y);
}

static bool distinct(const Pose *a, const Pose *b) {
    double scale = fmax(a->width, b->width);
    return hypot(a->cx - b->cx, a->cy - b->cy) > 0.25 * scale || fmax(a->width, b->width) / fmin(a->width, b->width) > 1.2;
}

static int coarse_search(const Map *photo_c, const Pyramid *ref, int rw, int rh, Pose *found, int max_found, int *count) {
    int N = 1;
    while (N < photo_c->w || N < photo_c->h) N <<= 1;
    Fft fft = {0};
    Integral g = {0};
    size_t NN = (size_t)N * N;
    double *ar = calloc(NN, sizeof(double)), *ai = calloc(NN, sizeof(double));
    double *br = calloc(NN, sizeof(double)), *bi = calloc(NN, sizeof(double));
    float *tpl = malloc((size_t)photo_c->w * photo_c->h * sizeof(float));
    Pose *all = malloc(COARSE_MAX * sizeof(Pose));
    int total = 0, rc = -1;
    if (!ar || !ai || !br || !bi || !tpl || !all || fft_init(&fft, N) || integral_build(photo_c, &g)) goto done;
    for (int j = 0; j < photo_c->h; ++j)
        for (int i = 0; i < photo_c->w; ++i) ar[(size_t)j * N + i] = photo_c->v[(size_t)j * photo_c->w + i];
    fft2(&fft, ar, ai, 0);
    for (double width = 15; width <= 430 && total < COARSE_MAX; width *= 1.1) {
        for (double theta = -20; theta <= 20.01 && total < COARSE_MAX; theta += 5) {
            int tw, th;
            if (make_template(ref, rw, rh, width, theta, COARSE_PXMM, tpl, photo_c->w * photo_c->h, &tw, &th)) continue;
            if (tw > photo_c->w || th > photo_c->h) continue;
            double mean = 0, energy = 0;
            size_t cells = (size_t)tw * th;
            for (size_t k = 0; k < cells; ++k) mean += tpl[k];
            mean /= (double)cells;
            memset(br, 0, NN * sizeof(double));
            memset(bi, 0, NN * sizeof(double));
            for (int j = 0; j < th; ++j)
                for (int i = 0; i < tw; ++i) {
                    double v = tpl[(size_t)j * tw + i] - mean;
                    br[(size_t)j * N + i] = v;
                    energy += v * v;
                }
            if (energy < 1e-6) continue;
            fft2(&fft, br, bi, 0);
            for (size_t k = 0; k < NN; ++k) {   // A * conj(B)
                double r = ar[k] * br[k] + ai[k] * bi[k], i = ai[k] * br[k] - ar[k] * bi[k];
                br[k] = r; bi[k] = i;
            }
            fft2(&fft, br, bi, 1);
            Pose best = {.ncc = -2};
            for (int y = 0; y + th <= photo_c->h; ++y)
                for (int x = 0; x + tw <= photo_c->w; ++x) {
                    double s1 = box(g.s1, g.w, x, y, tw, th), s2 = box(g.s2, g.w, x, y, tw, th);
                    double var = s2 - s1 * s1 / (double)cells + 1e-3 * (double)cells;
                    double ncc = br[(size_t)y * N + x] / sqrt(energy * var);
                    if (ncc > best.ncc) best = (Pose){ncc, width, theta, (x + tw / 2.0) / COARSE_PXMM, (y + th / 2.0) / COARSE_PXMM, 0, 0};
                }
            if (best.ncc > -2) {
                int bx = (int)floor(best.cx * COARSE_PXMM - tw / 2.0 + 0.5), by = (int)floor(best.cy * COARSE_PXMM - th / 2.0 + 0.5);
                double all_ink = box(g.s1, g.w, 0, 0, photo_c->w, photo_c->h);
                double cover = all_ink > 0 ? box(g.s1, g.w, bx, by, tw, th) / all_ink : 0;
                best.cover = cover;
                best.score = best.ncc * cover_weight(cover);
                all[total++] = best;
            }
        }
    }
    qsort(all, (size_t)total, sizeof(Pose), cmp_pose);
    int n = 0;
    for (int i = 0; i < total && n < max_found; ++i) {
        bool fresh = true;
        for (int j = 0; j < n; ++j) if (!distinct(&all[i], &found[j])) fresh = false;
        if (fresh) found[n++] = all[i];
    }
    *count = n;
    rc = 0;
done:
    free(ar); free(ai); free(br); free(bi); free(tpl); free(all);
    fft_free(&fft);
    free(g.s1); free(g.s2);
    return rc;
}

// ---------------------------------------------------------------- refinamiento directo

typedef struct {
    int rw, rh, count;
    float *u, *v, *val;
} Samples;

static void samples_free(Samples *s) { free(s->u); free(s->v); free(s->val); }

static int samples_build(Samples *s, const Pyramid *ref, int rw, int rh, double mm_per_px) {
    int stride = (int)fmax(1, floor(0.7 / mm_per_px + 0.5));
    while (((rw + stride - 1) / stride) * ((rh + stride - 1) / stride) > 40000) ++stride;
    int level = 0;
    while ((2 << level) <= stride && level + 1 < ref->n) ++level;
    int cols = (rw + stride - 1) / stride, rows = (rh + stride - 1) / stride;
    s->rw = rw; s->rh = rh; s->count = cols * rows;
    s->u = malloc((size_t)s->count * sizeof(float));
    s->v = malloc((size_t)s->count * sizeof(float));
    s->val = malloc((size_t)s->count * sizeof(float));
    if (!s->u || !s->v || !s->val) return -1;
    int k = 0;
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < cols; ++i, ++k) {
            double u = fmin(rw - 0.5, i * stride + stride / 2.0), v = fmin(rh - 0.5, j * stride + stride / 2.0);
            s->u[k] = (float)u; s->v[k] = (float)v;
            s->val[k] = (float)sample_level(ref, level, u, v);
        }
    return 0;
}

static double evaluate(const Samples *s, const Map *photo, double pxmm, const Pose *p) {
    double scale = p->width / s->rw, t = p->theta * DEG, c = cos(t), sn = sin(t);
    double sr = 0, si = 0, srr = 0, sii = 0, sri = 0;
    int outside = 0;
    for (int k = 0; k < s->count; ++k) {
        double qx = (s->u[k] - s->rw / 2.0) * scale, qy = (s->v[k] - s->rh / 2.0) * scale;
        double x = (p->cx + qx * c - qy * sn) * pxmm, y = (p->cy + qx * sn + qy * c) * pxmm;
        if (x < 1 || y < 1 || x >= photo->w - 1 || y >= photo->h - 1) { ++outside; continue; }
        double r = s->val[k], i = sample(photo, x, y);
        sr += r; si += i; srr += r * r; sii += i * i; sri += r * i;
    }
    int n = s->count - outside;
    if (n < 50 || outside > 0.08 * s->count) return -1;
    double cov = sri - sr * si / n, vr = srr - sr * sr / n, vi = sii - si * si / n;
    if (vr < 1e-9) return -1;
    return cov / sqrt(vr * (vi + 1e-3 * n));
}

static Pose refine(const Samples *s, const Map *photo, double pxmm, Pose p) {
    double step[4] = {4.0, 4.0, 0.06, 2.0};
    const double floorstep[4] = {0.15, 0.15, 0.002, 0.08};
    p.ncc = evaluate(s, photo, pxmm, &p);
    for (int guard = 0; guard < 600; ++guard) {
        bool improved = false;
        for (int d = 0; d < 4; ++d)
            for (int sign = -1; sign <= 1; sign += 2) {
                Pose q = p;
                if (d == 0) q.cx += sign * step[0];
                else if (d == 1) q.cy += sign * step[1];
                else if (d == 2) q.width *= exp(sign * step[2]);
                else q.theta += sign * step[3];
                q.ncc = evaluate(s, photo, pxmm, &q);
                if (q.ncc > p.ncc + 1e-6) { p = q; improved = true; }
            }
        if (improved) continue;
        bool done = true;
        for (int d = 0; d < 4; ++d) {
            step[d] *= 0.5;
            if (step[d] > floorstep[d]) done = false;
        }
        if (done) break;
    }
    return p;
}

int align_reference(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *material,
                    const uint8_t *ref, int rw, int rh, AlignFit *out, char *err, size_t errn) {
    memset(out, 0, sizeof *out);
    if (pw < 64 || ph < 64 || rw < 8 || rh < 8) return fail(err, errn, "La foto o la capa son demasiado pequeñas.");
    if (!material || !material->found) return fail(err, errn, "No distingo la pieza sobre la mesa. Toma otra foto con la pieza a la vista.");
    Map pink = {0}, ink = {0}, fine = {0}, coarse = {0};
    Pyramid pyr = {0};
    Samples samples = {0};
    Pose found[8];
    int count = 0, rc = -1;
    if (photo_ink(photo, pw, ph, pxmm, material, &pink)) {
        rc = fail(err, errn, "No distingo la pieza en la foto. Toma otra foto con la pieza a la vista.");
        goto done;
    }
    if (image_ink(ref, rw, rh, &ink)) goto done;
    double ref_mass = 0;
    for (size_t k = 0; k < (size_t)rw * rh; ++k) ref_mass += ink.v[k];
    if (ref_mass < 20) { rc = fail(err, errn, "La capa de referencia no tiene tinta visible."); goto done; }
    double ref_mean = ref_mass / ((double)rw * rh);
    Map owned = ink;   // la pirámide es dueña del mapa desde aquí
    memset(&ink, 0, sizeof ink);
    if (pyramid_build(&pyr, owned)) goto done;
    if (map_down(&pink, (int)floor(pxmm / COARSE_PXMM + 0.5), &coarse) || map_down(&pink, (int)floor(pxmm + 0.5), &fine)) goto done;
    // El material ocupa casi siempre una parte pequeña de la mesa: se busca solo ahí (la FFT es mucho más pequeña).
    double ox = 0, oy = 0;
    if (material && material->found) {
        double t = material->angle * DEG;
        double hw = (fabs(material->w * cos(t)) + fabs(material->h * sin(t))) / 2 + 12;
        double hh = (fabs(material->w * sin(t)) + fabs(material->h * cos(t))) / 2 + 12;
        int x0 = (int)fmax(0, floor((material->cx - hw) * COARSE_PXMM)), y0 = (int)fmax(0, floor((material->cy - hh) * COARSE_PXMM));
        int x1 = (int)fmin(coarse.w, ceil((material->cx + hw) * COARSE_PXMM)), y1 = (int)fmin(coarse.h, ceil((material->cy + hh) * COARSE_PXMM));
        if (x1 - x0 >= 16 && y1 - y0 >= 16) {
            Map cut = map_new(x1 - x0, y1 - y0);
            if (!cut.v) goto done;
            for (int j = y0; j < y1; ++j) memcpy(cut.v + (size_t)(j - y0) * cut.w, coarse.v + (size_t)j * coarse.w + x0, (size_t)cut.w * sizeof(float));
            map_free(&coarse);
            coarse = cut;
            ox = x0 / COARSE_PXMM; oy = y0 / COARSE_PXMM;
        }
    }
    if (coarse_search(&coarse, &pyr, rw, rh, found, 8, &count) || count == 0) {
        rc = fail(err, errn, "No pude buscar la capa en la foto.");
        goto done;
    }
    for (int i = 0; i < count; ++i) { found[i].cx += ox; found[i].cy += oy; }
    Pose best = {.ncc = -2, .score = -2}, second = {.ncc = -2, .score = -2};
    for (int i = 0; i < count; ++i) {
        if (samples_build(&samples, &pyr, rw, rh, found[i].width / rw)) goto done;
        Pose p = refine(&samples, &fine, 1.0, found[i]);
        samples_free(&samples);
        memset(&samples, 0, sizeof samples);
        p.cover = cover_fine(&fine, p.cx, p.cy, p.width, p.theta, rw, rh);
        p.score = p.ncc * cover_weight(p.cover);
        if (p.score > best.score) { second = best; best = p; }
        else if (p.score > second.score && distinct(&p, &best)) second = p;
    }
    if (best.ncc < 0.15) {
        rc = fail(err, errn, "No encuentro la capa impresa en la foto. Comprueba que es la misma imagen y que se ve bien.");
        goto done;
    }
    out->cx = best.cx; out->cy = best.cy; out->width = best.width; out->angle = best.theta;
    out->ncc = best.ncc;
    double conf = clampd((best.ncc - 0.2) / 0.5, 0, 1);
    bool ambiguous = second.score > best.score - 0.05 && distinct(&best, &second);
    if (ambiguous) conf *= 0.6;
    double coverage = best.cover;
    const char *warning = "";
    if (ref_mean > 0.6) {   // casi todo es tinta: no es un archivo digital sobre fondo claro, sino una foto o un fondo oscuro
        conf = fmin(conf, 0.3);
        warning = " La referencia casi no tiene fondo claro: usa el archivo digital de la capa, no una foto.";
    } else if (best.width < 20) {
        conf = fmin(conf, 0.3);
        warning = " La coincidencia es muy pequeña (menos de 20 mm): puede ser casual.";
    } else if (coverage < 0.4) {
        conf *= 0.7;
        warning = " Hay mucha tinta en la foto fuera de esta capa; si debería ocuparla toda, revísalo.";
    }
    out->confidence = conf;
    snprintf(out->note, sizeof out->note, "Capa encontrada con correlación %.2f%s.%s", best.ncc,
             ambiguous ? "; hay otra posición casi igual de buena, revísala" : "", warning);
    rc = 0;
done:
    map_free(&pink); map_free(&ink); map_free(&fine); map_free(&coarse);
    pyramid_free(&pyr);
    samples_free(&samples);
    return rc;
}

// ---------------------------------------------------------------- modo rectángulo

typedef struct { double cx, cy, w, h, angle; } Rect;   // w a lo largo de `angle`

static int cmp_point(const void *a, const void *b) {
    const double *p = a, *q = b;
    return p[0] < q[0] ? -1 : p[0] > q[0] ? 1 : (p[1] > q[1]) - (p[1] < q[1]);
}
static double cross(const double *o, const double *a, const double *b) {
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

// Rectángulo de menor área que contiene los puntos (envolvente convexa + calibres rotatorios).
static int min_rect(double *pts, size_t n, Rect *out) {
    if (n < 3) return -1;
    qsort(pts, n, 2 * sizeof(double), cmp_point);
    double *hull = malloc(2 * n * 2 * sizeof(double));
    if (!hull) return -1;
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) {
        while (k >= 2 && cross(hull + 2 * (k - 2), hull + 2 * (k - 1), pts + 2 * i) <= 0) --k;
        memcpy(hull + 2 * k++, pts + 2 * i, 2 * sizeof(double));
    }
    for (size_t i = n - 1, lower = k + 1; i > 0; --i) {
        while (k >= lower && cross(hull + 2 * (k - 2), hull + 2 * (k - 1), pts + 2 * (i - 1)) <= 0) --k;
        memcpy(hull + 2 * k++, pts + 2 * (i - 1), 2 * sizeof(double));
    }
    --k;
    if (k < 3) { free(hull); return -1; }
    double best_area = 1e300;
    for (size_t e = 0; e < k; ++e) {
        double dx = hull[2 * ((e + 1) % k)] - hull[2 * e], dy = hull[2 * ((e + 1) % k) + 1] - hull[2 * e + 1];
        double len = hypot(dx, dy);
        if (len < 1e-9) continue;
        double c = dx / len, s = dy / len, x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
        for (size_t i = 0; i < k; ++i) {
            double u = hull[2 * i] * c + hull[2 * i + 1] * s, v = -hull[2 * i] * s + hull[2 * i + 1] * c;
            x0 = fmin(x0, u); x1 = fmax(x1, u); y0 = fmin(y0, v); y1 = fmax(y1, v);
        }
        double area = (x1 - x0) * (y1 - y0);
        if (area < best_area) {
            best_area = area;
            double mu = (x0 + x1) / 2, mv = (y0 + y1) / 2;
            *out = (Rect){mu * c - mv * s, mu * s + mv * c, x1 - x0, y1 - y0, atan2(dy, dx) / DEG};
        }
    }
    free(hull);
    return best_area < 1e299 ? 0 : -1;
}

static double wrap180(double a) {
    a = fmod(a, 180.0);
    if (a > 90) a -= 180;
    if (a <= -90) a += 180;
    return a;
}

// Puntos de tinta de un mapa (x, y en mm), repartidos a saltos regulares para no pasar de `cap` puntos.
static size_t ink_points(const Map *m, double threshold, double mm, double *out, size_t cap) {
    size_t total = 0;
    for (size_t k = 0; k < (size_t)m->w * m->h; ++k) total += m->v[k] > threshold;
    int stride = (int)ceil(sqrt((double)total / (double)cap));
    if (stride < 1) stride = 1;
    size_t n = 0;
    for (int j = 0; j < m->h; j += stride)
        for (int i = 0; i < m->w && n < cap; i += stride)
            if (m->v[(size_t)j * m->w + i] > threshold) { out[2 * n] = (i + 0.5) * mm; out[2 * n + 1] = (j + 0.5) * mm; ++n; }
    return n;
}

// Mantiene solo los grupos de tinta con masa apreciable (separados más de ~6 mm cuentan como grupos distintos).
static int significant_ink(const Map *m, double threshold, uint8_t *keep) {
    int w = m->w, h = m->h;
    size_t n = (size_t)w * h;
    uint8_t *on = malloc(n), *near = calloc(n, 1);
    int *label = calloc(n, sizeof(int)), *stack = malloc(n * sizeof(int));
    if (!on || !near || !label || !stack) { free(on); free(near); free(label); free(stack); return -1; }
    for (size_t k = 0; k < n; ++k) on[k] = m->v[k] > threshold;
    const int R = 3;
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            if (!on[(size_t)j * w + i]) continue;
            for (int y = j - R; y <= j + R; ++y)
                for (int x = i - R; x <= i + R; ++x)
                    if (x >= 0 && y >= 0 && x < w && y < h) near[(size_t)y * w + x] = 1;
        }
    int labels = 0;
    double *mass = calloc((size_t)n / 4 + 2, sizeof(double));
    if (!mass) { free(on); free(near); free(label); free(stack); return -1; }
    for (size_t s0 = 0; s0 < n; ++s0) {
        if (!near[s0] || label[s0]) continue;
        ++labels;
        if ((size_t)labels >= n / 4 + 1) break;
        size_t sp = 0;
        stack[sp++] = (int)s0; label[s0] = labels;
        while (sp) {
            int p = stack[--sp], x = p % w, y = p / w;
            if (on[p]) mass[labels] += 1;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t q = (size_t)ny * w + nx;
                    if (near[q] && !label[q]) { label[q] = labels; stack[sp++] = (int)q; }
                }
        }
    }
    double top = 0;
    for (int l = 1; l <= labels; ++l) top = fmax(top, mass[l]);
    for (size_t k = 0; k < n; ++k)
        keep[k] = on[k] && label[k] && mass[label[k]] >= fmax(20.0, 0.08 * top);
    free(on); free(near); free(label); free(stack); free(mass);
    return top >= 20 ? 0 : 1;
}

// ---------------------------------------------------------------- detección de la pieza

// Contraste de un rectángulo con lo que lo rodea: en cada lado, mediana de (dentro - fuera) / dentro a 3 mm del
// borde; vale el peor de los cuatro lados. Una hoja tiene borde nítido y constante; una mancha de luz, no.
static double box_contrast(const Map *lum, const AlignMaterial *r) {
    double t = r->angle * DEG, c = cos(t), s = sin(t), worst = 1e9;
    for (int side = 0; side < 4; ++side) {
        double ax = side < 2 ? c : -s, ay = side < 2 ? s : c;    // normal del lado
        double bx = -ay, by = ax;                                  // a lo largo del lado
        double half_n = (side < 2 ? r->w : r->h) / 2, half_t = (side < 2 ? r->h : r->w) / 2;
        double sign = (side & 1) ? -1 : 1, ratios[256];
        int n = 0;
        for (double off = -0.8 * half_t; off <= 0.8 * half_t && n < 256; off += 3.0) {
            double ex = r->cx + sign * ax * half_n + bx * off, ey = r->cy + sign * ay * half_n + by * off;
            double in = sample(lum, ex - sign * ax * 3.0, ey - sign * ay * 3.0);
            double out = sample(lum, ex + sign * ax * 3.0, ey + sign * ay * 3.0);
            ratios[n++] = (in - out) / (in + 8.0);
        }
        if (n < 4) return -1;
        for (int i = 1; i < n; ++i) { double v = ratios[i]; int j = i - 1; while (j >= 0 && ratios[j] > v) { ratios[j + 1] = ratios[j]; --j; } ratios[j + 1] = v; }
        worst = fmin(worst, ratios[n / 2]);
    }
    return worst;
}

int align_find_piece(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *hint, AlignMaterial *out) {
    memset(out, 0, sizeof *out);
    int k = (int)floor(pxmm + 0.5);
    int w = pw / k, h = ph / k;
    Map lum = map_new(w, h);
    uint8_t *on = malloc((size_t)w * h), *seen = malloc((size_t)w * h);
    int *stack = malloc((size_t)w * h * sizeof(int));
    double *pts = malloc(2 * 40000 * sizeof(double));
    if (!lum.v || !on || !seen || !stack || !pts) { map_free(&lum); free(on); free(seen); free(stack); free(pts); return -1; }
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            double sum = 0;
            for (int y = 0; y < k; ++y)
                for (int x = 0; x < k; ++x) {
                    const uint8_t *p = photo + ((size_t)(j * k + y) * pw + i * k + x) * 4;
                    sum += (p[0] + p[1] + p[2]) / 3.0;
                }
            lum.v[(size_t)j * w + i] = (float)(sum / (k * k));
        }
    // Los mapas están a 1 píxel por mm cuando pxmm = 2: se trabaja en píxeles de este mapa y se convierte al final.
    double mm = (double)k / pxmm, best_score = 0;
    if (hint && hint->found) {
        AlignMaterial scaled = {true, hint->cx / mm, hint->cy / mm, hint->w / mm, hint->h / mm, hint->angle};
        double contrast = box_contrast(&lum, &scaled);
        if (contrast > 0.25) { best_score = contrast * 0.9; *out = *hint; }
    }
    for (int T = 235; T >= 60; T -= 10) {
        for (size_t q = 0; q < (size_t)w * h; ++q) on[q] = lum.v[q] > T;
        memset(seen, 0, (size_t)w * h);
        for (size_t s0 = 0; s0 < (size_t)w * h; ++s0) {
            if (!on[s0] || seen[s0]) continue;
            size_t sp = 0, count = 0, np = 0;
            bool border = false;
            stack[sp++] = (int)s0; seen[s0] = 1;
            while (sp) {
                int p = stack[--sp], x = p % w, y = p / w;
                ++count;
                if (x == 0 || y == 0 || x == w - 1 || y == h - 1) border = true;
                if (np < 40000 && x % 2 == 0 && y % 2 == 0) { pts[2 * np] = x + 0.5; pts[2 * np + 1] = y + 0.5; ++np; }
                static const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (int n = 0; n < 4; ++n) {
                    int nx = x + d[n][0], ny = y + d[n][1];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t qn = (size_t)ny * w + nx;
                    if (on[qn] && !seen[qn]) { seen[qn] = 1; stack[sp++] = (int)qn; }
                }
            }
            double area_mm = (double)count * mm * mm;
            if (border || area_mm < 1500 || np < 10) continue;
            Rect r;
            if (min_rect(pts, np, &r)) continue;
            double rect_mm = r.w * r.h * mm * mm;
            if (r.w * mm < 30 || r.h * mm < 30 || r.w * mm > 420 || r.h * mm > 330 || rect_mm <= 0) continue;
            double fill = (double)count / (r.w * r.h);
            if (fill < 0.6 || fill > 1.05) continue;
            AlignMaterial cand = {true, r.cx, r.cy, r.w, r.h, r.angle};
            double contrast = box_contrast(&lum, &cand);
            if (contrast <= 0.25) continue;
            double score = contrast * sqrt(fill);
            if (score > best_score) {
                best_score = score;
                *out = (AlignMaterial){true, r.cx * mm, r.cy * mm, r.w * mm, r.h * mm, r.angle};
            }
        }
    }
    map_free(&lum); free(on); free(seen); free(stack); free(pts);
    return out->found ? 0 : -1;
}

int align_rectangle(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *material,
                    const uint8_t *image, int iw, int ih, AlignFit *out, char *err, size_t errn) {
    memset(out, 0, sizeof *out);
    if (!material || !material->found) return fail(err, errn, "No distingo la pieza sobre la mesa. Toma otra foto con la pieza a la vista.");
    Map pink = {0}, fine = {0}, iink = {0};
    double *points = NULL;
    uint8_t *keep = NULL;
    int rc = -1;
    if (photo_ink(photo, pw, ph, pxmm, material, &pink)) {
        rc = fail(err, errn, "No distingo la pieza en la foto. Toma otra foto con la pieza a la vista.");
        goto done;
    }
    if (map_down(&pink, (int)floor(pxmm + 0.5), &fine) || image_ink(image, iw, ih, &iink)) goto done;
    keep = calloc((size_t)fine.w * fine.h, 1);
    points = malloc(2 * 30000 * sizeof(double));
    if (!keep || !points) goto done;
    int found = significant_ink(&fine, 0.25, keep);
    if (found) { rc = fail(err, errn, "No veo tinta ya impresa en la foto. Toma la foto con la capa impresa a la vista."); goto done; }
    for (size_t k = 0; k < (size_t)fine.w * fine.h; ++k) if (!keep[k]) fine.v[k] = 0;   // solo los grupos significativos
    size_t n = ink_points(&fine, 0.25, 1.0, points, 30000);
    Rect printed;
    if (min_rect(points, n, &printed) || printed.w < 3 || printed.h < 3) {
        rc = fail(err, errn, "La tinta impresa es demasiado pequeña para ajustar la imagen.");
        goto done;
    }
    n = ink_points(&iink, 0.15, 1.0, points, 30000);
    Rect content;
    if (min_rect(points, n, &content) || content.w < 2 || content.h < 2) {
        rc = fail(err, errn, "La imagen nueva no tiene contenido que ajustar.");
        goto done;
    }
    // Se alinean los ejes del contenido con los de lo impreso; hay dos emparejamientos según se cruce o no el ancho.
    double phi0 = wrap180(printed.angle - content.angle), phi1 = wrap180(printed.angle + 90 - content.angle);
    double err0 = fabs(log((content.w / content.h) / (printed.w / printed.h)));
    double err1 = fabs(log((content.w / content.h) / (printed.h / printed.w)));
    bool crossed = err1 + 0.05 < err0 || (fabs(err1 - err0) <= 0.05 && fabs(phi1) < fabs(phi0));
    double phi = crossed ? phi1 : phi0, shape = crossed ? err1 : err0;
    double scale = fmin(printed.w / (crossed ? content.h : content.w), printed.h / (crossed ? content.w : content.h));
    double t = phi * DEG, c = cos(t), s = sin(t);
    double dx = (content.cx - iw / 2.0) * scale, dy = (content.cy - ih / 2.0) * scale;
    out->cx = printed.cx - (dx * c - dy * s);
    out->cy = printed.cy - (dx * s + dy * c);
    out->width = iw * scale;
    out->angle = phi;
    out->ncc = 0;
    out->confidence = clampd(0.6 - shape, 0.1, 0.6);   // un rectángulo nunca da registro fino entre capas
    snprintf(out->note, sizeof out->note,
             "Ajustado al rectángulo de la tinta impresa (%.0f × %.0f mm, giro %.1f°)%s. Es un ajuste aproximado: revísalo sobre la foto.",
             printed.w, printed.h, printed.angle,
             shape > 0.2 ? "; las proporciones de la imagen no coinciden con las de lo impreso" : "");
    rc = 0;
done:
    map_free(&pink); map_free(&fine); map_free(&iink);
    free(points); free(keep);
    return rc;
}
