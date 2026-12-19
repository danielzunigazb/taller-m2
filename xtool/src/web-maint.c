#define _POSIX_C_SOURCE 200809L
#include "web-maint.h"
#include "web-laser.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum Tool { NONE = -1, GUIDE_ON, GUIDE_OFF, DISTANCE, VIBRATION, STOP_VIBRATION,
            GYRO, CLEAN_HEAD, CLEAN_SENSOR, BEEP_ON, BEEP_OFF, RENAME, VERIFY_IDLE };
static const char *const actions[] = {"guide-on", "guide-off", "distance", "vibration", "stop-vibration",
    "gyro", "clean-head", "clean-sensor", "beep-on", "beep-off", "rename", "verify-idle"};

struct WebMaintenance {
    const char *ip;
    pthread_t thread;
    pthread_mutex_t mutex;
    pthread_cond_t wake;
    enum Tool queued;
    bool quit, cancel;
    struct timespec guide_deadline;
    WebMaintStatus status;
    char name[65];
};

static enum Tool lookup(const char *action) {
    for (size_t i = 0; action && i < sizeof actions / sizeof actions[0]; ++i)
        if (!strcmp(action, actions[i])) return (enum Tool)i;
    return NONE;
}

bool web_maint_known(const char *action) { return lookup(action) != NONE; }

WebMaintStatus web_maint_status(WebMaintenance *maint) {
    pthread_mutex_lock(&maint->mutex);
    WebMaintStatus status = maint->status;
    pthread_mutex_unlock(&maint->mutex);
    return status;
}

bool web_maint_busy(WebMaintenance *maint) {
    WebMaintStatus status = web_maint_status(maint);
    return status.running || status.guide_guard || status.uncertain;
}

static void finish(WebMaintenance *maint, bool ok, bool uncertain, const char *message, double distance) {
    pthread_mutex_lock(&maint->mutex);
    maint->status.running = maint->status.stopping = false;
    maint->status.uncertain = uncertain;
    maint->status.distance = distance;
    snprintf(maint->status.phase, sizeof maint->status.phase, "%s", ok ? "done" : uncertain ? "unknown" : "failed");
    snprintf(maint->status.message, sizeof maint->status.message, "%s", message);
    pthread_mutex_unlock(&maint->mutex);
}

static void set_guide(WebMaintenance *maint, int guide, bool guard, int seconds) {
    pthread_mutex_lock(&maint->mutex);
    maint->status.guide = guide;
    maint->status.guide_guard = guard;
    clock_gettime(CLOCK_MONOTONIC, &maint->guide_deadline);
    maint->guide_deadline.tv_sec += seconds;
    pthread_mutex_unlock(&maint->mutex);
}

static int cancellation(void *user) {
    WebMaintenance *maint = user;
    pthread_mutex_lock(&maint->mutex);
    bool cancel = maint->cancel || maint->quit;
    pthread_mutex_unlock(&maint->mutex);
    return cancel;
}

static bool check_idle(xt *device, char err[XT_ERRLEN]) {
    for (int i = 0; i < 8; ++i) {
        if (web_m2_idle(device, err)) return true;
        if (xt_pump(device, 200) < 0) break;
    }
    return false;
}

static bool read_result(const char *json, double *distance, int *code) {
    cJSON *result = cJSON_Parse(json);
    const cJSON *info = cJSON_GetObjectItemCaseSensitive(result, "info");
    if (!cJSON_IsObject(info)) info = result;
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(info, "distance");
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(info, "code");
    bool found = cJSON_IsNumber(status) && isfinite(status->valuedouble);
    if (found) *code = status->valueint;
    if (distance && cJSON_IsNumber(value) && isfinite(value->valuedouble)) *distance = value->valuedouble;
    cJSON_Delete(result);
    return found;
}

static void run(WebMaintenance *maint, enum Tool tool, const char *name) {
    char detail[XT_ERRLEN] = "";
    xt *device = web_m2_open(maint->ip, NULL, detail);
    bool uncertain = web_maint_status(maint).uncertain;
    if (!device) {
        if (tool == GUIDE_OFF && web_maint_status(maint).guide_guard) set_guide(maint, -1, true, 0);
        finish(maint, false, uncertain, "No pude conectar con la M2.", 0);
        return;
    }
    bool lid_required = tool == GUIDE_ON || tool == DISTANCE || tool == VIBRATION || tool == GYRO;
    const char *description = "La M2 aceptó el mando.";
    int rc = -1;
    double distance = 0;
    if (tool == GUIDE_OFF) {
        rc = xt_weak_laser(device, 0, detail);
        if (!rc) set_guide(maint, 0, false, 0);
        else if (web_maint_status(maint).guide_guard) set_guide(maint, -1, true, 0);
        description = rc ? "No se confirmó el apagado de la guía." : "La M2 confirmó la orden de apagar la guía.";
    } else if (!web_m2_idle(device, detail) || (lid_required && !web_m2_closed(device, detail))) {
        description = lid_required ? "La M2 debe estar en reposo y con la tapa cerrada." : "La M2 debe estar en reposo.";
    } else if (tool == VERIFY_IDLE) {
        rc = 0;
        uncertain = false;
        description = "La M2 confirmó que está en reposo.";
    } else if (tool == GUIDE_ON) {
        char head[48] = "";
        if (xt_head_type(device, head, sizeof head, detail) || strncmp(head, "LASER_", 6)) {
            description = "La guía requiere un cabezal láser reconocido.";
        } else {
            set_guide(maint, -1, true, 30);
            rc = xt_weak_laser(device, 1, detail);
            if (rc) {
                if (xt_weak_laser(device, 0, detail) == 0) set_guide(maint, 0, false, 0);
                else set_guide(maint, -1, true, 0);
                description = "No se confirmó el encendido. Comprueba la guía antes de abrir la tapa.";
            } else {
                set_guide(maint, 1, true, 30);
                description = "Guía encendida. Se pedirá apagarla en 30 segundos.";
            }
        }
    } else if (tool == DISTANCE || tool == VIBRATION || tool == GYRO) {
        char result[512] = "";
        int code = -1;
        if (tool == DISTANCE) {
            rc = xt_measure_height(device, 40000, result, sizeof result, detail);
            if (!rc && (!read_result(result, &distance, &code) || code || distance <= 0)) rc = -1;
            description = rc ? "La M2 no devolvió una distancia válida." : "Distancia medida en la posición actual del cabezal.";
        } else if (tool == VIBRATION) {
            rc = xt_vibration_interruptible(device, 600000, cancellation, maint, result, sizeof result, detail);
            bool stopped = rc == 1;
            if (!rc && read_result(result, NULL, &code) && code) rc = -1;
            if (stopped) rc = 0;
            description = stopped ? "Calibración detenida." : rc
                ? "No se confirmó el resultado de la calibración." : "La M2 notificó el fin de la calibración.";
        } else {
            rc = xt_gyro_calibration(device, detail);
            description = rc ? "La M2 no confirmó la calibración del giroscopio." : "La M2 aceptó la calibración del giroscopio.";
        }
        if (!check_idle(device, detail)) {
            uncertain = true;
            rc = -1;
            description = "No pude confirmar el reposo tras el mando. Comprueba la máquina antes de desbloquear.";
        }
    } else if (tool == CLEAN_HEAD || tool == CLEAN_SENSOR) {
        rc = xt_reset_clean_time(device, tool == CLEAN_SENSOR, detail);
        description = rc ? "No se confirmó el reinicio del contador." : "La M2 aceptó reiniciar el contador elegido.";
    } else if (tool == RENAME) {
        rc = xt_set_name(device, name, detail);
        description = rc ? "La M2 no confirmó el nombre." : "La M2 aceptó el nombre.";
    } else {
        cJSON *value = cJSON_CreateBool(tool == BEEP_ON);
        rc = value ? xt_set_config(device, "beepEnable", value, detail) : -1;
        cJSON_Delete(value);
        description = rc ? "No se confirmó el ajuste de los pitidos." : "La M2 aceptó el ajuste de los pitidos.";
    }
    xt_close(device);
    if (rc && *detail) fprintf(stderr, "Mantenimiento M2 (%s): %s\n", actions[tool], detail);
    finish(maint, !rc, uncertain, description, !rc ? distance : 0);
}

static void mark_running(WebMaintenance *maint, enum Tool tool) {
    ++maint->status.id;
    maint->status.running = true;
    maint->status.stopping = false;
    maint->status.distance = 0;
    snprintf(maint->status.action, sizeof maint->status.action, "%s", actions[tool]);
    snprintf(maint->status.phase, sizeof maint->status.phase, "running");
    snprintf(maint->status.message, sizeof maint->status.message, "%s",
        tool == VIBRATION ? "Calibrando vibración. Puede tardar varios minutos." : "Comprobando la M2 y aplicando el mando…");
}

static void *worker(void *user) {
    WebMaintenance *maint = user;
    for (;;) {
        pthread_mutex_lock(&maint->mutex);
        while (maint->queued == NONE && !maint->quit) {
            if (maint->status.guide_guard && maint->status.guide == 1) {
                if (pthread_cond_timedwait(&maint->wake, &maint->mutex, &maint->guide_deadline) == ETIMEDOUT &&
                    maint->queued == NONE && !maint->quit) {
                    maint->queued = GUIDE_OFF;
                    mark_running(maint, GUIDE_OFF);
                }
            } else pthread_cond_wait(&maint->wake, &maint->mutex);
        }
        enum Tool tool = maint->queued;
        bool quit = maint->quit, guide = maint->status.guide_guard;
        char name[sizeof maint->name];
        memcpy(name, maint->name, sizeof name);
        maint->queued = NONE;
        pthread_mutex_unlock(&maint->mutex);
        if (quit) {
            if (guide) run(maint, GUIDE_OFF, "");
            return NULL;
        }
        run(maint, tool, name);
    }
}

WebMaintenance *web_maint_new(const char *ip) {
    WebMaintenance *maint = calloc(1, sizeof *maint);
    if (!maint) return NULL;
    maint->ip = ip;
    maint->queued = NONE;
    maint->status.guide = -1;
    snprintf(maint->status.phase, sizeof maint->status.phase, "idle");
    if (pthread_mutex_init(&maint->mutex, NULL)) { free(maint); return NULL; }
    pthread_condattr_t clock;
    if (pthread_condattr_init(&clock)) { pthread_mutex_destroy(&maint->mutex); free(maint); return NULL; }
    int rc = pthread_condattr_setclock(&clock, CLOCK_MONOTONIC);
    if (!rc) rc = pthread_cond_init(&maint->wake, &clock);
    pthread_condattr_destroy(&clock);
    if (!rc) {
        if (!pthread_create(&maint->thread, NULL, worker, maint)) return maint;
        pthread_cond_destroy(&maint->wake);
    }
    pthread_mutex_destroy(&maint->mutex);
    free(maint);
    return NULL;
}

void web_maint_free(WebMaintenance *maint) {
    if (!maint) return;
    pthread_mutex_lock(&maint->mutex);
    maint->quit = maint->cancel = true;
    pthread_cond_signal(&maint->wake);
    pthread_mutex_unlock(&maint->mutex);
    pthread_join(maint->thread, NULL);
    pthread_cond_destroy(&maint->wake);
    pthread_mutex_destroy(&maint->mutex);
    free(maint);
}

int web_maint_submit(WebMaintenance *maint, const char *action, const char *name, bool confirmed) {
    enum Tool tool = lookup(action);
    if (tool == NONE) return 400;
    if (tool == RENAME) {
        if (!name || !*name || strlen(name) > 64 || name[strspn(name, " ")] == '\0') return 400;
        for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
            if (*p < 32 || *p == 127) return 400;
    }
    if (tool != GUIDE_OFF && tool != STOP_VIBRATION && tool != VERIFY_IDLE && !confirmed) return 409;
    int rc = 409;
    pthread_mutex_lock(&maint->mutex);
    if (tool == STOP_VIBRATION) {
        if (maint->status.running && !strcmp(maint->status.action, "vibration") && !maint->cancel) {
            maint->cancel = true;
            maint->status.stopping = true;
            snprintf(maint->status.message, sizeof maint->status.message, "Pidiendo a la M2 detener la vibración…");
            rc = 0;
        }
    } else if (!maint->status.running &&
               (tool == GUIDE_OFF || (!maint->status.guide_guard && (!maint->status.uncertain || tool == VERIFY_IDLE)))) {
        maint->queued = tool;
        maint->cancel = false;
        snprintf(maint->name, sizeof maint->name, "%s", tool == RENAME ? name : "");
        mark_running(maint, tool);
        pthread_cond_signal(&maint->wake);
        rc = 0;
    }
    pthread_mutex_unlock(&maint->mutex);
    return rc;
}
