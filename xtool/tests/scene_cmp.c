// scene_cmp a.jpg b.jpg -> fracción de celdas cambiadas
#include "../src/scene.h"
#include <stdio.h>
#include <stdlib.h>
static uint8_t *rd(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) return NULL; fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); uint8_t *b = malloc(*n); if (fread(b, 1, *n, f) != *n) { free(b); b = NULL; } fclose(f); return b; }
int main(int c, char **v) {
    if (c < 3) return 2;
    size_t na, nb; uint8_t *a = rd(v[1], &na), *b = rd(v[2], &nb);
    Scene sa, sb;
    if (!a || !b || scene_from_jpeg(a, na, &sa) || scene_from_jpeg(b, nb, &sb)) { fprintf(stderr, "no se pudo leer\n"); return 1; }
    double d = scene_diff(&sa, &sb);
    printf("%.4f  %s\n", d, d > SCENE_MOVED_THRESHOLD ? "MOVIDO/CAMBIADO" : "igual");
    return 0;
}
