#ifndef XTOOL_VIDEO_H
#define XTOOL_VIDEO_H

#include <stddef.h>
#include <stdint.h>

typedef struct XtVideo XtVideo;
// El receptor se queda con el búfer RGBA y lo libera con free().
typedef void (*xt_video_image)(uint8_t *rgba, int width, int height, void *user);

XtVideo *xt_video_new(void);
void xt_video_free(XtVideo *video);
// Decodifica una trama media_stream; el receptor puede recibir varias imágenes.
int xt_video_feed(XtVideo *video, const uint8_t *payload, size_t size,
                  xt_video_image receiver, void *user);

#endif
