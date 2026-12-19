#ifndef XTOOL_WEB_DISCOVER_H
#define XTOOL_WEB_DISCOVER_H

#include <stdbool.h>

enum { WEB_DISCOVER_MAX = 16 };

typedef struct WebDiscover WebDiscover;
typedef struct {
    char ip[16];          // dirección de origen de la respuesta, no la que declara el JSON
    char name[65], sn[33], code[17], firmware[33];
    bool m2;              // deviceCode == JS002, confirmado por la propia máquina
    bool scanned;         // encontrada por el barrido del puerto 28900 (sin confirmar el modelo)
} WebDevice;
typedef struct {
    bool running;
    unsigned long round;  // aumenta con cada búsqueda iniciada
    int count;
    WebDevice devices[WEB_DISCOVER_MAX];
} WebDiscoverStatus;

WebDiscover *web_discover_new(void);
void web_discover_free(WebDiscover *discover);
// Lanza una búsqueda multicast en segundo plano. false si ya hay una en curso.
bool web_discover_start(WebDiscover *discover);
WebDiscoverStatus web_discover_status(WebDiscover *discover);
// IPv4 literal en una red local (10/8, 172.16/12, 192.168/16 o 169.254/16). Evita que la web apunte a Internet.
bool web_discover_valid_host(const char *host);

#endif
