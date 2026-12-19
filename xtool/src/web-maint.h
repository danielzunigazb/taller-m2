#ifndef XTOOL_WEB_MAINT_H
#define XTOOL_WEB_MAINT_H

#include <stdbool.h>

typedef struct WebMaintenance WebMaintenance;
typedef struct {
    unsigned long id;
    bool running, stopping, uncertain, guide_guard;
    int guide;  // -1: sin confirmación; 0/1: última orden aceptada
    char action[24], phase[16], message[256];
    double distance;
} WebMaintStatus;

WebMaintenance *web_maint_new(const char *ip);
void web_maint_free(WebMaintenance *maint);
WebMaintStatus web_maint_status(WebMaintenance *maint);
bool web_maint_busy(WebMaintenance *maint);
bool web_maint_known(const char *action);
// 0 aceptada; 400 valor inválido; 409 falta confirmación o no se puede ejecutar.
int web_maint_submit(WebMaintenance *maint, const char *action, const char *name, bool confirmed);

#endif
