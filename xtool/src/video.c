#include "video.h"

#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>

struct XtVideo {
    AVCodecContext *decoder;
    AVPacket *packet;
    AVFrame *frame;
    struct SwsContext *scale;
};

XtVideo *xt_video_new(void) {
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    XtVideo *video = codec ? calloc(1, sizeof *video) : NULL;
    if (!video) return NULL;
    video->decoder = avcodec_alloc_context3(codec);
    video->packet = av_packet_alloc();
    video->frame = av_frame_alloc();
    if (!video->decoder || !video->packet || !video->frame) {
        xt_video_free(video);
        return NULL;
    }
    video->decoder->thread_count = 2;
    video->decoder->flags |= AV_CODEC_FLAG_LOW_DELAY;
    video->decoder->max_pixels = 4096 * 4096;
    if (avcodec_open2(video->decoder, codec, NULL) < 0) {
        xt_video_free(video);
        return NULL;
    }
    return video;
}

void xt_video_free(XtVideo *video) {
    if (!video) return;
    avcodec_free_context(&video->decoder);
    av_packet_free(&video->packet);
    av_frame_free(&video->frame);
    sws_freeContext(video->scale);
    free(video);
}

int xt_video_feed(XtVideo *video, const uint8_t *payload, size_t size,
                  xt_video_image receiver, void *user) {
    if (!video || !payload || !receiver || size < 6 || size > 8 * 1024 * 1024) return 0;
    // El primer byte es el tipo de trama de la M2; lo demás es H.264 Annex B.
    ++payload;
    --size;
    if (payload[0] || payload[1] || (payload[2] != 1 && (payload[2] != 0 || payload[3] != 1))) return 0;
    av_packet_unref(video->packet);
    if (av_new_packet(video->packet, (int)size) < 0) return 0;
    memcpy(video->packet->data, payload, size);
    if (avcodec_send_packet(video->decoder, video->packet) < 0) return 0;
    int count = 0;
    AVFrame *frame = video->frame;
    while (avcodec_receive_frame(video->decoder, frame) == 0) {
        int w = frame->width, h = frame->height;
        if (w <= 0 || w > 4096 || h <= 0 || h > 4096) continue;
        int ow = w > 1280 ? 1280 : w, oh = (h * ow / w) & ~1;
        if (oh <= 0) continue;
        video->scale = sws_getCachedContext(video->scale, w, h, frame->format,
            ow, oh, AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, NULL, NULL, NULL);
        uint8_t *rgba = video->scale ? malloc((size_t)ow * oh * 4) : NULL;
        if (!rgba) continue;
        uint8_t *dst[] = {rgba};
        int stride[] = {ow * 4};
        if (sws_scale(video->scale, (const uint8_t *const *)frame->data, frame->linesize,
                      0, h, dst, stride) == oh) {
            receiver(rgba, ow, oh, user);
            ++count;
        } else free(rgba);
    }
    return count;
}
