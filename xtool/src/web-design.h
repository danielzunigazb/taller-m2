#ifndef XTOOL_WEB_DESIGN_H
#define XTOOL_WEB_DESIGN_H

#include <event2/buffer.h>
#include <event2/http.h>
#include <stddef.h>
#include <stdint.h>
#include "job.h"

#define WEB_DESIGN_MAX (8 * 1024 * 1024)

// Genera y verifica un trabajo local; la vista solo contiene segmentos con láser.
typedef struct {
    char *gcode;
    JobParams process;
    double x, y, seconds;
} WebPlan;

int web_design_preview(const struct evkeyvalq *headers, const uint8_t *bytes, size_t size,
                       struct evbuffer *preview, WebPlan *plan, char err[256]);

#endif
