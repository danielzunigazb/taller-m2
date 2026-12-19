// Pantalla Herramientas: pausa, luz de guía, medir altura, calibraciones y mantenimiento.
#ifndef TOOLS_H
#define TOOLS_H

#include "device.h"
#include "ui.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <strings.h>

typedef struct {
    int armed;               // herramienta pendiente de confirmar (-1 ninguna)
    unsigned long long arm_t;
} Tools;

static void tools_defaults(Tools *t) { t->armed = -1; t->arm_t = 0; }

// Botón con doble pulsación para acciones que mueven la máquina o cambian datos. Devuelve 1 al confirmar.
static int tools_confirm_button(Tools *t, Ui *u, struct nk_rect r, int id, const char *label, int enabled) {
    unsigned long long now = SDL_GetTicks();
    if (t->armed == id && now - t->arm_t > 5000) t->armed = -1;
    int armed = t->armed == id;
    if (ui_button(u, r, armed ? "Pulsa otra vez" : label, armed ? 1 : 0, enabled)) {
        if (armed) { t->armed = -1; return 1; }
        t->armed = id; t->arm_t = now;
    }
    return 0;
}

static void tools_row(Ui *u, struct nk_rect r, const char *title, const char *desc) {
    nk_fill_rect(u->cv, r, 12, C_WHITE);
    nk_stroke_rect(u->cv, r, 12, 1.5f, C_LINE);
    ui_text(u, F_BOLD, r.x + 20, r.y + 12, r.w - 280, title, C_INK, NK_TEXT_LEFT);
    ui_text_fit(u, F_SMALL, r.x + 20, r.y + 42, r.w - 280, desc, C_MUTED);
}

static void tools_screen(Tools *t, Dev *dev, Ui *u, const DevStatus *st, float rail_w, float ww, float wh, float head_h, float foot_h, float pad) {
    float x0 = rail_w + pad, y0 = head_h + 20, w = ww - rail_w - 2 * pad, rh = 72, gap = 10;
    int idle = st->connected && !strcasecmp(st->state, "Idle") && !st->lid_open && !st->tool_busy &&
               st->job_state != JS_RUNNING && st->job_state != JS_READY;
    int running = st->connected && st->job_state == JS_RUNNING;
    float bx = x0 + w - 210, bw = 190, bh = 44;
    float y = y0;
    (void)foot_h;
    (void)wh;

    // pausa / reanudar
    struct nk_rect r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Pausar el trabajo", "Detiene el cabezal sin cancelar; después puedes reanudar.");
    if (ui_button(u, nk_rect(bx - 200, y + 14, bw, bh), "Pausar", 0, running)) dev_pause(dev);
    if (ui_button(u, nk_rect(bx, y + 14, bw, bh), "Reanudar", 1, running)) dev_resume(dev);
    y += rh + gap;

    // luz de guía
    r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Luz de guía", "Una luz débil que marca dónde trabajará el láser. Con la tapa cerrada.");
    int g = st->guide_on;
    if (ui_button(u, nk_rect(bx - 200, y + 14, bw, bh), "Encender", 0, idle && !g)) dev_guide(dev, 1);
    if (ui_button(u, nk_rect(bx, y + 14, bw, bh), "Apagar", 1, st->connected && g)) dev_guide(dev, 0);
    y += rh + gap;

    // medir altura
    r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Medir la distancia del cabezal", "Lee la distancia a la mesa en un punto fijo. No mide el grosor de tu pieza.");
    if (tools_confirm_button(t, u, nk_rect(bx, y + 14, bw, bh), 1, "Medir", idle)) dev_measure(dev);
    y += rh + gap;

    // calibraciones
    r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Calibrar la vibración", "Ajusta el movimiento para cortes limpios. Tarda varios minutos.");
    if (tools_confirm_button(t, u, nk_rect(bx, y + 14, bw, bh), 2, "Calibrar", idle)) dev_vibration(dev);
    y += rh + gap;
    r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Calibrar el giroscopio", "La máquina debe estar quieta y sobre una superficie plana.");
    if (tools_confirm_button(t, u, nk_rect(bx, y + 14, bw, bh), 3, "Calibrar", idle)) dev_gyro(dev);
    y += rh + gap;

    // mantenimiento
    r = nk_rect(x0, y, w, rh);
    tools_row(u, r, "Limpieza hecha", "Pon a cero el aviso de limpieza cuando limpies el cabezal o el sensor.");
    if (tools_confirm_button(t, u, nk_rect(bx - 200, y + 14, bw, bh), 4, "Cabezal limpio", st->connected && !st->tool_busy)) dev_clean_reset(dev, 0);
    if (tools_confirm_button(t, u, nk_rect(bx, y + 14, bw, bh), 5, "Sensor limpio", st->connected && !st->tool_busy)) dev_clean_reset(dev, 1);
    y += rh + 18;

    // resultado
    const char *msg = st->tool_msg[0] ? st->tool_msg : st->connected ? (idle ? "Elige una herramienta." : "Algunas herramientas necesitan la máquina en reposo y la tapa cerrada.") : "Conecta la máquina.";
    nk_fill_rect(u->cv, nk_rect(x0, y, w, 52), 10, st->tool_busy ? C_YELLOW : nk_rgb(232, 238, 245));
    ui_text_fit(u, F_BOLD, x0 + 18, y + 14, w - 36, msg, C_INK);
}

#endif
