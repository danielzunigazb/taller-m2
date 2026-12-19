// Alineación de una imagen nueva con lo ya impreso en la pieza, sobre la foto cenital rectificada de la mesa.
// Todos los ángulos son en grados y positivos en sentido horario visto desde arriba (eje Y hacia abajo).
#ifndef XTOOL_ALIGN_H
#define XTOOL_ALIGN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {     // material de la foto, como Material de camera.h (caja completa, mm)
    bool found;
    double cx, cy, w, h, angle;
} AlignMaterial;

typedef struct {
    double cx, cy;   // centro de la imagen sobre la mesa (mm)
    double width;    // ancho de la imagen completa antes de girar (mm)
    double angle;    // giro aplicado a la imagen
    double ncc;      // correlación con lo impreso (0..1); 0 en el ajuste por rectángulo
    double confidence;   // 0..1: por debajo de ~0,35 hay que revisarlo a ojo
    char note[320];
} AlignFit;

// Busca la pieza clara sobre la mesa en la vista cenital: entre las regiones claras rectangulares (y la caja `hint`
// que haya dado otra detección) elige la de borde más nítido y constante en los cuatro lados, lo que distingue una hoja
// de las manchas de luz. 0 si la encuentra.
int align_find_piece(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *hint, AlignMaterial *out);

// Modo referencia: `ref` es la capa ya impresa (mismo marco que la capa nueva). Busca dónde está sobre la mesa
// (posición, escala y giro) y devuelve la colocación del marco completo. 0 ok.
int align_reference(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *material,
                    const uint8_t *ref, int rw, int rh, AlignFit *out, char *err, size_t errn);

// Modo rectángulo: sin archivo de la capa impresa. Mide el rectángulo de la tinta ya impresa y ajusta el
// contenido de `image` a él. 0 ok.
int align_rectangle(const uint8_t *photo, int pw, int ph, double pxmm, const AlignMaterial *material,
                    const uint8_t *image, int iw, int ih, AlignFit *out, char *err, size_t errn);

#endif
