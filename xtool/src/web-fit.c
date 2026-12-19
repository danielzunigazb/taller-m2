#include "web-fit.h"
#include "camera.h"
#include "job.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <turbojpeg.h>

enum { FIT_W = 864, FIT_H = 678, FIT_SCALE = 2 };   // la misma vista cenital que se muestra en la web (2 px/mm)

static int reject(char err[XT_ERRLEN], const char *text) {
    snprintf(err, XT_ERRLEN, "%s", text);
    return -1;
}

static uint8_t *find_surface(const uint8_t *photo, size_t photo_size, AlignMaterial *material, char err[XT_ERRLEN]) {
    uint8_t *pixels = NULL, *table = NULL;
    bool found = false;
    tjhandle decoder = tj3Init(TJINIT_DECOMPRESS);
    if (!decoder || tj3DecompressHeader(decoder, photo, photo_size)) {
        reject(err, "No pude leer la foto de la mesa.");
        goto done;
    }
    int width = tj3Get(decoder, TJPARAM_JPEGWIDTH), height = tj3Get(decoder, TJPARAM_JPEGHEIGHT);
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) {
        reject(err, "La foto de la mesa no es válida.");
        goto done;
    }
    pixels = malloc((size_t)width * height * 4);
    table = malloc((size_t)FIT_W * FIT_H * 4);
    if (!pixels || !table || tj3Decompress8(decoder, photo, photo_size, pixels, 0, TJPF_RGBA)) {
        reject(err, "No pude preparar la foto de la mesa.");
        goto done;
    }
    CamModel model;
    cam_default_model(&model);
    cam_rectify(&model, pixels, width, height, table, FIT_W, FIT_H, FIT_SCALE);
    // Comprueba el contraste de los cuatro lados en la misma vista que revisa el operador.
    found = align_find_piece(table, FIT_W, FIT_H, FIT_SCALE, NULL, material) == 0;
    if (!found) reject(err, "No distingo los bordes de la pieza. Toma otra foto con buena luz o marca las esquinas.");
done:
    if (decoder) tj3Destroy(decoder);
    free(pixels);
    if (!found) {
        free(table);
        return NULL;
    }
    return table;
}

int web_find_surface(const uint8_t *photo, size_t photo_size, AlignMaterial *material, char err[XT_ERRLEN]) {
    uint8_t *table = find_surface(photo, photo_size, material, err);
    if (!table) return -1;
    free(table);
    return 0;
}

int web_color_fit(const uint8_t *photo, size_t photo_size, const uint8_t *ref, size_t ref_size,
                  const uint8_t *image, size_t image_size, AlignFit *fit, bool *used_reference, char err[XT_ERRLEN]) {
    AlignMaterial material;
    uint8_t *table = find_surface(photo, photo_size, &material, err);
    if (!table) return -1;
    uint8_t *new_rgba = NULL, *ref_rgba = NULL;
    int rc = -1, iw = 0, ih = 0, rw = 0, rh = 0;
    new_rgba = job_image_rgba(image, image_size, &iw, &ih);
    if (!new_rgba) { rc = reject(err, "La imagen nueva no es un PNG/JPG legible."); goto done; }
    *used_reference = ref_size > 0;
    if (ref_size) {
        ref_rgba = job_image_rgba(ref, ref_size, &rw, &rh);
        if (!ref_rgba) { rc = reject(err, "La capa ya impresa no es un PNG/JPG legible."); goto done; }
        if (fabs((double)rw * ih - (double)iw * rh) > 0.02 * (double)rw * ih) {
            rc = reject(err, "La capa impresa y la capa nueva deben tener la misma proporción: se alinean como un mismo lienzo.");
            goto done;
        }
        rc = align_reference(table, FIT_W, FIT_H, FIT_SCALE, &material, ref_rgba, rw, rh, fit, err, XT_ERRLEN);
        if (rc == 0 && fit->confidence < 0.35) {
            // El registro no es fiable (referencia que no se parece a lo impreso, coincidencia diminuta...):
            // si el ajuste por rectángulo sale más claro, se prefiere y se explica.
            AlignFit alt;
            char ignored_err[XT_ERRLEN];
            if (align_rectangle(table, FIT_W, FIT_H, FIT_SCALE, &material, new_rgba, iw, ih, &alt, ignored_err, sizeof ignored_err) == 0 &&
                alt.confidence > fit->confidence) {
                *used_reference = false;
                *fit = alt;
                size_t n = strlen(fit->note);
                snprintf(fit->note + n, sizeof fit->note - n, " No pude registrar la capa de referencia con fiabilidad, así que uso este ajuste.");
            }
        }
    } else {
        rc = align_rectangle(table, FIT_W, FIT_H, FIT_SCALE, &material, new_rgba, iw, ih, fit, err, XT_ERRLEN);
    }
done:
    free(table); free(new_rgba); free(ref_rgba);
    return rc;
}
