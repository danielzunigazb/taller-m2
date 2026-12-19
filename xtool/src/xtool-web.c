#define _POSIX_C_SOURCE 200809L
#include "camera.h"
#include "job.h"
#include "scene.h"
#include "web-design.h"
#include "web-fit.h"
#include "web-discover.h"
#include "web-color.h"
#include "web-ink.h"
#include "web-laser.h"
#include "web-live.h"
#include "web-maint.h"

#include <event2/buffer.h>
#include <event2/event.h>
#include <event2/http.h>
#include <event2/keyvalq_struct.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <turbojpeg.h>
#include <unistd.h>

enum { PHOTO_SCALE = 2, PHOTO_W = 864, PHOTO_H = 678, WEB_PORT = 8173 };

typedef struct {
    char ip[16];   // laser, mantenimiento y vídeo guardan este puntero: solo se cambia con todos en reposo
    char instance[64];
    WebDiscover *discover;
    Scene baseline;
    unsigned long capture_id;
    bool has_baseline;
    bool stop_live;
    WebLaser *laser;
    WebLive *live;
    uint8_t *last_jpeg;
    size_t last_size;
    WebMaintenance *maintenance;
    struct event_base *events;
    WebPlan plan;
    unsigned long plan_id, design_capture;
    time_t reviewed_at;
    WebColorPlan color;
    WebColorHead color_head;
    unsigned long color_id, color_capture;
    struct { double cx, cy, width, angle; bool valid; } color_place;   // lo pedido para el plan de color vigente
    time_t color_reviewed_at;
    bool color_prepared;
} Mesa;

static void reply(struct evhttp_request *req, int status, const char *type,
                  struct evbuffer *body) {
    struct evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", type);
    evhttp_add_header(headers, "Cache-Control", "no-store");
    evhttp_add_header(headers, "X-Content-Type-Options", "nosniff");
    evhttp_add_header(headers, "Content-Security-Policy",
        "default-src 'none'; script-src 'self'; style-src 'self'; "
        "font-src 'self'; img-src 'self' blob: data:; connect-src 'self'; "
        "base-uri 'none'; frame-ancestors 'none'; form-action 'none'");
    evhttp_add_header(headers, "Cross-Origin-Resource-Policy", "same-origin");
    evhttp_send_reply(req, status, NULL, body);
}

static void message(struct evhttp_request *req, int status, const char *text) {
    struct evbuffer *body = evbuffer_new();
    if (body) evbuffer_add(body, text, strlen(text));
    reply(req, status, "text/plain; charset=utf-8", body);
    if (body) evbuffer_free(body);
}

static void asset(struct evhttp_request *req, const char *path, const char *type) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (fd >= 0) close(fd);
        message(req, 404, "No se encontró el archivo.");
        return;
    }
    struct evbuffer *body = evbuffer_new();
    if (!body || evbuffer_add_file(body, fd, 0, st.st_size) != 0) {
        close(fd);
        if (body) evbuffer_free(body);
        message(req, 500, "No se pudo leer el archivo.");
        return;
    }
    reply(req, 200, type, body);
    evbuffer_free(body);
}

static int photo_rectify(const uint8_t *original, size_t size,
                         uint8_t **jpeg, size_t *jpeg_size) {
    tjhandle decoder = tj3Init(TJINIT_DECOMPRESS);
    tjhandle encoder = tj3Init(TJINIT_COMPRESS);
    uint8_t *pixels = NULL, *rectified = NULL;
    int rc = -1;
    if (!decoder || !encoder || tj3DecompressHeader(decoder, original, size)) goto done;
    int width = tj3Get(decoder, TJPARAM_JPEGWIDTH);
    int height = tj3Get(decoder, TJPARAM_JPEGHEIGHT);
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) goto done;
    pixels = malloc((size_t)width * height * 4);
    rectified = malloc((size_t)PHOTO_W * PHOTO_H * 4);
    if (!pixels || !rectified || tj3Decompress8(decoder, original, size, pixels, 0, TJPF_RGBA)) goto done;
    CamModel model;
    cam_default_model(&model);
    cam_rectify(&model, pixels, width, height, rectified, PHOTO_W, PHOTO_H, PHOTO_SCALE);
    if (tj3Set(encoder, TJPARAM_QUALITY, 92) || tj3Set(encoder, TJPARAM_SUBSAMP, TJSAMP_444)) goto done;
    rc = tj3Compress8(encoder, rectified, PHOTO_W, 0, PHOTO_H, TJPF_RGBA, jpeg, jpeg_size);
done:
    free(pixels);
    free(rectified);
    if (decoder) tj3Destroy(decoder);
    if (encoder) tj3Destroy(encoder);
    return rc;
}

static const cJSON *data(const cJSON *reply) {
    return cJSON_GetObjectItemCaseSensitive(reply, "data");
}

static xt *connect_machine(const Mesa *mesa, cJSON **info_out, char *err) {
    return web_m2_open(mesa->ip, info_out, err);
}

static int camera_capture(Mesa *mesa, const char *camera, bool light,
                          uint8_t **jpeg, size_t *size, char *err) {
    xt *device = connect_machine(mesa, NULL, err);
    if (!device) return -1;
    if (mesa->stop_live) {
        char live_err[XT_ERRLEN];
        xt_camera_live(device, camera, 0, live_err);
    }
    int rc = light ? scene_capture_jpeg(device, jpeg, size, err)
                   : scene_camera_jpeg(device, camera, jpeg, size, err);
    xt_close(device);
    return rc;
}

static void read_field(xt *device, cJSON *object, const char *key, const char *path) {
    cJSON *response = NULL;
    char err[XT_ERRLEN];
    if (xt_request(device, "GET", path, NULL, NULL, 4000, &response, err) == 0) {
        cJSON *field = cJSON_Duplicate(data(response), 1);
        if (field && !cJSON_AddItemToObject(object, key, field)) cJSON_Delete(field);
    }
    cJSON_Delete(response);
}

static const char *const light_names[] = {"far", "near", "left", "right"};

static int read_light(xt *device, const cJSON *params, char *err) {
    cJSON *response = NULL;
    int value = -1;
    if (xt_request(device, "GET", "/v1/project/peripheral/fill-light", params, NULL, 3500, &response, err) == 0) {
        const cJSON *brightness = cJSON_GetObjectItemCaseSensitive(data(response), "brightness");
        if (cJSON_IsNumber(brightness)) value = brightness->valueint;
        else if (cJSON_IsString(brightness) && brightness->valuestring[0]) {
            char *end;
            long level = strtol(brightness->valuestring, &end, 10);
            if (!*end && level >= 0 && level <= 100) value = (int)level;
        }
    }
    cJSON_Delete(response);
    return value >= 0 && value <= 100 ? value : -1;
}

static bool machine_idle(xt *device, char *err) {
    return web_m2_idle(device, err);
}

static bool lid_closed(xt *device, char *err) {
    return web_m2_closed(device, err);
}

static bool position(xt *device, double xyz[3], char *err) {
    cJSON *response = NULL;
    if (xt_request(device, "GET", "/v1/project/device/coordinate", NULL, NULL, 3500, &response, err)) {
        cJSON_Delete(response);
        return false;
    }
    bool valid = true;
    const char *axes[] = {"x", "y", "z"};
    for (int i = 0; i < 3; ++i) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(data(response), axes[i]);
        if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble)) valid = false;
        else xyz[i] = item->valuedouble;
    }
    cJSON_Delete(response);
    return valid;
}

enum MachineAction { JOG_X_NEG, JOG_X_POS, JOG_Y_NEG, JOG_Y_POS, HOME_ALL, HOME_Z, AIR, EXTRACT, HEAD_FAN };

static void machine_control(struct evhttp_request *req, Mesa *mesa, const char *name, const char *value) {
    static const char *const actions[] = {"x-", "x+", "y-", "y+", "home", "home-z", "air", "extract", "head-fan"};
    int action = -1;
    for (size_t i = 0; name && i < sizeof actions / sizeof actions[0]; ++i)
        if (strcmp(name, actions[i]) == 0) action = (int)i;
    char *end = NULL;
    long amount = value ? strtol(value, &end, 10) : -1;
    if (action < 0 || !value || end == value || *end || amount < 0 || amount > 100 ||
        (action <= JOG_Y_POS && amount != 1 && amount != 5 && amount != 10) ||
        ((action == HOME_ALL || action == HOME_Z || action == HEAD_FAN) && amount > 1)) {
        message(req, 400, "El mando o valor no es válido.");
        return;
    }
    char err[XT_ERRLEN] = "";
    xt *device = connect_machine(mesa, NULL, err);
    if (!device) {
        message(req, 503, "No pude conectar con la M2.");
        return;
    }
    if (!machine_idle(device, err) || !lid_closed(device, err)) {
        xt_close(device);
        message(req, 409, "La M2 debe estar en reposo y con la tapa cerrada.");
        return;
    }
    int rc = -1;
    if (action <= JOG_Y_POS) {
        double xyz[3];
        if (!position(device, xyz, err) || fabs(xyz[2]) > 0.05) {
            xt_close(device);
            message(req, 409, "No confirmo una posición elevada del cabezal. Comprueba Z antes de moverlo.");
            return;
        }
        int axis = action <= JOG_X_POS ? 0 : 1;
        xyz[axis] += (action == JOG_X_NEG || action == JOG_Y_NEG) ? -amount : amount;
        if (xyz[0] < 0 || xyz[0] > BED_W || xyz[1] < 0 || xyz[1] > BED_H) {
            xt_close(device);
            message(req, 409, "El destino queda fuera de la mesa.");
            return;
        }
        rc = xt_goto(device, xyz[0], xyz[1], 3000, 10000, err);
    } else if (action == HOME_ALL || action == HOME_Z) {
        rc = xt_home(device, action == HOME_ALL ? "ALL" : "Z", 12000, err);
    } else if (action == AIR) {
        rc = xt_air_pump(device, (int)amount, err);
    } else if (action == EXTRACT) {
        rc = xt_smoke_fan(device, (int)amount, err);
    } else if (action == HEAD_FAN) {
        rc = xt_head_fan(device, amount == 1, err);
    }
    xt_close(device);
    if (rc) {
        fprintf(stderr, "Mando M2 %s: %s\n", name, err);
        message(req, 502, "No se confirmó el mando. Consulta el estado de la M2 antes de repetirlo.");
    } else {
        message(req, 200, action <= HOME_Z ? "La máquina confirmó que terminó el movimiento." : "La M2 aceptó el ajuste.");
    }
}

static void write_light(struct evhttp_request *req, Mesa *mesa, const char *name, const char *value) {
    bool known = false;
    for (size_t i = 0; name && i < sizeof light_names / sizeof light_names[0]; ++i)
        if (!strcmp(name, light_names[i])) known = true;
    char *end;
    long level = value ? strtol(value, &end, 10) : -1;
    if (!known || !value || end == value || *end || level < 0 || level > 100) {
        message(req, 400, "Selecciona una luz y un nivel de 0 a 100.");
        return;
    }
    char err[XT_ERRLEN] = "";
    xt *device = connect_machine(mesa, NULL, err);
    if (!device) {
        message(req, 503, "No pude conectar con la M2.");
        return;
    }
    if (!machine_idle(device, err)) {
        xt_close(device);
        message(req, 409, "La iluminación se ajusta cuando la M2 está en reposo.");
        return;
    }
    cJSON *params = cJSON_CreateObject(), *body = cJSON_CreateObject();
    int actual = -1;
    if (params && body && cJSON_AddStringToObject(params, "name", name) &&
        cJSON_AddNumberToObject(body, "brightness", (double)level)) {
        int rc = xt_request(device, "PUT", "/v1/project/peripheral/fill-light", params, body, 3500, NULL, err);
        if (!rc) actual = read_light(device, params, err);
    }
    cJSON_Delete(params);
    cJSON_Delete(body);
    xt_close(device);
    if (actual < 0) message(req, 502, "No pude confirmar el nivel de luz. Actualiza el estado para comprobarlo.");
    else {
        char level_text[4];
        snprintf(level_text, sizeof level_text, "%d", actual);
        message(req, 200, level_text);
    }
}

static void machine_status(struct evhttp_request *req, Mesa *mesa) {
    char err[XT_ERRLEN] = "";
    cJSON *info = NULL;
    xt *device = connect_machine(mesa, &info, err);
    if (!device) {
        fprintf(stderr, "Estado M2: %s\n", err);
        message(req, 503, "No pude conectar con la M2. Comprueba que está encendida y conectada.");
        return;
    }
    cJSON *status = cJSON_CreateObject();
    if (!status) {
        cJSON_Delete(info);
        xt_close(device);
        message(req, 500, "No pude preparar el estado de la máquina.");
        return;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(data(info), "deviceName");
    const cJSON *firmware = cJSON_GetObjectItemCaseSensitive(data(info), "firmware");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(firmware, "version");
    if (cJSON_IsString(name)) cJSON_AddStringToObject(status, "name", name->valuestring);
    if (cJSON_IsString(version)) cJSON_AddStringToObject(status, "firmware", version->valuestring);
    cJSON_Delete(info);
    read_field(device, status, "job", "/v1/project/running/status");
    read_field(device, status, "lid", "/v1/project/peripheral/lid");
    read_field(device, status, "head", "/v1/project/laser-head/info");
    read_field(device, status, "position", "/v1/project/device/coordinate");
    read_field(device, status, "pallet", "/v1/project/peripheral/pallet");
    cJSON *keys = cJSON_CreateObject(), *settings = NULL;
    cJSON *list = keys ? cJSON_AddArrayToObject(keys, "kv") : NULL;
    if (list && cJSON_AddItemToArray(list, cJSON_CreateString("beepEnable")) &&
        !xt_request(device, "GET", "/v1/platform/device/config", NULL, keys, 3500, &settings, err)) {
        const cJSON *value = cJSON_GetObjectItemCaseSensitive(data(settings), "beepEnable");
        if (cJSON_IsBool(value)) cJSON_AddBoolToObject(status, "beep", cJSON_IsTrue(value));
    }
    cJSON_Delete(keys);
    cJSON_Delete(settings);
    const cJSON *head = cJSON_GetObjectItemCaseSensitive(status, "head");
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(head, "type");
    if (cJSON_IsString(type) && !strcmp(type->valuestring, "PRINT")) {
        read_field(device, status, "ink", "/v1/project/inkjet/ink-volume");
        read_field(device, status, "cap", "/v1/project/inkjet/cap-status");
        read_field(device, status, "cartridge", "/v1/project/inkjet/ink-status");
    } else if (cJSON_IsString(type)) {
        read_field(device, status, "temperature", "/v1/project/laser-head/get-temp");
    }
    cJSON *lights = cJSON_AddObjectToObject(status, "lights");
    for (size_t i = 0; lights && i < sizeof light_names / sizeof light_names[0]; ++i) {
        cJSON *params = cJSON_CreateObject();
        if (params && cJSON_AddStringToObject(params, "name", light_names[i])) {
            int level = read_light(device, params, err);
            if (level >= 0) cJSON_AddNumberToObject(lights, light_names[i], level);
        }
        cJSON_Delete(params);
    }
    xt_close(device);
    char *json = cJSON_PrintUnformatted(status);
    cJSON_Delete(status);
    struct evbuffer *body = evbuffer_new();
    if (json && body && evbuffer_add(body, json, strlen(json)) == 0)
        reply(req, 200, "application/json; charset=utf-8", body);
    else message(req, 500, "No pude mostrar el estado de la máquina.");
    cJSON_free(json);
    if (body) evbuffer_free(body);
}

static void machine_photo(struct evhttp_request *req, Mesa *mesa, const char *camera) {
    if (!camera || (strcmp(camera, "far") && strcmp(camera, "near") && strcmp(camera, "side"))) {
        message(req, 400, "Selecciona una cámara de la M2.");
        return;
    }
    char err[XT_ERRLEN] = "";
    uint8_t *jpg = NULL;
    size_t size = 0;
    if (camera_capture(mesa, camera, false, &jpg, &size, err)) {
        fprintf(stderr, "Cámara %s: %s\n", camera, err);
        message(req, 503, "No pude tomar la foto. Comprueba la conexión y cierra cualquier otra vista en vivo.");
    } else {
        struct evbuffer *body = evbuffer_new();
        if (body && evbuffer_add(body, jpg, size) == 0) reply(req, 200, "image/jpeg", body);
        else message(req, 500, "No pude mostrar la foto de la cámara.");
        if (body) evbuffer_free(body);
    }
    free(jpg);
}

static void capture_token(const Mesa *mesa, char *token, size_t size) {
    snprintf(token, size, "%s:%lu", mesa->instance, mesa->capture_id);
}

static void capture(struct evhttp_request *req, Mesa *mesa, bool review) {
    const struct evkeyvalq *request = evhttp_request_get_input_headers(req);
    const char *generation = evhttp_find_header(request, "X-Mesa-Captura");
    const char *plan = evhttp_find_header(request, "X-Mesa-Plan");
    const char *instance = evhttp_find_header(request, "X-Mesa-Instance");
    bool color = plan && plan[0] == 'c';
    char expected[96];
    capture_token(mesa, expected, sizeof expected);
    if (review && (!mesa->has_baseline || !generation || strcmp(generation, expected))) {
        message(req, 409, "Esta foto ya no es la que está en revisión. Toma otra y vuelve a alinear.");
        return;
    }
    if (review && plan && *plan) {
        char expected_plan[32];
        snprintf(expected_plan, sizeof expected_plan, color ? "c%lu" : "%lu", color ? mesa->color_id : mesa->plan_id);
        bool valid = color ? mesa->color.png && mesa->color_capture == mesa->capture_id
                           : mesa->plan.gcode && mesa->design_capture == mesa->capture_id;
        if (!valid || strcmp(plan, expected_plan) || !instance || strcmp(instance, mesa->instance)) {
            message(req, 409, "Este trazado ya no coincide con la foto. Vuelve a colocarlo y calcularlo.");
            return;
        }
    }
    char err[XT_ERRLEN] = "";
    uint8_t *original = NULL, *jpeg = NULL;
    size_t size = 0, jpeg_size = 0;
    Scene fresh;
    if (camera_capture(mesa, "far", true, &original, &size, err)) {
        fprintf(stderr, "Cámara M2: %s\n", err);
        free(original);
        message(req, 503, "No pude tomar la foto. Comprueba el USB y cierra la vista en vivo en la otra aplicación.");
        return;
    }
    int rc = scene_from_jpeg(original, size, &fresh);
    if (!rc) rc = photo_rectify(original, size, &jpeg, &jpeg_size);
    if (!rc && !review) {
        free(mesa->last_jpeg);
        mesa->last_jpeg = original;
        mesa->last_size = size;
    } else free(original);
    if (rc) {
        tj3Free(jpeg);
        message(req, 502, "La cámara devolvió una foto que no pude preparar. Intenta otra captura.");
        return;
    }
    bool moved = review && scene_diff(&mesa->baseline, &fresh) > (plan ? 0.02 : SCENE_MOVED_THRESHOLD);
    struct evbuffer *body = evbuffer_new();
    if (!body || evbuffer_add(body, jpeg, jpeg_size)) {
        if (body) evbuffer_free(body);
        tj3Free(jpeg);
        message(req, 500, "No pude mostrar la foto. Intenta otra captura.");
        return;
    }
    tj3Free(jpeg);
    if (!review || moved) {
        mesa->reviewed_at = 0;
        mesa->color_reviewed_at = 0;
        mesa->baseline = fresh;
        mesa->has_baseline = true;
        ++mesa->capture_id;
        capture_token(mesa, expected, sizeof expected);
    } else if (plan && *plan) {
        if (color) mesa->color_reviewed_at = time(NULL);
        else mesa->reviewed_at = time(NULL);
    }
    struct evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "X-Mesa-Captura", expected);
    evhttp_add_header(headers, "X-Mesa-Material", moved ? "cambio" : "igual");
    reply(req, 200, "image/jpeg", body);
    evbuffer_free(body);
}

static void design_preview(struct evhttp_request *req, Mesa *mesa) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    if (!origin || strcmp(origin, "http://127.0.0.1:8173") || !intent || strcmp(intent, "design")) {
        message(req, 403, "Abre Diseño desde Taller M2.");
        return;
    }
    struct evbuffer *input = evhttp_request_get_input_buffer(req);
    size_t size = evbuffer_get_length(input);
    struct evbuffer *body = evbuffer_new();
    char err[256];
    WebPlan plan;
    if (!body) {
        message(req, 500, "No pude preparar la vista.");
        return;
    }
    if (web_design_preview(headers, evbuffer_pullup(input, -1), size, body, &plan, err)) {
        message(req, 422, err);
    } else {
        free(mesa->plan.gcode);
        mesa->plan = plan;
        ++mesa->plan_id;
        mesa->reviewed_at = 0;
        const char *generation = evhttp_find_header(headers, "X-Mesa-Captura");
        char estimated[32], expected[96], id[32];
        capture_token(mesa, expected, sizeof expected);
        mesa->design_capture = mesa->has_baseline && generation && !strcmp(generation, expected)
            ? mesa->capture_id : 0;
        snprintf(estimated, sizeof estimated, "%.0f", plan.seconds);
        snprintf(id, sizeof id, "%lu", mesa->plan_id);
        evhttp_add_header(evhttp_request_get_output_headers(req), "X-Mesa-Seconds", estimated);
        evhttp_add_header(evhttp_request_get_output_headers(req), "X-Mesa-Plan", id);
        evhttp_add_header(evhttp_request_get_output_headers(req), "X-Mesa-Instance", mesa->instance);
        reply(req, 200, "image/svg+xml", body);
    }
    evbuffer_free(body);
}

static bool color_origin(struct evhttp_request *req) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    return origin && !strcmp(origin, "http://127.0.0.1:8173") && intent && !strcmp(intent, "color");
}

static double color_number(const struct evkeyvalq *headers, const char *name) {
    const char *text = evhttp_find_header(headers, name);
    char *end;
    if (!text || !*text) return NAN;
    double number = strtod(text, &end);
    return *end ? NAN : number;
}

static void color_preview(struct evhttp_request *req, Mesa *mesa) {
    if (!color_origin(req)) {
        message(req, 403, "Abre la vista de color desde Taller M2.");
        return;
    }
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    struct evbuffer *input = evhttp_request_get_input_buffer(req);
    WebColorPlan plan;
    char err[XT_ERRLEN];
    size_t size = evbuffer_get_length(input);
    double turn = color_number(headers, "X-Mesa-Giro");
    if (web_color_preview(evbuffer_pullup(input, -1), size, color_number(headers, "X-Mesa-X"),
                          color_number(headers, "X-Mesa-Y"), color_number(headers, "X-Mesa-Width"),
                          isnan(turn) ? 0 : turn, &plan, err)) {
        message(req, 422, err);
        return;
    }
    struct evbuffer *body = evbuffer_new();
    if (!body || evbuffer_add(body, plan.png, plan.size)) {
        if (body) evbuffer_free(body);
        free(plan.png);
        message(req, 500, "No pude mostrar la vista previa de color.");
        return;
    }
    free(mesa->color.png);
    mesa->color = plan;
    mesa->color_place.cx = color_number(headers, "X-Mesa-X");
    mesa->color_place.cy = color_number(headers, "X-Mesa-Y");
    mesa->color_place.width = color_number(headers, "X-Mesa-Width");
    mesa->color_place.angle = isnan(turn) ? 0 : turn;
    mesa->color_place.valid = true;
    ++mesa->color_id;
    mesa->color_reviewed_at = 0;
    mesa->color_prepared = false;
    const char *capture = evhttp_find_header(headers, "X-Mesa-Captura");
    char expected[96], id[32], rectangle[160];
    capture_token(mesa, expected, sizeof expected);
    mesa->color_capture = mesa->has_baseline && capture && !strcmp(capture, expected) ? mesa->capture_id : 0;
    snprintf(id, sizeof id, "c%lu", mesa->color_id);
    snprintf(rectangle, sizeof rectangle, "%.6f,%.6f,%.6f,%.6f", plan.x, plan.y, plan.w, plan.h);
    struct evkeyvalq *output = evhttp_request_get_output_headers(req);
    evhttp_add_header(output, "X-Mesa-Plan", id);
    evhttp_add_header(output, "X-Mesa-Instance", mesa->instance);
    evhttp_add_header(output, "X-Mesa-Bounds", rectangle);
    char helper_path[512];
    evhttp_add_header(output, "X-Mesa-Ink-Helper", web_ink_find_helper(helper_path, sizeof helper_path) ? "no" : "yes");
    reply(req, 200, "image/png", body);
    evbuffer_free(body);
}

static bool current_color(const Mesa *mesa, const char *id) {
    char expected[32];
    snprintf(expected, sizeof expected, "c%lu", mesa->color_id);
    return id && mesa->color.png && !strcmp(id, expected);
}

// Última capa de color que se mandó imprimir (posición en coordenadas de la máquina). Sirve para poner la capa
// siguiente exactamente encima sin depender de la escala de la foto; solo vale si la pieza no se movió.
static bool last_color_path(char *out, size_t size) {
    const char *custom = getenv("XTOOL_LAST_COLOR"), *home = getenv("HOME");
    if (custom && !strcmp(custom, "off")) return false;
    if (custom && *custom) return snprintf(out, size, "%s", custom) < (int)size;
    if (!home || !*home) return false;
    char dir[512];
    snprintf(dir, sizeof dir, "%s/.local/state", home);
    mkdir(dir, 0700);
    snprintf(dir, sizeof dir, "%s/.local/state/xtool", home);
    mkdir(dir, 0700);
    return snprintf(out, size, "%s/last-color.json", dir) < (int)size;
}

static void save_last_color(const Mesa *mesa) {
    char path[600];
    if (!mesa->color_place.valid || !strcmp(mesa->ip, "simulated") || !last_color_path(path, sizeof path)) return;   // el simulador no toca el estado real
    cJSON *object = cJSON_CreateObject();
    if (!object) return;
    cJSON_AddNumberToObject(object, "x", mesa->color_place.cx);
    cJSON_AddNumberToObject(object, "y", mesa->color_place.cy);
    cJSON_AddNumberToObject(object, "width", mesa->color_place.width);
    cJSON_AddNumberToObject(object, "angle", mesa->color_place.angle);
    cJSON_AddNumberToObject(object, "time", (double)time(NULL));
    char *text = cJSON_PrintUnformatted(object);
    cJSON_Delete(object);
    FILE *file = text ? fopen(path, "w") : NULL;
    if (file) {
        fprintf(file, "%s\n", text);
        fclose(file);
    }
    cJSON_free(text);
}

static void send_last_color(struct evhttp_request *req) {
    char path[600];
    FILE *file = last_color_path(path, sizeof path) ? fopen(path, "r") : NULL;
    char text[512];
    size_t n = file ? fread(text, 1, sizeof text - 1, file) : 0;
    if (file) fclose(file);
    text[n] = 0;
    cJSON *object = n ? cJSON_Parse(text) : NULL;
    const cJSON *x = cJSON_GetObjectItemCaseSensitive(object, "x"), *y = cJSON_GetObjectItemCaseSensitive(object, "y"),
                *w = cJSON_GetObjectItemCaseSensitive(object, "width"), *a = cJSON_GetObjectItemCaseSensitive(object, "angle"),
                *t = cJSON_GetObjectItemCaseSensitive(object, "time");
    if (!cJSON_IsNumber(x) || !cJSON_IsNumber(y) || !cJSON_IsNumber(w) || !cJSON_IsNumber(a) || !cJSON_IsNumber(t) ||
        w->valuedouble <= 0) {
        cJSON_Delete(object);
        message(req, 404, "Todavía no hay ninguna capa de color impresa desde esta máquina.");
        return;
    }
    cJSON_AddNumberToObject(object, "age", difftime(time(NULL), (time_t)t->valuedouble));
    char *json = cJSON_PrintUnformatted(object);
    cJSON_Delete(object);
    struct evbuffer *body = evbuffer_new();
    if (body && json && evbuffer_add(body, json, strlen(json)) == 0) reply(req, 200, "application/json; charset=utf-8", body);
    else message(req, 500, "No pude leer la última capa impresa.");
    if (body) evbuffer_free(body);
    cJSON_free(json);
}

static void send_color_draft(struct evhttp_request *req, Mesa *mesa, const char *id, bool source) {
    if (!current_color(mesa, id) || !mesa->color_prepared) {
        message(req, 404, "No hay un borrador de color preparado para este diseño.");
        return;
    }
    cJSON *object = source ? NULL : web_color_manifest(&mesa->color, &mesa->color_head);
    char *json = object ? cJSON_Print(object) : NULL;
    struct evbuffer *body = evbuffer_new();
    if (body && (source || json) && evbuffer_add(body, source ? (const void *)mesa->color.png : (const void *)json,
                                                source ? mesa->color.size : strlen(json)) == 0) {
        evhttp_add_header(evhttp_request_get_output_headers(req), "Content-Disposition", source
            ? "attachment; filename=\"color-m2.png\"" : "attachment; filename=\"borrador-color-m2.json\"");
        reply(req, 200, source ? "image/png" : "application/json; charset=utf-8", body);
    } else message(req, 500, "No pude entregar el borrador de color.");
    if (body) evbuffer_free(body);
    cJSON_free(json);
    cJSON_Delete(object);
}

static void color_prepare(struct evhttp_request *req, Mesa *mesa) {
    if (!color_origin(req) || evbuffer_get_length(evhttp_request_get_input_buffer(req))) {
        message(req, 403, "Abre la preparación de color desde Taller M2.");
        return;
    }
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *id = evhttp_find_header(headers, "X-Mesa-Plan");
    const char *instance = evhttp_find_header(headers, "X-Mesa-Instance");
    time_t now = time(NULL);
    if (!instance || strcmp(instance, mesa->instance) || !current_color(mesa, id) ||
        !mesa->has_baseline || mesa->color_capture != mesa->capture_id ||
        !mesa->color_reviewed_at || now < mesa->color_reviewed_at || now - mesa->color_reviewed_at > 180) {
        message(req, 409, "Vuelve a comprobar la posición de la pieza con una foto nueva.");
        return;
    }
    if (mesa->live || web_laser_busy(mesa->laser) || web_maint_busy(mesa->maintenance)) {
        message(req, 409, "Cierra el vídeo o termina la operación activa antes de preparar el color.");
        return;
    }
    mesa->color_prepared = false;
    char err[XT_ERRLEN] = "";
    xt *device = connect_machine(mesa, NULL, err);
    if (!device) {
        message(req, 503, "No pude conectar con la M2 para comprobar el cartucho.");
        return;
    }
    Scene fresh;
    int code = 409;
    const char *reason = err;
    if (!web_m2_idle(device, err) || !web_m2_closed(device, err))
        reason = "La M2 debe estar en reposo y con la tapa cerrada.";
    else if (web_color_readiness(device, &mesa->color, &mesa->color_head, err) == 0) {
        if (mesa->stop_live) xt_camera_live(device, "far", 0, err);
        if (scene_capture(device, &fresh, err)) reason = "No pude comprobar otra vez la posición de la pieza.";
        else if (scene_diff(&mesa->baseline, &fresh) > 0.02) {
            mesa->color_reviewed_at = 0;
            reason = "La pieza cambió de posición. Toma otra foto y vuelve a colocar la imagen.";
        } else code = 200;
    }
    xt_close(device);
    if (code == 200) {
        mesa->color_prepared = true;
        message(req, 200, "Borrador preparado. No se midió la altura ni se envió nada a la M2.");
    } else message(req, code, reason);
}

static void surface_detect(struct evhttp_request *req, Mesa *mesa) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    if (!origin || strcmp(origin, "http://127.0.0.1:8173") || !intent || strcmp(intent, "foto")) {
        message(req, 403, "Esta acción solo se puede usar desde Taller M2.");
        return;
    }
    const char *capture = evhttp_find_header(headers, "X-Mesa-Captura");
    char expected[96];
    capture_token(mesa, expected, sizeof expected);
    if (!mesa->last_jpeg || !capture || strcmp(capture, expected)) {
        message(req, 409, "Toma otra foto: la captura visible ya no coincide con la última de la mesa.");
        return;
    }
    AlignMaterial found;
    char err[XT_ERRLEN] = "";
    int rc = web_find_surface(mesa->last_jpeg, mesa->last_size, &found, err);
    cJSON *object = cJSON_CreateObject();
    if (object) {
        cJSON_AddBoolToObject(object, "found", rc == 0 && found.found);
        if (rc == 0 && found.found) {
            while (found.angle < -45 || found.angle >= 45) {
                found.angle += found.angle < -45 ? 90 : -90;
                const double width = found.w;
                found.w = found.h;
                found.h = width;
            }
            cJSON_AddNumberToObject(object, "cx", found.cx);
            cJSON_AddNumberToObject(object, "cy", found.cy);
            cJSON_AddNumberToObject(object, "w", found.w);
            cJSON_AddNumberToObject(object, "h", found.h);
            cJSON_AddNumberToObject(object, "angle", found.angle);
            cJSON_AddNumberToObject(object, "area", 100 * found.w * found.h / (432 * 339));
        } else cJSON_AddStringToObject(object, "reason", rc ? err : "No distingo ninguna pieza sobre la mesa.");
    }
    char *json = object ? cJSON_PrintUnformatted(object) : NULL;
    struct evbuffer *body = evbuffer_new();
    if (json && body && evbuffer_add(body, json, strlen(json)) == 0) reply(req, 200, "application/json; charset=utf-8", body);
    else message(req, 500, "No pude analizar la superficie.");
    if (body) evbuffer_free(body);
    cJSON_free(json);
    cJSON_Delete(object);
}

static void laser_status(struct evhttp_request *req, Mesa *mesa) {
    LaserStatus status = web_laser_status(mesa->laser);
    cJSON *object = cJSON_CreateObject();
    char id[32];
    snprintf(id, sizeof id, status.ink ? "c%lu" : "%lu", status.plan_id);
    if (object) {
        cJSON_AddStringToObject(object, "phase", web_laser_phase(status.phase));
        cJSON_AddStringToObject(object, "plan", id);
        cJSON_AddStringToObject(object, "instance", mesa->instance);
        cJSON_AddStringToObject(object, "message", status.message);
        cJSON_AddBoolToObject(object, "pending", status.pending);
#ifdef WEB_LASER_SIM_SERVER
        cJSON_AddBoolToObject(object, "simulation", 1);
#endif
        if (status.plan_id) {
            cJSON *settings = cJSON_AddObjectToObject(object, "settings");
            if (settings && status.ink) {
                cJSON_AddStringToObject(settings, "operation", "Impresión a color");
                cJSON_AddStringToObject(settings, "kind", "ink");
            } else if (settings) {
                cJSON_AddStringToObject(settings, "operation", status.process.mode == JOB_CUT ? "Corte" : "Grabado");
                cJSON_AddNumberToObject(settings, "power", status.process.power_pct);
                cJSON_AddNumberToObject(settings, "speed", status.process.speed_mms);
                cJSON_AddNumberToObject(settings, "passes", status.process.passes);
            }
        }
        if (status.distance > 0) cJSON_AddNumberToObject(object, "distance", status.distance);
    }
    char *json = object ? cJSON_PrintUnformatted(object) : NULL;
    struct evbuffer *body = evbuffer_new();
    if (json && body && evbuffer_add(body, json, strlen(json)) == 0)
        reply(req, 200, "application/json; charset=utf-8", body);
    else message(req, 500, "No pude mostrar el estado del trabajo.");
    if (body) evbuffer_free(body);
    cJSON_free(json);
    cJSON_Delete(object);
}

static void laser_action(struct evhttp_request *req, Mesa *mesa) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    const char *choice = evhttp_find_header(headers, "X-Mesa-Action");
    const char *id = evhttp_find_header(headers, "X-Mesa-Plan");
    const char *instance = evhttp_find_header(headers, "X-Mesa-Instance");
    const char *confirmed = evhttp_find_header(headers, "X-Mesa-Present");
    if (!origin || strcmp(origin, "http://127.0.0.1:8173") || !intent || strcmp(intent, "laser") ||
        evbuffer_get_length(evhttp_request_get_input_buffer(req))) {
        message(req, 403, "Esta acción solo se puede usar desde Taller M2.");
        return;
    }
    LaserStatus status = web_laser_status(mesa->laser);
    bool stage = choice && !strcmp(choice, "stage");
    bool for_ink = id && id[0] == 'c';
    unsigned long selected = stage ? (for_ink ? mesa->color_id : mesa->plan_id) : status.plan_id;
    char text[32];
    snprintf(text, sizeof text, for_ink ? "c%lu" : "%lu", selected);
    if (!instance || strcmp(instance, mesa->instance) || !id || !selected || strcmp(id, text) ||
        !choice || (!stage && status.ink != for_ink)) {
        message(req, 409, "El trabajo cambió. Actualiza el estado antes de actuar.");
        return;
    }
    bool requires_presence = stage || !strcmp(choice, "start") || !strcmp(choice, "resume");
    if (requires_presence && (!confirmed || strcmp(confirmed, "yes"))) {
        message(req, 409, "Confirma que estás delante de la M2.");
        return;
    }
    int rc;
    if (stage) {
        if (web_maint_busy(mesa->maintenance)) {
            message(req, 409, "Termina el mantenimiento y apaga la guía antes de preparar.");
            return;
        }
        if (mesa->live) {
            message(req, 409, "Cierra el vídeo en vivo antes de medir y preparar.");
            return;
        }
        time_t now = time(NULL);
        if (for_ink) {
            char helper[512];
            if (!current_color(mesa, id) || !mesa->has_baseline || mesa->color_capture != mesa->capture_id ||
                !mesa->color_reviewed_at || now < mesa->color_reviewed_at || now - mesa->color_reviewed_at > 180) {
                message(req, 409, "Vuelve a comprobar la pieza con otra foto antes de medir.");
                return;
            }
            if (web_ink_find_helper(helper, sizeof helper)) {
                message(req, 409, "Falta el ayudante de datos de tinta (oracle/ink_job.py) y el generador nativo está desactivado (XTOOL_INK_NATIVE=0): quita esa variable o define XTOOL_INK_HELPER con su ruta.");
                return;
            }
            rc = web_laser_stage_ink(mesa->laser, mesa->color_id, &mesa->color, &mesa->baseline, helper);
            if (rc == 0) mesa->color_reviewed_at = 0;
        } else {
        if (!mesa->plan.gcode || !mesa->has_baseline || mesa->design_capture != mesa->capture_id ||
            !mesa->reviewed_at || now < mesa->reviewed_at || now - mesa->reviewed_at > 180) {
            message(req, 409, "Vuelve a comprobar la pieza con otra foto antes de medir.");
            return;
        }
        rc = web_laser_stage(mesa->laser, selected, &mesa->plan, &mesa->baseline);
        if (rc == 0) mesa->reviewed_at = 0;
        }
    } else {
        LaserCommand action;
        if (!strcmp(choice, "start")) action = LASER_START;
        else if (!strcmp(choice, "pause")) action = LASER_PAUSE;
        else if (!strcmp(choice, "resume")) action = LASER_RESUME;
        else if (!strcmp(choice, "stop")) action = LASER_STOP;
        else {
            message(req, 400, "Mando de trabajo desconocido.");
            return;
        }
        rc = web_laser_command(mesa->laser, selected, action);
        if (rc == 0 && action == LASER_START && for_ink) save_last_color(mesa);
    }
    if (rc) message(req, 409, "Este mando no está disponible en el estado actual.");
    else message(req, 202, "Mando en curso.");
}

static void live_camera(struct evhttp_request *req, Mesa *mesa) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    const char *camera = evhttp_find_header(headers, "X-Mesa-Camera");
    if (!origin || strcmp(origin, "http://127.0.0.1:8173") || !intent || strcmp(intent, "video") ||
        evbuffer_get_length(evhttp_request_get_input_buffer(req))) {
        message(req, 403, "Abre el vídeo desde Taller M2.");
    } else if (!web_live_camera(camera)) {
        message(req, 400, "Selecciona una cámara de la M2.");
    } else if (mesa->live || web_maint_busy(mesa->maintenance)) {
        message(req, 409, "Ya hay vídeo abierto o una operación de la M2 en curso.");
    } else if (web_live_begin(&mesa->live, mesa->events, req, mesa->ip, camera, mesa->stop_live,
                          evhttp_find_header(headers, "X-Mesa-Rectify") && !strcmp(evhttp_find_header(headers, "X-Mesa-Rectify"), "yes"),
                          web_laser_busy(mesa->laser))) {
        message(req, 500, "No pude abrir la sesión de vídeo.");
    }
}

static void maintenance_status(struct evhttp_request *req, Mesa *mesa) {
    WebMaintStatus s = web_maint_status(mesa->maintenance);
    cJSON *object = cJSON_CreateObject();
    if (object) {
        cJSON_AddNumberToObject(object, "id", (double)s.id);
        cJSON_AddStringToObject(object, "phase", s.phase);
        cJSON_AddStringToObject(object, "action", s.action);
        cJSON_AddStringToObject(object, "message", s.message);
        cJSON_AddBoolToObject(object, "running", s.running);
        cJSON_AddBoolToObject(object, "stopping", s.stopping);
        cJSON_AddBoolToObject(object, "uncertain", s.uncertain);
        cJSON_AddBoolToObject(object, "guideGuard", s.guide_guard);
        cJSON_AddBoolToObject(object, "laserBusy", web_laser_busy(mesa->laser));
        cJSON_AddBoolToObject(object, "live", mesa->live != NULL);
        if (s.guide >= 0) cJSON_AddBoolToObject(object, "guide", s.guide == 1);
        if (s.distance > 0) cJSON_AddNumberToObject(object, "distance", s.distance);
    }
    char *json = object ? cJSON_PrintUnformatted(object) : NULL;
    struct evbuffer *buffer = evbuffer_new();
    if (json && buffer && evbuffer_add(buffer, json, strlen(json)) == 0)
        reply(req, 200, "application/json; charset=utf-8", buffer);
    else message(req, 500, "No pude mostrar el estado de mantenimiento.");
    if (buffer) evbuffer_free(buffer);
    cJSON_free(json);
    cJSON_Delete(object);
}

static void maintenance_action(struct evhttp_request *req, Mesa *mesa) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    if (!origin || strcmp(origin, "http://127.0.0.1:8173") || !intent || strcmp(intent, "maintenance")) {
        message(req, 403, "Abre Mantenimiento desde Taller M2.");
        return;
    }
    struct evbuffer *buffer = evhttp_request_get_input_buffer(req);
    size_t size = evbuffer_get_length(buffer);
    char input[513];
    if (!size || size >= sizeof input || evbuffer_copyout(buffer, input, size) != (ev_ssize_t)size ||
        memchr(input, 0, size)) {
        message(req, 400, "La solicitud de mantenimiento no es válida.");
        return;
    }
    input[size] = 0;
    cJSON *object = cJSON_ParseWithOpts(input, NULL, 1);
    const char *action = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, "action"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(object, "name"));
    bool confirmed = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(object, "confirmed"));
    int result = 400;
    if (web_maint_known(action)) {
        if (web_laser_busy(mesa->laser) || mesa->live) result = 409;
        else result = web_maint_submit(mesa->maintenance, action, name, confirmed);
    }
    cJSON_Delete(object);
    if (result == 400) message(req, 400, "El mando o el valor no es válido.");
    else if (result == 409) message(req, 409, "Confirma el mando y comprueba que no haya otro trabajo, vídeo o mantenimiento activo.");
    else message(req, 202, "Mando de mantenimiento en curso.");
}

static bool same_origin_action(struct evhttp_request *req, const char *required) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *origin = evhttp_find_header(headers, "Origin");
    const char *intent = evhttp_find_header(headers, "X-Mesa");
    return origin && !strcmp(origin, "http://127.0.0.1:8173") && intent && !strcmp(intent, required) &&
           !evbuffer_get_length(evhttp_request_get_input_buffer(req));
}

static void send_json(struct evhttp_request *req, cJSON *json) {
    char *text = json ? cJSON_PrintUnformatted(json) : NULL;
    struct evbuffer *body = text ? evbuffer_new() : NULL;
    if (body) {
        evbuffer_add(body, text, strlen(text));
        reply(req, 200, "application/json; charset=utf-8", body);
        evbuffer_free(body);
    } else message(req, 500, "No pude preparar la respuesta.");
    free(text);
    cJSON_Delete(json);
}

static void discover_status(struct evhttp_request *req, Mesa *mesa) {
    WebDiscoverStatus found = web_discover_status(mesa->discover);
    cJSON *json = cJSON_CreateObject();
    cJSON *list = json ? cJSON_AddArrayToObject(json, "devices") : NULL;
    if (!list) { cJSON_Delete(json); message(req, 500, "No pude preparar la respuesta."); return; }
    cJSON_AddBoolToObject(json, "running", found.running);
    cJSON_AddNumberToObject(json, "round", (double)found.round);
    cJSON_AddStringToObject(json, "current", mesa->ip);
    for (int i = 0; i < found.count; ++i) {
        const WebDevice *device = &found.devices[i];
        cJSON *item = cJSON_CreateObject();
        if (!item) continue;
        cJSON_AddStringToObject(item, "ip", device->ip);
        cJSON_AddStringToObject(item, "name", device->name);
        cJSON_AddStringToObject(item, "sn", device->sn);
        cJSON_AddStringToObject(item, "code", device->code);
        cJSON_AddStringToObject(item, "firmware", device->firmware);
        cJSON_AddBoolToObject(item, "m2", device->m2);
        cJSON_AddBoolToObject(item, "scan", device->scanned);
        cJSON_AddItemToArray(list, item);
    }
    send_json(req, json);
}

static bool changeable(Mesa *mesa) {
    return !mesa->live && !web_laser_busy(mesa->laser) && !web_maint_busy(mesa->maintenance);
}

static void discover_start(struct evhttp_request *req, Mesa *mesa) {
    if (!same_origin_action(req, "buscar")) message(req, 403, "Esta acción solo se puede usar desde Taller M2.");
    else if (!web_discover_start(mesa->discover)) message(req, 409, "Ya hay una búsqueda en curso.");
    else message(req, 202, "Buscando máquinas en la red…");
}

static void machine_connect(struct evhttp_request *req, Mesa *mesa) {
    if (!same_origin_action(req, "conectar")) {
        message(req, 403, "Esta acción solo se puede usar desde Taller M2.");
        return;
    }
    const char *host = evhttp_find_header(evhttp_request_get_input_headers(req), "X-Mesa-Host");
    if (!host || !web_discover_valid_host(host)) {
        message(req, 400, "La dirección no es válida. Usa una dirección de tu red local.");
        return;
    }
    if (!changeable(mesa)) {
        message(req, 409, "Termina el trabajo, el mantenimiento o el vídeo antes de cambiar de máquina.");
        return;
    }
    char err[XT_ERRLEN] = "";
    cJSON *info = NULL;
    xt *device = web_m2_open(host, &info, err);   // se comprueba antes de cambiar: si falla se conserva la anterior
    if (!device) {
        fprintf(stderr, "Conectar con %s: %s\n", host, err);
        message(req, 502, "No pude conectar con esa M2. Comprueba que es una M2 encendida y que ya está autorizada en este equipo.");
        return;
    }
    xt_close(device);
    snprintf(mesa->ip, sizeof mesa->ip, "%s", host);
    cJSON *json = cJSON_CreateObject();
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(data(info), "deviceName");
    if (json) {
        cJSON_AddStringToObject(json, "ip", mesa->ip);
        if (cJSON_IsString(name)) cJSON_AddStringToObject(json, "name", name->valuestring);
    }
    cJSON_Delete(info);
    send_json(req, json);
}

// Ajusta la imagen nueva a lo que ya está impreso en la pieza, sobre la última foto de la mesa. No cambia ningún
// plan: devuelve una propuesta (centro, ancho, giro y confianza) que la persona revisa y confirma en la web.
static void color_fit(struct evhttp_request *req, Mesa *mesa) {
    if (!color_origin(req)) {
        message(req, 403, "Abre el ajuste de color desde Taller M2.");
        return;
    }
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *capture = evhttp_find_header(headers, "X-Mesa-Captura");
    char expected[96];
    capture_token(mesa, expected, sizeof expected);
    if (!mesa->has_baseline || !mesa->last_jpeg || !capture || strcmp(capture, expected)) {
        message(req, 409, "Toma una foto de la mesa con la capa ya impresa a la vista y vuelve a ajustar.");
        return;
    }
    if (mesa->live || web_laser_busy(mesa->laser) || web_maint_busy(mesa->maintenance)) {
        message(req, 409, "Cierra el vídeo o termina el trabajo antes de ajustar.");
        return;
    }
    struct evbuffer *input = evhttp_request_get_input_buffer(req);
    size_t size = evbuffer_get_length(input);
    double declared = color_number(headers, "X-Mesa-Ref-Length");
    if (isnan(declared) || declared < 0 || declared >= (double)size || size > WEB_DESIGN_MAX) {
        message(req, 400, "Las imágenes no son válidas o superan 8 MB entre las dos.");
        return;
    }
    size_t ref_size = (size_t)declared;
    const uint8_t *bytes = evbuffer_pullup(input, -1);
    AlignFit fit;
    bool used_reference = false;
    char err[XT_ERRLEN] = "";
    if (web_color_fit(mesa->last_jpeg, mesa->last_size, bytes, ref_size, bytes + ref_size, size - ref_size,
                      &fit, &used_reference, err)) {
        message(req, 422, err);
        return;
    }
    cJSON *json = cJSON_CreateObject();
    if (json) {
        cJSON_AddStringToObject(json, "mode", used_reference ? "referencia" : "rectangulo");
        cJSON_AddNumberToObject(json, "x", fit.cx);
        cJSON_AddNumberToObject(json, "y", fit.cy);
        cJSON_AddNumberToObject(json, "width", fit.width);
        cJSON_AddNumberToObject(json, "angle", fit.angle);
        cJSON_AddNumberToObject(json, "ncc", fit.ncc);
        cJSON_AddNumberToObject(json, "confidence", fit.confidence);
        cJSON_AddStringToObject(json, "note", fit.note);
    }
    send_json(req, json);
}

static void route(struct evhttp_request *req, void *user) {
    const struct evkeyvalq *headers = evhttp_request_get_input_headers(req);
    const char *host = evhttp_find_header(headers, "Host");
    if (!host || strcmp(host, "127.0.0.1:8173")) {
        message(req, 403, "Abre la aplicación en 127.0.0.1:8173.");
        return;
    }
    const char *path = evhttp_request_get_uri(req);
    enum evhttp_cmd_type method = evhttp_request_get_command(req);
    if (method == EVHTTP_REQ_GET) {
        if (!strcmp(path, "/")) asset(req, "web/index.html", "text/html; charset=utf-8");
        else if (!strcmp(path, "/mesa.css")) asset(req, "web/mesa.css", "text/css; charset=utf-8");
        else if (!strcmp(path, "/mesa.js")) asset(req, "web/mesa.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/maquina.js")) asset(req, "web/maquina.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/video.js")) asset(req, "web/video.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/mantenimiento.js")) asset(req, "web/mantenimiento.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/diseno.js")) asset(req, "web/diseno.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/laser.js")) asset(req, "web/laser.js", "text/javascript; charset=utf-8");
        else if (!strcmp(path, "/api/laser")) laser_status(req, user);
        else if (!strcmp(path, "/api/maintenance")) maintenance_status(req, user);
        else if (!strncmp(path, "/api/color/source?plan=", sizeof "/api/color/source?plan=" - 1))
            send_color_draft(req, user, path + sizeof "/api/color/source?plan=" - 1, true);
        else if (!strncmp(path, "/api/color/draft?plan=", sizeof "/api/color/draft?plan=" - 1))
            send_color_draft(req, user, path + sizeof "/api/color/draft?plan=" - 1, false);
        else if (!strcmp(path, "/api/color/last")) send_last_color(req);
        else if (!strcmp(path, "/api/machine/discover")) discover_status(req, user);
        else if (!strcmp(path, "/api/machine/live")) {
            Mesa *mesa = user;
            struct evbuffer *json = evbuffer_new();
            if (json) {
                evbuffer_add_printf(json, "{\"open\":%s}", mesa->live ? "true" : "false");
                reply(req, 200, "application/json; charset=utf-8", json);
                evbuffer_free(json);
            } else message(req, 500, "No pude leer el estado del vídeo.");
        }
        else if (!strcmp(path, "/api/machine")) {
            Mesa *mesa = user;
            if (web_laser_busy(mesa->laser) || web_maint_status(mesa->maintenance).running)
                message(req, 409, "Hay una operación en curso. Consulta su estado en Diseño o Mantenimiento.");
            else machine_status(req, mesa);
        }
        else if (strlen(path) > 4 && strlen(path) < 40 && !strcmp(path + strlen(path) - 3, ".js") && path[0] == '/') {
            char file[64] = "web";
            bool safe = true;
            for (const char *c = path + 1; *c; ++c) if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '.')) safe = false;
            if (!safe || strstr(path, "..")) message(req, 404, "Ruta no encontrada.");
            else { strncat(file, path, sizeof file - strlen(file) - 1); asset(req, file, "text/javascript; charset=utf-8"); }
        }
        else if (!strcmp(path, "/favicon.ico")) { reply(req, 204, "image/x-icon", NULL); }
        else if (!strcmp(path, "/overpass-regular.ttf")) asset(req, "assets/fonts/Overpass-Regular.ttf", "font/ttf");
        else if (!strcmp(path, "/overpass-bold.ttf")) asset(req, "assets/fonts/Overpass-Bold.ttf", "font/ttf");
        else message(req, 404, "Ruta no encontrada.");
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/design/preview")) {
        Mesa *mesa = user;
        if (web_laser_busy(mesa->laser)) message(req, 409, "Termina o para el trabajo antes de calcular otro.");
        else design_preview(req, mesa);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/color/preview")) {
        color_preview(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/color/fit")) {
        color_fit(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/color/prepare")) {
        color_prepare(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/laser")) {
        laser_action(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/machine/discover")) {
        discover_start(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/machine/connect")) {
        machine_connect(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/machine/live")) {
        live_camera(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/surface")) {
        Mesa *mesa = user;
        if (mesa->live || web_laser_busy(mesa->laser)) message(req, 409, "Cierra el vídeo o termina el trabajo antes de analizar.");
        else surface_detect(req, mesa);
        return;
    }
    if (method == EVHTTP_REQ_POST && !strcmp(path, "/api/maintenance")) {
        maintenance_action(req, user);
        return;
    }
    if (method == EVHTTP_REQ_POST && (!strcmp(path, "/api/capture") || !strcmp(path, "/api/review") ||
                                     !strcmp(path, "/api/machine/photo") || !strcmp(path, "/api/machine/light") ||
                                     !strcmp(path, "/api/machine/control"))) {
        const char *origin = evhttp_find_header(headers, "Origin");
        const char *intent = evhttp_find_header(headers, "X-Mesa");
        bool lighting = !strcmp(path, "/api/machine/light");
        bool control = !strcmp(path, "/api/machine/control");
        const char *required = control ? "control" : lighting ? "luz" : "foto";
        if (!origin || strcmp(origin, "http://127.0.0.1:8173") || evbuffer_get_length(evhttp_request_get_input_buffer(req)) ||
            !intent || strcmp(intent, required)) {
            message(req, 403, "Esta acción solo se puede usar desde Taller M2.");
            return;
        }
        Mesa *mesa = user;
        if (web_laser_busy(mesa->laser) || web_maint_busy(mesa->maintenance)) {
            message(req, 409, "Termina el trabajo o el mantenimiento y apaga la guía antes de usar esta función.");
            return;
        }
        if (mesa->live && !lighting) {
            message(req, 409, "Cierra el vídeo en vivo antes de usar este mando o tomar otra foto.");
            return;
        }
        if (!strcmp(path, "/api/machine/photo"))
            machine_photo(req, user, evhttp_find_header(headers, "X-Mesa-Camera"));
        else if (lighting)
            write_light(req, user, evhttp_find_header(headers, "X-Mesa-Light"),
                        evhttp_find_header(headers, "X-Mesa-Brightness"));
        else if (control)
            machine_control(req, user, evhttp_find_header(headers, "X-Mesa-Action"),
                            evhttp_find_header(headers, "X-Mesa-Value"));
        else capture(req, user, !strcmp(path, "/api/review"));
        return;
    }
    message(req, 404, "Ruta no encontrada.");
}

static void leave(evutil_socket_t signal_number, short events, void *base) {
    (void)signal_number;
    (void)events;
    event_base_loopbreak(base);
}

int main(int argc, char **argv) {
#ifdef WEB_LASER_SIM_SERVER
    setenv("XTOOL_JOB_LOG", "off", 0);   // la simulación no escribe en el registro de trabajos reales
#endif
    Mesa mesa = {.ip = "172.25.3.1"};   // USB: la M2 da 172.25.3.1 por RNDIS
    struct timespec started = {0};
    clock_gettime(CLOCK_REALTIME, &started);
    snprintf(mesa.instance, sizeof mesa.instance, "%lld-%09ld-%ld",
             (long long)started.tv_sec, started.tv_nsec, (long)getpid());
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--connect") && i + 1 < argc) {
            ++i;
#ifdef WEB_LASER_SIM_SERVER
            bool simulated = !strcmp(argv[i], "simulated");   // el servidor simulado no usa la red
#else
            bool simulated = false;
#endif
            if (!simulated && !web_discover_valid_host(argv[i])) {
                fputs("--connect espera una dirección IPv4 de la red local.\n", stderr);
                return EXIT_FAILURE;
            }
            snprintf(mesa.ip, sizeof mesa.ip, "%s", argv[i]);
        }
        else if (!strcmp(argv[i], "--stop-live")) mesa.stop_live = true;
        else {
            fprintf(stderr, "Uso: %s [--connect IP] [--stop-live]\n", argv[0]);
            return EXIT_FAILURE;
        }
    }
    if (access("web/index.html", R_OK) != 0) {
        fputs("Ejecuta build/xtool-web desde la carpeta xtool/.\n", stderr);
        return EXIT_FAILURE;
    }
    signal(SIGPIPE, SIG_IGN);
    mesa.laser = web_laser_new(mesa.ip, mesa.stop_live);
    mesa.maintenance = web_maint_new(mesa.ip);
    mesa.discover = web_discover_new();
    if (!mesa.laser || !mesa.maintenance || !mesa.discover) {
        fputs("No pude crear el controlador de trabajos.\n", stderr);
        web_discover_free(mesa.discover);
        web_laser_free(mesa.laser);
        web_maint_free(mesa.maintenance);
        return EXIT_FAILURE;
    }
    struct event_base *base = event_base_new();
    mesa.events = base;
    struct evhttp *http = base ? evhttp_new(base) : NULL;
    struct event *term = base ? evsignal_new(base, SIGTERM, leave, base) : NULL;
    struct event *interrupt = base ? evsignal_new(base, SIGINT, leave, base) : NULL;
    int rc = EXIT_FAILURE;
    if (http && evhttp_bind_socket(http, "127.0.0.1", WEB_PORT) == 0) {
        evhttp_set_timeout(http, 15);
        evhttp_set_max_headers_size(http, 8192);
        evhttp_set_max_body_size(http, WEB_DESIGN_MAX);
        evhttp_set_allowed_methods(http, EVHTTP_REQ_GET | EVHTTP_REQ_POST);
        evhttp_set_gencb(http, route, &mesa);
        if (term) event_add(term, NULL);
        if (interrupt) event_add(interrupt, NULL);
        puts("Mesa xTool M2 · http://127.0.0.1:8173/");
        fflush(stdout);
        rc = event_base_dispatch(base) < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
    } else fputs("No pude abrir 127.0.0.1:8173.\n", stderr);
    if (interrupt) event_free(interrupt);
    if (term) event_free(term);
    web_live_end(&mesa.live);
    if (http) evhttp_free(http);
    if (base) event_base_free(base);
    web_laser_free(mesa.laser);
    web_maint_free(mesa.maintenance);
    web_discover_free(mesa.discover);
    free(mesa.plan.gcode);
    free(mesa.color.png);
    free(mesa.last_jpeg);
    return rc;
}
