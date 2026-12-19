// ink_circle antes.jpg despues.jpg [cx_esp cy_esp]: mide el círculo de calibración impreso (centro y radio, mm de la mesa).
// Rectifica ambas fotos (misma luz), resta, y ajusta un círculo (Kåsa, con rechazo de atípicos).
#include "../src/camera.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <turbojpeg.h>

#define K 2.5
static uint8_t *load_rect(const char *path, int *ow, int *oh) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); size_t n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *jpg = malloc(n); if (fread(jpg, 1, n, f) != n) { fclose(f); free(jpg); return NULL; } fclose(f);
    tjhandle tj = tj3Init(TJINIT_DECOMPRESS); tj3DecompressHeader(tj, jpg, n);
    int W = tj3Get(tj, TJPARAM_JPEGWIDTH), H = tj3Get(tj, TJPARAM_JPEGHEIGHT);
    uint8_t *rgba = malloc((size_t)W * H * 4); tj3Decompress8(tj, jpg, n, rgba, W * 4, TJPF_RGBA); tj3Destroy(tj); free(jpg);
    CamModel m; cam_default_model(&m);
    *ow = (int)(432 * K); *oh = (int)(339 * K);
    uint8_t *out = malloc((size_t)*ow * *oh * 4);
    cam_rectify(&m, rgba, W, H, out, *ow, *oh, K);
    free(rgba);
    float *g = malloc((size_t)*ow * *oh * sizeof *g);
    for (int i = 0; i < *ow * *oh; i++) g[i] = 0.299f * out[4 * i] + 0.587f * out[4 * i + 1] + 0.114f * out[4 * i + 2];
    free(out);
    // desenfoque de caja 3x3 (dos pasadas) para quitar ruido
    float *t = malloc((size_t)*ow * *oh * sizeof *t);
    for (int p = 0; p < 2; p++) {
        for (int y = 0; y < *oh; y++) for (int x = 0; x < *ow; x++) {
            float s = 0; int c = 0;
            for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) { int xx = x + dx, yy = y + dy; if (xx < 0 || yy < 0 || xx >= *ow || yy >= *oh) continue; s += g[(size_t)yy * *ow + xx]; c++; }
            t[(size_t)y * *ow + x] = s / c;
        }
        memcpy(g, t, (size_t)*ow * *oh * sizeof *g);
    }
    free(t);
    return (uint8_t *)g;
}
static float median_region(const float *g, int w, int x0, int y0, int x1, int y1) {
    int n = (x1 - x0) * (y1 - y0); float *v = malloc(n * sizeof *v); int k = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) v[k++] = g[(size_t)y * w + x];
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n && j < i + 1; j++) {}
    // selección rápida simple: ordenar por histograma de 256 niveles
    int h[256] = {0}; for (int i = 0; i < n; i++) { int b = (int)v[i]; if (b < 0) b = 0; if (b > 255) b = 255; h[b]++; }
    int acc = 0, b = 0; for (; b < 256; b++) { acc += h[b]; if (acc >= n / 2) break; }
    free(v); return (float)b;
}
static int cmpf(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static void fit(const double *X, const double *Y, int n, double *cx, double *cy, double *R) {
    // Kåsa: resuelve [2x 2y 1] c = x²+y² por mínimos cuadrados (3x3, ecuaciones normales)
    double A[3][4] = {{0}};
    for (int i = 0; i < n; i++) {
        double r[3] = {2 * X[i], 2 * Y[i], 1}, b = X[i] * X[i] + Y[i] * Y[i];
        for (int a = 0; a < 3; a++) { for (int c = 0; c < 3; c++) A[a][c] += r[a] * r[c]; A[a][3] += r[a] * b; }
    }
    for (int i = 0; i < 3; i++) {
        int p = i; for (int j = i + 1; j < 3; j++) if (fabs(A[j][i]) > fabs(A[p][i])) p = j;
        for (int c = 0; c < 4; c++) { double t = A[i][c]; A[i][c] = A[p][c]; A[p][c] = t; }
        for (int j = i + 1; j < 3; j++) { double f = A[j][i] / A[i][i]; for (int c = i; c < 4; c++) A[j][c] -= f * A[i][c]; }
    }
    double s[3];
    for (int i = 2; i >= 0; i--) { s[i] = A[i][3]; for (int c = i + 1; c < 3; c++) s[i] -= A[i][c] * s[c]; s[i] /= A[i][i]; }
    *cx = s[0]; *cy = s[1]; *R = sqrt(s[2] + s[0] * s[0] + s[1] * s[1]);
}
int main(int c, char **v) {
    if (c < 3) return 2;
    double ex = c > 3 ? atof(v[3]) : 212.5, ey = c > 4 ? atof(v[4]) : 142.5;
    int w, h, w2, h2;
    float *a = (float *)load_rect(v[1], &w, &h), *b = (float *)load_rect(v[2], &w2, &h2);
    if (!a || !b) { fprintf(stderr, "no se pudo leer las fotos\n"); return 1; }
    // igualar brillo: escala por el cociente de medianas en una zona central
    float ma = median_region(a, w, 300, 200, 800, 600), mb = median_region(b, w, 300, 200, 800, 600);
    float f = mb > 1 ? ma / mb : 1;
    int x0 = (int)((ex - 45) * K), x1 = (int)((ex + 45) * K), y0 = (int)((ey - 40) * K), y1 = (int)((ey + 40) * K);
    int n = (x1 - x0) * (y1 - y0); float *d = malloc(n * sizeof *d), *srt = malloc(n * sizeof *srt);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) d[(y - y0) * (x1 - x0) + (x - x0)] = a[(size_t)y * w + x] - b[(size_t)y * w + x] * f;
    memcpy(srt, d, n * sizeof *d); qsort(srt, n, sizeof *srt, cmpf);
    float th = srt[(int)(n * 0.97)];
    double *X = malloc(n * sizeof *X), *Y = malloc(n * sizeof *Y); int m = 0;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (d[(y - y0) * (x1 - x0) + (x - x0)] > th) { X[m] = x / K; Y[m] = y / K; m++; }
    double cx, cy, R; fit(X, Y, m, &cx, &cy, &R);
    for (int it = 0; it < 8; it++) {
        double *res = malloc(m * sizeof *res); float *rs = malloc(m * sizeof *rs);
        for (int i = 0; i < m; i++) { res[i] = fabs(hypot(X[i] - cx, Y[i] - cy) - R); rs[i] = (float)res[i]; }
        qsort(rs, m, sizeof *rs, cmpf); double lim = rs[(int)(m * 0.65)] + 0.4; int k = 0;
        for (int i = 0; i < m; i++) if (res[i] < lim) { X[k] = X[i]; Y[k] = Y[i]; k++; }
        m = k; free(res); free(rs); fit(X, Y, m, &cx, &cy, &R);
    }
    double sr = 0; for (int i = 0; i < m; i++) sr += fabs(hypot(X[i] - cx, Y[i] - cy) - R);
    printf("círculo: centro (%.2f, %.2f) mm, radio %.2f mm, puntos %d, residuo medio %.2f mm\n", cx, cy, R, m, sr / m);
    printf("esperado (%.2f, %.2f): desviación dx=%+.2f dy=%+.2f mm\n", ex, ey, cx - ex, cy - ey);
    return 0;
}
