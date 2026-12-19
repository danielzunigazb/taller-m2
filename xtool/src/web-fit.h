#ifndef XTOOL_WEB_FIT_H
#define XTOOL_WEB_FIT_H

#include "align.h"
#include "xtool.h"

// Alinea la imagen a imprimir con lo que ya hay impreso en la pieza, a partir de la foto original de la cámara
// superior (JPEG). Con `ref` (la capa ya impresa, mismo lienzo que `image`) usa el registro preciso; sin ella,
// ajusta al rectángulo de la tinta. `used_reference` dice cuál se aplicó. 0 ok.
int web_color_fit(const uint8_t *photo, size_t photo_size, const uint8_t *ref, size_t ref_size,
                  const uint8_t *image, size_t image_size, AlignFit *fit, bool *used_reference, char err[XT_ERRLEN]);

#endif
