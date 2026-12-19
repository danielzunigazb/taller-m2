#define _POSIX_C_SOURCE 200809L
#include "web-live.h"
#include "web-laser.h"
#include "video.h"
#include "camera.h"

#include <event2/buffer.h>
#include <event2/bufferevent.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <turbojpeg.h>

struct WebLive {
    WebLive **slot;
    struct event *timer;
    struct evhttp_request *request;
    const char *ip, *camera;
    bool replace, rectify, during_job;
    CamModel model;
    uint8_t *flat;
    pthread_t thread;
    pthread_mutex_t image_lock;
    atomic_bool stop, done;
    uint8_t *jpeg;
    size_t length;
    unsigned long frames;
    tjhandle encoder;
    char error[XT_ERRLEN];
};

static int64_t milliseconds(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

bool web_live_camera(const char *name) {
    return name && (!strcmp(name, "far") || !strcmp(name, "near") || !strcmp(name, "side"));
}

static void publish_image(uint8_t *rgba, int w, int h, void *user) {
    WebLive *stream = user;
    uint8_t *jpeg = NULL;
    size_t size = 0;
    int rc;
    if (stream->rectify && stream->flat) {
        // Vista cenital de 864 x 678 px = 432 x 339 mm: las coordenadas coinciden con el editor.
        cam_rectify(&stream->model, rgba, w, h, stream->flat, 864, 678, 2);
        rc = tj3Compress8(stream->encoder, stream->flat, 864, 0, 678, TJPF_RGBA, &jpeg, &size);
    } else rc = tj3Compress8(stream->encoder, rgba, w, 0, h, TJPF_RGBA, &jpeg, &size);
    free(rgba);
    if (rc || !size || size > 1024 * 1024) {
        tj3Free(jpeg);
        return;
    }
    ++stream->frames;
    pthread_mutex_lock(&stream->image_lock);
    tj3Free(stream->jpeg);
    stream->jpeg = jpeg;
    stream->length = size;
    pthread_mutex_unlock(&stream->image_lock);
}

static void *receive_video(void *user) {
    WebLive *stream = user;
    const char *problem = NULL;
    char detail[XT_ERRLEN] = "";
    XtVideo *decoder = xt_video_new();
    stream->encoder = tj3Init(TJINIT_COMPRESS);
    xt *device = NULL;
    bool requested = false;
    if (!decoder || !stream->encoder || tj3Set(stream->encoder, TJPARAM_QUALITY, 74) ||
        tj3Set(stream->encoder, TJPARAM_SUBSAMP, TJSAMP_420)) {
        problem = "No pude preparar el decodificador de vídeo.";
        goto done;
    }
    device = web_m2_open(stream->ip, NULL, detail);
    if (!device) {
        problem = "No pude conectar con la M2.";
        goto done;
    }
    // Con un trabajo en curso la M2 no está en reposo: el vídeo es de solo lectura y se permite.
    if (!stream->during_job && !web_m2_idle(device, detail)) {
        problem = "La M2 debe estar en reposo para abrir el vídeo.";
        goto done;
    }
    if (stream->replace) xt_camera_live(device, stream->camera, 0, detail);
    if (atomic_load(&stream->stop)) goto done;
    if (!xt_media_channel(device, detail)) {
        problem = "No pude abrir el canal de vídeo de la M2.";
        goto done;
    }
    if (atomic_load(&stream->stop)) goto done;
    requested = true;
    if (xt_camera_live(device, stream->camera, 1, detail)) {
        problem = "No pude iniciar el vídeo. Cierra cualquier otra app que esté usando esa cámara.";
        goto done;
    }

    int64_t last_image = milliseconds();
    while (!atomic_load(&stream->stop)) {
        uint8_t *packet = NULL;
        size_t size = 0;
        int type = 0;
        int rc = xt_media_recv(device, 200, &packet, &size, &type);
        unsigned long previous = stream->frames;
        if (rc > 0) xt_video_feed(decoder, packet, size, publish_image, stream);
        free(packet);
        if (rc < 0) {
            problem = "Se cerró el canal de vídeo de la M2.";
            break;
        }
        if (stream->frames != previous) last_image = milliseconds();
        if (milliseconds() - last_image > 7000) {
            problem = "La cámara no envió imágenes. Cierra las otras vistas en vivo y vuelve a intentarlo.";
            break;
        }
    }
done:
    if (requested) {
        char stop_error[XT_ERRLEN] = "";
        if (xt_camera_live(device, stream->camera, 0, stop_error))
            fprintf(stderr, "Vídeo M2 (%s), cierre: %s\n", stream->camera, stop_error);
    }
    if (device) xt_close(device);
    if (stream->encoder) tj3Destroy(stream->encoder);
    xt_video_free(decoder);
    if (problem && !atomic_load(&stream->stop)) {
        snprintf(stream->error, sizeof stream->error, "%s", problem);
        fprintf(stderr, "Vídeo M2 (%s): %s %s\n", stream->camera, problem, detail);
    }
    atomic_store(&stream->done, true);
    return NULL;
}

static void connection_closed(struct evhttp_connection *connection, void *user) {
    (void)connection;
    WebLive *stream = user;
    stream->request = NULL;
    atomic_store(&stream->stop, true);
}

static void send_frame(struct evhttp_request *req, uint8_t kind, const void *data, size_t size) {
    struct evbuffer *chunk = evbuffer_new();
    if (!chunk) return;
    const uint8_t header[] = {kind, (uint8_t)(size >> 24), (uint8_t)(size >> 16),
                              (uint8_t)(size >> 8), (uint8_t)size};
    if (!evbuffer_add(chunk, header, sizeof header) && !evbuffer_add(chunk, data, size))
        evhttp_send_reply_chunk(req, chunk);
    evbuffer_free(chunk);
}

static void tick(evutil_socket_t socket, short events, void *user) {
    (void)socket;
    (void)events;
    WebLive *stream = user;
    if (stream->request) {
        struct evhttp_connection *conn = evhttp_request_get_connection(stream->request);
        struct bufferevent *bev = conn ? evhttp_connection_get_bufferevent(conn) : NULL;
        if (bev && evbuffer_get_length(bufferevent_get_output(bev)) < 192 * 1024) {
            pthread_mutex_lock(&stream->image_lock);
            uint8_t *jpeg = stream->jpeg;
            size_t length = stream->length;
            stream->jpeg = NULL;
            pthread_mutex_unlock(&stream->image_lock);
            if (jpeg) {
                send_frame(stream->request, 1, jpeg, length);
                tj3Free(jpeg);
            }
        }
    }
    if (atomic_load(&stream->done)) {
        if (stream->request && stream->error[0]) send_frame(stream->request, 2, stream->error, strlen(stream->error));
        web_live_end(stream->slot);
    }
}

int web_live_begin(WebLive **slot, struct event_base *base, struct evhttp_request *req,
                   const char *ip, const char *camera, bool replace, bool rectify, bool during_job) {
    if (*slot || !web_live_camera(camera)) return -1;
    WebLive *stream = calloc(1, sizeof *stream);
    if (!stream) return -1;
    stream->slot = slot;
    stream->request = req;
    stream->ip = ip;
    stream->camera = !strcmp(camera, "far") ? "far" : !strcmp(camera, "near") ? "near" : "side";
    stream->replace = replace;
    stream->during_job = during_job;
    stream->rectify = rectify && !strcmp(stream->camera, "far");
    if (stream->rectify) {
        cam_default_model(&stream->model);
        stream->flat = malloc((size_t)864 * 678 * 4);
        if (!stream->flat) { free(stream); return -1; }
    }
    atomic_init(&stream->stop, false);
    atomic_init(&stream->done, false);
    if (pthread_mutex_init(&stream->image_lock, NULL)) {
        free(stream);
        return -1;
    }
    stream->timer = event_new(base, -1, EV_PERSIST, tick, stream);
    const struct timeval period = {.tv_usec = 20000};
    if (!stream->timer || event_add(stream->timer, &period) || pthread_create(&stream->thread, NULL, receive_video, stream)) {
        if (stream->timer) event_free(stream->timer);
        pthread_mutex_destroy(&stream->image_lock);
        free(stream->flat);
        free(stream);
        return -1;
    }
    *slot = stream;
    evhttp_connection_set_closecb(evhttp_request_get_connection(req), connection_closed, stream);
    struct evkeyvalq *headers = evhttp_request_get_output_headers(req);
    evhttp_add_header(headers, "Content-Type", "application/x-xtool-live");
    evhttp_add_header(headers, "Cache-Control", "no-store");
    evhttp_add_header(headers, "X-Content-Type-Options", "nosniff");
    evhttp_add_header(headers, "Cross-Origin-Resource-Policy", "same-origin");
    evhttp_send_reply_start(req, 200, "OK");
    return 0;
}

void web_live_end(WebLive **slot) {
    WebLive *stream = *slot;
    if (!stream) return;
    *slot = NULL;
    atomic_store(&stream->stop, true);
    if (stream->request) {
        struct evhttp_connection *conn = evhttp_request_get_connection(stream->request);
        if (conn) evhttp_connection_set_closecb(conn, NULL, NULL);
        evhttp_send_reply_end(stream->request);
    }
    event_free(stream->timer);
    pthread_join(stream->thread, NULL);
    tj3Free(stream->jpeg);
    pthread_mutex_destroy(&stream->image_lock);
    free(stream->flat);
    free(stream);
}
