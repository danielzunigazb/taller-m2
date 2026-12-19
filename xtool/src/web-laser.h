#ifndef XTOOL_WEB_LASER_H
#define XTOOL_WEB_LASER_H

#include "scene.h"
#include "web-design.h"
#include "web-color.h"
#include <stdbool.h>

typedef struct WebLaser WebLaser;
typedef enum {
    LASER_IDLE, LASER_PREPARING, LASER_READY, LASER_STARTING, LASER_RUNNING,
    LASER_PAUSED, LASER_STOPPING, LASER_STOPPED, LASER_FINISHED, LASER_FAILED, LASER_UNKNOWN
} LaserPhase;
typedef enum { LASER_START, LASER_PAUSE, LASER_RESUME, LASER_STOP } LaserCommand;
typedef struct {
    LaserPhase phase;
    unsigned long plan_id;
    bool pending, ink;
    double distance;
    JobParams process;
    char message[256];
} LaserStatus;

WebLaser *web_laser_new(const char *ip, bool stop_live);
void web_laser_free(WebLaser *laser);
LaserStatus web_laser_status(WebLaser *laser);
bool web_laser_busy(WebLaser *laser);
const char *web_laser_phase(LaserPhase phase);
int web_laser_stage(WebLaser *laser, unsigned long id, const WebPlan *plan, const Scene *scene);
// Trabajo de impresión a color: mide la altura sobre el centro, genera los datos de tinta con el ayudante
// `helper`, los sube y deja el trabajo listo (sin iniciar). Comparte fases, parada y registro con el láser.
int web_laser_stage_ink(WebLaser *laser, unsigned long id, const WebColorPlan *plan, const Scene *scene,
                        const char *helper);
int web_laser_command(WebLaser *laser, unsigned long id, LaserCommand command);

xt *web_m2_open(const char *ip, cJSON **info_out, char err[XT_ERRLEN]);
bool web_m2_idle(xt *device, char err[XT_ERRLEN]);
bool web_m2_closed(xt *device, char err[XT_ERRLEN]);

#endif
