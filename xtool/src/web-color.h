#ifndef XTOOL_WEB_COLOR_H
#define XTOOL_WEB_COLOR_H

#include "xtool.h"

typedef struct {
    uint8_t *png;
    size_t size;
    int pixels_w, pixels_h;
    double x, y, w, h;
} WebColorPlan;

typedef struct {
    char head_serial[64], cartridge_serial[64];
    double x_offset, y_offset, levels[4];
} WebColorHead;

// `width`: ancho de la imagen sin girar (mm); `angle`: giro en grados, positivo en sentido horario visto desde arriba.
// La colocación devuelta (x, y, w, h) es la del lienzo ya girado.
int web_color_preview(const uint8_t *bytes, size_t size, double cx, double cy, double width, double angle,
                      WebColorPlan *plan, char err[XT_ERRLEN]);
int web_color_readiness(xt *device, const WebColorPlan *plan, WebColorHead *head, char err[XT_ERRLEN]);
cJSON *web_color_manifest(const WebColorPlan *plan, const WebColorHead *head);

#endif
