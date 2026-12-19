// Pantalla Control: mover el cabezal (láser apagado), origen y periféricos.
#ifndef CONTROL_H
#define CONTROL_H

#include "../job.h"
#include "device.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <strings.h>

typedef struct {
    int step_idx;        // 0: 1 mm, 1: 10 mm, 2: 50 mm
    int click_move;      // mover al hacer clic en la mesa
    int air, smoke, fan; // estado de los interruptores (reflejo del último envío)
} Control;

static const double CTL_STEPS[3] = {1, 10, 50};

static void control_defaults(Control *c) { memset(c, 0, sizeof *c); c->step_idx = 1; }

static void ctl_jog(Control *c, Dev *dev, const DevStatus *st, double dx, double dy) {
    double s = CTL_STEPS[c->step_idx];
    dev_goto(dev, st->pos_x + dx * s, st->pos_y + dy * s);
}

static void control_screen(Control *c, Dev *dev, Ui *u, const DevStatus *st, float rail_w, float ww, float wh, float head_h, float foot_h, float pad) {
    float x0 = rail_w + pad, y0 = head_h + 28, ch = wh - head_h - foot_h - 56, pw = 410;
    struct nk_rect P = nk_rect(ww - pad - pw, y0, pw, ch);
    struct nk_rect C = nk_rect(x0, y0, P.x - 24 - x0, ch);
    int idle = st->connected && !strcasecmp(st->state, "Idle") && !st->lid_open && st->job_state != JS_RUNNING && st->job_state != JS_READY;

    // ---- mesa con la posición del cabezal
    nk_fill_rect(u->cv, C, 14, nk_rgb(214, 221, 229));
    double s = fmin(C.w / BED_W, C.h / BED_H);
    struct nk_rect bed = nk_rect(C.x + (C.w - (float)(BED_W * s)) / 2, C.y + (C.h - (float)(BED_H * s)) / 2, (float)(BED_W * s), (float)(BED_H * s));
    nk_fill_rect(u->cv, bed, 4, C_WHITE);
    for (int mm = 50; mm < BED_W; mm += 50) nk_stroke_line(u->cv, (float)(bed.x + mm * s), bed.y, (float)(bed.x + mm * s), bed.y + bed.h, 1.0f, nk_rgb(231, 236, 241));
    for (int mm = 50; mm < BED_H; mm += 50) nk_stroke_line(u->cv, bed.x, (float)(bed.y + mm * s), bed.x + bed.w, (float)(bed.y + mm * s), 1.0f, nk_rgb(231, 236, 241));
    nk_stroke_rect(u->cv, bed, 4, 2.0f, C_GRAY_SIGN);
    float hx = (float)(bed.x + st->pos_x * s), hy = (float)(bed.y + st->pos_y * s);
    nk_stroke_line(u->cv, hx - 14, hy, hx + 14, hy, 2.0f, C_RED);
    nk_stroke_line(u->cv, hx, hy - 14, hx, hy + 14, 2.0f, C_RED);
    nk_stroke_circle(u->cv, nk_rect(hx - 8, hy - 8, 16, 16), 2.0f, C_RED);
    ui_text(u, F_SMALL, bed.x + 6, bed.y + bed.h + 4, 300, "Cruz roja: dónde está el cabezal ahora", C_MUTED, NK_TEXT_LEFT);
    if (c->click_move && idle && nk_input_mouse_clicked(&u->ctx->input, NK_BUTTON_LEFT, bed)) {
        struct nk_vec2 m = u->ctx->input.mouse.pos;
        dev_goto(dev, (m.x - bed.x) / s, (m.y - bed.y) / s);
    }

    // ---- panel
    nk_fill_rect(u->cv, P, 14, C_WHITE);
    nk_stroke_rect(u->cv, P, 14, 1.5f, C_LINE);
    float x = P.x + 22, w = P.w - 44, y = P.y + 16;
    ui_text(u, F_SEMI, x, y, w, "Cabezal", C_BLUE, NK_TEXT_LEFT);
    nk_stroke_line(u->cv, x, y + 26, x + w, y + 26, 2.0f, C_BLUE);
    y += 36;
    char b[96];
    snprintf(b, sizeof b, "X %.1f   Y %.1f mm", st->pos_x, st->pos_y);
    ui_text(u, F_HUGE, x, y, w, b, C_INK, NK_TEXT_LEFT);
    y += 38;
    if (!idle) {
        const char *why = !st->connected ? "Conecta la máquina." : st->lid_open ? "Cierra la tapa para mover." : st->job_state == JS_RUNNING ? "Hay un trabajo en marcha." : st->job_state == JS_READY ? "Hay un trabajo preparado." : "La máquina está ocupada.";
        ui_text(u, F_SMALL, x, y, w, why, C_RED, NK_TEXT_LEFT);
    } else ui_text(u, F_SMALL, x, y, w, "El láser permanece apagado al mover.", C_MUTED, NK_TEXT_LEFT);
    y += 26;

    // pasos
    float tw = (w - 16) / 3;
    static const char *sn[3] = {"1 mm", "10 mm", "50 mm"};
    for (int i = 0; i < 3; i++) {
        struct nk_rect r = nk_rect(x + i * (tw + 8), y, tw, 36);
        int sel = c->step_idx == i, hov = ui_hover(u, r);
        nk_fill_rect(u->cv, r, 8, sel ? C_BLUE : hov ? nk_rgb(240, 244, 248) : C_WHITE);
        nk_stroke_rect(u->cv, r, 8, 1.5f, sel ? C_BLUE_DEEP : C_LINE);
        ui_text(u, F_BOLD, r.x, r.y + 7, r.w, sn[i], sel ? C_WHITE : C_INK, NK_TEXT_CENTERED);
        if (ui_clicked(u, r)) c->step_idx = i;
    }
    y += 48;
    // cruz de movimiento
    float bw = 112, bh = 44, cx = x + w / 2 - bw / 2;
    if (ui_button(u, nk_rect(cx, y, bw, bh), "Arriba", 0, idle)) ctl_jog(c, dev, st, 0, -1);
    y += bh + 8;
    if (ui_button(u, nk_rect(cx - bw - 8, y, bw, bh), "Izquierda", 0, idle)) ctl_jog(c, dev, st, -1, 0);
    if (ui_button(u, nk_rect(cx, y, bw, bh), "Origen", 1, idle)) dev_home(dev);
    if (ui_button(u, nk_rect(cx + bw + 8, y, bw, bh), "Derecha", 0, idle)) ctl_jog(c, dev, st, 1, 0);
    y += bh + 8;
    if (ui_button(u, nk_rect(cx, y, bw, bh), "Abajo", 0, idle)) ctl_jog(c, dev, st, 0, 1);
    y += bh + 12;
    int cm = c->click_move;
    ui_toggle(u, nk_rect(x, y, w, 38), "Mover al hacer clic en la mesa", &cm);
    c->click_move = cm;
    y += 50;

    ui_text(u, F_SEMI, x, y, w, "Máquina", C_BLUE, NK_TEXT_LEFT);
    nk_stroke_line(u->cv, x, y + 26, x + w, y + 26, 2.0f, C_BLUE);
    y += 34;
    int on_air = st->air_on > 0, on_smoke = st->smoke_on > 0, on_fan = st->headfan_on > 0, on_beep = st->beep == 1;
    if (ui_toggle(u, nk_rect(x, y, w, 36), "Bomba de aire", &on_air) && st->connected) dev_air(dev, on_air ? 50 : 0);
    y += 42;
    if (ui_toggle(u, nk_rect(x, y, w, 36), "Extractor de humo", &on_smoke) && st->connected) dev_smoke(dev, on_smoke ? 100 : 0);
    y += 42;
    if (ui_toggle(u, nk_rect(x, y, w, 36), "Ventilador del cabezal", &on_fan) && st->connected) dev_headfan(dev, on_fan);
    y += 42;
    if (st->beep >= 0 && ui_toggle(u, nk_rect(x, y, w, 36), "Pitidos de la máquina", &on_beep)) dev_set_beep(dev, on_beep);
}

#endif
