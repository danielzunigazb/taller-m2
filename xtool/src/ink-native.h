#ifndef XTOOL_INK_NATIVE_H
#define XTOOL_INK_NATIVE_H

// Generador nativo (sin Wine) del paquete de impresión de tinta del M2 (cabezal HANYIN).
// La separación de color y el tramado son propios; todo lo que consume el firmware (mapa de boquillas, action,
// blank, config, info) sigue el formato validado contra paquetes reales.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { INK_ERRLEN = 256 };

typedef struct {
    const uint8_t *rgb;          // w*h*3, RGB sobre fondo blanco
    int w, h;                    // píxeles a 1200 dpi
    double start_x, start_y, z;  // posición de arranque (mm) que va en describe.json
    double speed;                // mm/s
    bool pre_inkjet;
    double density;              // cobertura máxima de puntos por canal (0..1), típico 0.5
    uint32_t mask;               // palabra de máscara del trabajo
    const char *sdk_b64;         // clave del cabezal (/v1/project/inkjet/params)
} InkNativeJob;

// Bloque `info` (172 caracteres base64 + NUL) para la clave del cabezal y la palabra de máscara. 0 si va bien.
int ink_native_info(const char *sdk_b64, uint32_t mask, char out[260], char err[INK_ERRLEN]);

// Construye el zip completo del paquete (describe.json, ink_print/{C,K,M,Y}_Dst.bin, action, config).
// `tick` (opcional) se llama de vez en cuando; si devuelve distinto de 0 se aborta y el valor se pasa en *aborted.
int ink_native_build_zip(const InkNativeJob *job, int (*tick)(void *), void *context, int *aborted,
                         uint8_t **zip, size_t *zip_size, char err[INK_ERRLEN]);

// Atajos para pruebas: action y blank a partir de la unión de canales (num_lines filas de lb bytes).
// Devuelven cadenas malloc (action sin el CRLF final).
char *ink_native_action(const uint8_t *uni, size_t lb, size_t num_lines);
char *ink_native_blank(const uint8_t *uni, size_t lb, size_t total);

// Decodifica un PNG (componiendo el alfa sobre blanco) y lo remuestrea a w*h. Devuelve RGB malloc o NULL.
uint8_t *ink_native_png_to_rgb(const uint8_t *png, size_t size, int w, int h, char err[INK_ERRLEN]);

#endif
