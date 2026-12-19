#include "web-color.h"
#include "job.h"

#include <math.h>
#include <png.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { COLOR_DPI = 1200, COLOR_SPEED = 150 };

static int reject(char err[XT_ERRLEN], const char *reason) {
    snprintf(err, XT_ERRLEN, "%s", reason);
    return -1;
}

// Gira la imagen sobre un lienzo transparente que la contiene entera. Positivo = sentido horario visto desde arriba.
static uint8_t *rotate_rgba(const uint8_t *src, int w, int h, double degrees, int *out_w, int *out_h) {
    double t = degrees * 3.14159265358979323846 / 180, c = cos(t), s = sin(t);
    int nw = (int)ceil(fabs(w * c) + fabs(h * s)), nh = (int)ceil(fabs(w * s) + fabs(h * c));
    if (nw < 1 || nh < 1 || (size_t)nw * nh > 24u * 1000 * 1000) return NULL;
    uint8_t *dst = calloc((size_t)nw * nh, 4);
    if (!dst) return NULL;
    for (int j = 0; j < nh; ++j)
        for (int i = 0; i < nw; ++i) {
            double ox = i + 0.5 - nw / 2.0, oy = j + 0.5 - nh / 2.0;
            double u = ox * c + oy * s + w / 2.0 - 0.5, v = -ox * s + oy * c + h / 2.0 - 0.5;
            int x0 = (int)floor(u), y0 = (int)floor(v);
            double fx = u - x0, fy = v - y0, sum[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                int x = x0 + (k & 1), y = y0 + (k >> 1);
                if (x < 0 || y < 0 || x >= w || y >= h) continue;
                double weight = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
                const uint8_t *p = src + ((size_t)y * w + x) * 4;
                double alpha = p[3] / 255.0;
                for (int ch = 0; ch < 3; ++ch) sum[ch] += weight * p[ch] * alpha;
                sum[3] += weight * alpha;
            }
            uint8_t *o = dst + ((size_t)j * nw + i) * 4;
            if (sum[3] > 1e-6)
                for (int ch = 0; ch < 3; ++ch) o[ch] = (uint8_t)fmin(255, sum[ch] / sum[3] + 0.5);
            o[3] = (uint8_t)fmin(255, sum[3] * 255 + 0.5);
        }
    *out_w = nw;
    *out_h = nh;
    return dst;
}

int web_color_preview(const uint8_t *bytes, size_t size, double cx, double cy, double width, double angle,
                      WebColorPlan *plan, char err[XT_ERRLEN]) {
    *plan = (WebColorPlan){0};
    if (!isfinite(cx) || !isfinite(cy) || !isfinite(width) || width < 1 || width > 406)
        return reject(err, "Revisa el centro y usa un ancho de 1 a 406 mm.");
    if (!isfinite(angle) || fabs(angle) > 180) return reject(err, "El giro debe estar entre -180° y 180°.");
    int w, h;
    uint8_t *pixels = job_image_rgba(bytes, size, &w, &h);
    if (!pixels) return reject(err, "El archivo no es un PNG/JPG legible o supera 24 megapíxeles.");
    double per_pixel = width / w;   // mm por píxel de la imagen original: el ancho indicado es el de la imagen sin girar
    if (fabs(angle) > 1e-6) {
        int rw, rh;
        uint8_t *rotated = rotate_rgba(pixels, w, h, angle, &rw, &rh);
        free(pixels);
        if (!rotated) return reject(err, "No pude girar la imagen.");
        pixels = rotated;
        w = rw;
        h = rh;
    }
    double plan_w = w * per_pixel, height = h * per_pixel, x = cx - plan_w / 2, y = cy - height / 2;
    if (height > 308 || x < 0 || y < 0 || x + plan_w > BED_W || y + height > BED_H) {
        free(pixels);
        return reject(err, "La imagen supera el área de color. Ajusta el tamaño, el giro o el centro.");
    }
    // Igual que en el flujo de color validado: RGB8 sobre blanco, conservando el RGB de los píxeles opacos.
    bool ink = false;
    for (size_t i = 0; i < (size_t)w * h; ++i) {
        unsigned alpha = pixels[4 * i + 3];
        for (size_t channel = 0; channel < 3; ++channel) {
            unsigned source = pixels[4 * i + channel];
            uint8_t blended = (uint8_t)((source * alpha + 255 * (255 - alpha) + 127) / 255);
            pixels[3 * i + channel] = blended;
            if (blended < 255) ink = true;
        }
    }
    if (!ink) {
        free(pixels);
        return reject(err, "La imagen queda blanca al quitar la transparencia. No contiene color para imprimir.");
    }
    png_image image = {.version = PNG_IMAGE_VERSION, .width = (png_uint_32)w, .height = (png_uint_32)h,
                       .format = PNG_FORMAT_RGB};
    png_alloc_size_t encoded_size = 0;
    bool ok = png_image_write_to_memory(&image, NULL, &encoded_size, 0, pixels, 0, NULL) != 0;
    uint8_t *encoded = ok ? malloc(encoded_size) : NULL;
    ok = encoded && png_image_write_to_memory(&image, encoded, &encoded_size, 0, pixels, 0, NULL);
    png_image_free(&image);
    free(pixels);
    if (!ok) {
        free(encoded);
        return reject(err, "No pude generar el PNG RGB de 8 bits.");
    }
    *plan = (WebColorPlan){.png = encoded, .size = encoded_size, .pixels_w = w, .pixels_h = h,
                          .x = x, .y = y, .w = plan_w, .h = height};
    return 0;
}

static cJSON *read_data(xt *device, const char *path, char err[XT_ERRLEN]) {
    cJSON *response = NULL, *object = NULL;
    if (!xt_request(device, "GET", path, NULL, NULL, 3500, &response, err))
        object = cJSON_DetachItemFromObjectCaseSensitive(response, "data");
    cJSON_Delete(response);
    return object;
}

static bool copy_string(const cJSON *object, const char *name, char *out, size_t size) {
    const char *value = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, name));
    if (!value || !*value || strlen(value) >= size) return false;
    snprintf(out, size, "%s", value);
    return true;
}

int web_color_readiness(xt *device, const WebColorPlan *plan, WebColorHead *head, char err[XT_ERRLEN]) {
    *head = (WebColorHead){0};
    cJSON *info = read_data(device, "/v1/project/laser-head/info", err);
    const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "type"));
    const char *make = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(info, "manufacture"));
    bool module = type && !strcmp(type, "PRINT") && make && !strcmp(make, "HANYIN") &&
        copy_string(info, "sn", head->head_serial, sizeof head->head_serial);
    cJSON_Delete(info);
    if (!module) return reject(err, "No se detectó el módulo de color HANYIN. El cabezal láser no puede imprimir.");

    cJSON *present = read_data(device, "/v1/project/inkjet/ink-status", err);
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(present, "status");
    bool installed = cJSON_IsTrue(status), confirmed = cJSON_IsBool(status);
    cJSON_Delete(present);
    if (!installed) return reject(err, confirmed ? "Coloca el cartucho de tinta." : "No pude comprobar si el cartucho está instalado.");
    cJSON *cap = read_data(device, "/v1/project/inkjet/cap-status", err);
    status = cJSON_GetObjectItemCaseSensitive(cap, "status");
    bool removed = cJSON_IsTrue(status);
    confirmed = cJSON_IsBool(status);
    cJSON_Delete(cap);
    if (!removed) return reject(err, confirmed ? "Retira la tapa del cartucho." : "No pude comprobar la tapa del cartucho.");

    static const char *const channels[] = {"C", "M", "Y", "K"};
    cJSON *volumes = read_data(device, "/v1/project/inkjet/ink-volume", err);
    for (size_t i = 0; i < sizeof channels / sizeof channels[0]; ++i) {
        const cJSON *level = cJSON_GetObjectItemCaseSensitive(volumes, channels[i]);
        if (!cJSON_IsNumber(level) || !isfinite(level->valuedouble) ||
            level->valuedouble < 0 || level->valuedouble > 100) {
            cJSON_Delete(volumes);
            return reject(err, "No pude confirmar los cuatro niveles de tinta.");
        }
        head->levels[i] = level->valuedouble;
    }
    cJSON_Delete(volumes);
    for (size_t i = 0; i < sizeof channels / sizeof channels[0]; ++i)
        if (head->levels[i] < 3) return reject(err, "Algún canal de tinta está por debajo del 3 %.");

    cJSON *inkjet = read_data(device, "/v1/project/inkjet/info", err);
    bool calibrated = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(inkjet, "Calibrated")) &&
        copy_string(inkjet, "TonerSN", head->cartridge_serial, sizeof head->cartridge_serial);
    cJSON_Delete(inkjet);
    cJSON *cal = NULL;
    if (!calibrated || xt_calib_read(device, head->head_serial, &cal, err)) {
        cJSON_Delete(cal);
        return reject(err, "No pude confirmar la calibración del módulo de color y su cartucho.");
    }
    const cJSON *ox = cJSON_GetObjectItemCaseSensitive(cal, "touch_offset_x");
    const cJSON *oy = cJSON_GetObjectItemCaseSensitive(cal, "touch_offset_y");
    bool offsets = cJSON_IsNumber(ox) && cJSON_IsNumber(oy) &&
        isfinite(ox->valuedouble) && isfinite(oy->valuedouble) &&
        fabs(ox->valuedouble) <= 10 && fabs(oy->valuedouble) <= 10;
    if (offsets) {
        head->x_offset = 18.4 + ox->valuedouble;
        head->y_offset = 8.8 + oy->valuedouble;
    }
    cJSON_Delete(cal);
    if (!offsets) return reject(err, "Falta el desplazamiento calibrado del módulo de color.");
    double motor_x = plan->x - head->x_offset, motor_y = plan->y - head->y_offset;
    if (motor_x < 0 || motor_y < 0 || motor_x + plan->w > 406 || motor_y + plan->h > 308)
        return reject(err, "El diseño queda fuera del recorrido del módulo de color con su calibración actual.");
    return 0;
}

cJSON *web_color_manifest(const WebColorPlan *p, const WebColorHead *h) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;
    cJSON_AddStringToObject(root, "tipo", "borrador-color-m2");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "imagen", "color-m2.png");
    cJSON_AddStringToObject(root, "formato", "RGB8");
    cJSON_AddStringToObject(root, "cabezal", h->head_serial);
    cJSON_AddStringToObject(root, "cartucho", h->cartridge_serial);
    cJSON_AddNumberToObject(root, "dpi_objetivo", COLOR_DPI);
    cJSON_AddNumberToObject(root, "velocidad_mm_s", COLOR_SPEED);
    cJSON_AddBoolToObject(root, "altura_pendiente", true);
    cJSON_AddBoolToObject(root, "paquete_para_firmware", false);
    cJSON *area = cJSON_AddObjectToObject(root, "area_mm");
    cJSON_AddNumberToObject(area, "x", p->x);
    cJSON_AddNumberToObject(area, "y", p->y);
    cJSON_AddNumberToObject(area, "ancho", p->w);
    cJSON_AddNumberToObject(area, "alto", p->h);
    cJSON *offset = cJSON_AddObjectToObject(root, "desfase_mm");
    cJSON_AddNumberToObject(offset, "x", h->x_offset);
    cJSON_AddNumberToObject(offset, "y", h->y_offset);
    return root;
}
