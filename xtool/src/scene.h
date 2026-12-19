// Huella de la mesa: detecta que el material se movió entre preparar un trabajo y grabarlo.
#ifndef XTOOL_SCENE_H
#define XTOOL_SCENE_H

#include "xtool.h"
#include <stdint.h>

#define SCENE_W 80
#define SCENE_H 60

typedef struct { uint8_t g[SCENE_W * SCENE_H]; } Scene;

// Decodifica un JPEG a una miniatura en grises de 80x60. 0 ok.
int scene_from_jpeg(const uint8_t *jpg, size_t n, Scene *out);
// Enciende la luz de la cámara lejana, la captura y restaura la luz. 0 ok.
int scene_capture(xt *x, Scene *out, char *err);
// Igual pero devuelve el JPEG completo (liberar con free).
int scene_capture_jpeg(xt *x, uint8_t **jpg, size_t *n, char *err);
// Captura de una cámara sin modificar la iluminación.
int scene_camera_jpeg(xt *x, const char *camera, uint8_t **jpg, size_t *n, char *err);
// Fracción de celdas que cambiaron (0..1), tras normalizar el brillo global.
double scene_diff(const Scene *a, const Scene *b);
// Por encima de este valor se considera que el material se movió.
#define SCENE_MOVED_THRESHOLD 0.04

int scene_save(const Scene *s, const char *key);   // guarda en ~/.cache/xtool-studio/scene-<key>.bin
int scene_load(Scene *s, const char *key);

#endif
