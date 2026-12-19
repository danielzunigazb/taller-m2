// Trabajos vectoriales para la xTool M2: carga de SVG, colocación en la mesa, generación de G-code
// (mismo dialecto que genera xTool Studio) y verificador de seguridad. Todo en milímetros.
#ifndef JOB_H
#define JOB_H

#include <stddef.h>
#include <stdint.h>

#define BED_W 432.0   // área de trabajo del M2 (mm)
#define BED_H 339.0

typedef struct {
    float *xy;     // pares x,y
    int n;         // puntos
    int closed;
} Poly;

typedef struct {
    Poly *p;
    int n;
} Paths;

typedef enum { JOB_MARK = 0, JOB_ENGRAVE = 1, JOB_CUT = 2 } JobMode;

typedef struct {
    JobMode mode;
    double power_pct;    // 0..100
    double speed_mms;    // mm/s
    int passes;          // >= 1
    double thickness;    // mm de material
} JobParams;

// Límites de seguridad por modo (los aplica job_lint y la interfaz).
double job_max_power(JobMode m);
double job_min_speed(JobMode m);
double job_max_speed(void);

int  svg_load(const char *file, Paths *out, char *err, size_t errn);   // normaliza a mm, esquina sup-izq en (0,0)
// Buffer modificable y terminado en NUL.
int  svg_load_text(char *text, Paths *out, char *err, size_t errn);
void paths_free(Paths *p);
void paths_bbox(const Paths *p, double *x0, double *y0, double *x1, double *y1);
// Copia `src` escalada a ancho w (mm, alto proporcional), rotada rot grados y con el centro en (cx,cy).
int  paths_place(const Paths *src, Paths *dst, double cx, double cy, double w, double rot_deg);

// Devuelve G-code en memoria (liberar con free). est_seconds opcional.
char *gcode_build(const Paths *placed, const JobParams *jp, double *est_seconds, char *err, size_t errn);

// Verificador de seguridad. 0 = OK. Rellena `err` con el primer problema.
int gcode_lint(const char *gcode, const double box[4], double max_s, double min_f, double max_f, char *err, size_t errn);

// ---- imágenes (bitmap): rejilla de 1 bit, 1 = quemar. Esquina superior izquierda en (x0,y0), `pitch` mm por píxel ----
typedef struct { uint8_t *m; int w, h; } Raster;
typedef enum { RASTER_THRESHOLD = 0, RASTER_DITHER = 1 } RasterMode;
void raster_free(Raster *r);
// Carga PNG/JPG, lo escala a ancho width_mm (alto proporcional) y lo convierte a 1 bit. thr 0..255 (umbral), invert=1 quema lo claro.
int raster_from_image(const char *file, double width_mm, double pitch, RasterMode mode, int thr, int invert, Raster *out, char *err, size_t errn);
int raster_from_bytes(const uint8_t *bytes, size_t size, double width_mm, double pitch,
                      RasterMode mode, int thr, int invert, Raster *out, char *err, size_t errn);
// PNG/JPEG acotado; devuelve RGBA de ocho bits por canal (liberar con free).
uint8_t *job_image_rgba(const uint8_t *bytes, size_t size, int *w, int *h);
char *gcode_build_raster(const Raster *r, double x0, double y0, double pitch, const JobParams *jp, double *est_seconds, char *err, size_t errn);

#endif
