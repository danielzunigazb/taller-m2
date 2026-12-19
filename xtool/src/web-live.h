#ifndef XTOOL_WEB_LIVE_H
#define XTOOL_WEB_LIVE_H

#include <event2/event.h>
#include <event2/http.h>
#include <stdbool.h>

typedef struct WebLive WebLive;
bool web_live_camera(const char *name);

// El slot pertenece al hilo HTTP y se limpia al cerrar la sesión.
int web_live_begin(WebLive **slot, struct event_base *base, struct evhttp_request *req,
                   const char *ip, const char *camera, bool replace, bool rectify, bool during_job);
void web_live_end(WebLive **slot);

#endif
