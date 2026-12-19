// Cámara "far" del M2: corrección de lente, conversión píxel->mm de la mesa y detección del material.
#ifndef XTOOL_CAMERA_H
#define XTOOL_CAMERA_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    // intrínsecos que entrega la máquina (modelo racional de OpenCV)
    double fx, fy, cx, cy, k1, k2, k3, k4, k5, k6, p1, p2;
    // ajuste a la mesa: centro y escala (unidades normalizadas por mm) medidos con un trazo de posición conocida
    double u0, v0, scale;
    int image_w, image_h;
} CamModel;

typedef struct {
    int found;
    double cx, cy, w, h, angle;    // material completo: centro (mm), tamaño (mm), giro (grados)
    double rx, ry, rw, rh;         // rectángulo limpio inscrito (centro, tamaño) con el mismo giro
    double area_pct;               // porcentaje de la zona de búsqueda que ocupa
} Material;

// Modelo por defecto: los intrínsecos y el ajuste medidos en la M2 de este equipo (ver oracle/camcal.py).
void cam_default_model(CamModel *m);
// Lee {"cx":..,"cy":..,...} (el JSON de /v1/platform/camera/calibration/params, campo "value"). 0 ok.
int cam_load_intrinsics(CamModel *m, const char *json);

void cam_px_to_mm(const CamModel *m, double u, double v, double *x, double *y);
void cam_mm_to_px(const CamModel *m, double x, double y, double *u, double *v);

// Detecta el material claro sobre la rejilla oscura. margin = margen del rectángulo limpio (mm). 0 ok.
int cam_detect_material(const CamModel *m, const uint8_t *jpg, size_t n, double margin, Material *out, char *err, size_t errn);

// Vista cenital de la mesa: remuestrea la foto (RGBA, w x h) a una imagen ow x oh que cubre 432 x 339 mm (pxmm píxeles por mm).
void cam_rectify(const CamModel *m, const uint8_t *rgba, int w, int h, uint8_t *out, int ow, int oh, double pxmm);

#endif
