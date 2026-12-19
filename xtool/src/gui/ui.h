// Tema y componentes: señalética de carretera (ver .impeccable/surfaces/). Todo en modo inmediato sobre Nuklear.
#ifndef UI_H
#define UI_H

#include "nk_sdl3.h"
#include <math.h>
#include <string.h>

// ---- paleta (contrato de dirección) ----
#define C_BLUE       nk_rgb(14, 76, 146)    // azul informativo
#define C_BLUE_DEEP  nk_rgb(9, 56, 112)
#define C_BLUE_HOVER nk_rgb(26, 98, 178)
#define C_WHITE      nk_rgb(255, 255, 255)
#define C_INK        nk_rgb(20, 32, 46)
#define C_MUTED      nk_rgb(74, 88, 104)
#define C_GROUND     nk_rgb(233, 237, 241)
#define C_LINE       nk_rgb(190, 200, 211)
#define C_RED        nk_rgb(212, 32, 42)
#define C_YELLOW     nk_rgb(244, 194, 13)
#define C_YELLOW_HOV nk_rgb(255, 208, 40)
#define C_GREEN      nk_rgb(11, 122, 69)
#define C_GRAY_SIGN  nk_rgb(91, 107, 124)
#define C_CAMERA_BG  nk_rgb(22, 29, 37)

// índices de fuente (orden de nk_sdl_init)
enum { F_REG = 0, F_SEMI, F_BOLD, F_TITLE, F_SMALL, F_HUGE };

typedef struct {
    struct nk_context *ctx;
    struct nk_sdl *sdl;
    struct nk_command_buffer *cv;   // canvas de la ventana activa
} Ui;

static inline const struct nk_user_font *ui_font(Ui *u, int idx) { return &u->sdl->fonts[idx]->handle; }

static inline float ui_text_w(Ui *u, int font, const char *t) {
    const struct nk_user_font *f = ui_font(u, font);
    return f->width(f->userdata, f->height, t, (int)strlen(t));
}

static inline void ui_text(Ui *u, int font, float x, float y, float w, const char *t, struct nk_color col, int align) {
    const struct nk_user_font *f = ui_font(u, font);
    float tw = ui_text_w(u, font, t), ox = x;
    if (align == NK_TEXT_CENTERED) ox = x + (w - tw) / 2;
    else if (align == NK_TEXT_RIGHT) ox = x + w - tw;
    nk_draw_text(u->cv, nk_rect(ox, y, tw + 4, f->height + 2), t, (int)strlen(t), f, nk_rgba(0, 0, 0, 0), col);
}

// Texto que se recorta con tres puntos si no cabe en el ancho dado.
static inline void ui_text_fit(Ui *u, int font, float x, float y, float w, const char *t, struct nk_color col) {
    char buf[260];
    snprintf(buf, sizeof buf, "%s", t);
    if (ui_text_w(u, font, buf) > w) {
        size_t n = strlen(buf);
        while (n > 0) {
            n--;
            while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;   // no cortar a mitad de UTF-8
            buf[n] = 0;
            char probe[270];
            snprintf(probe, sizeof probe, "%s...", buf);
            if (ui_text_w(u, font, probe) <= w) { snprintf(buf, sizeof buf, "%s", probe); break; }
        }
    }
    ui_text(u, font, x, y, w, buf, col, NK_TEXT_LEFT);
}

// ---- pictogramas: trazo uniforme (stroke) sobre caja cuadrada de lado `s` centrada en (cx,cy) ----
enum { IC_CAMERA, IC_MACHINE, IC_DESIGN, IC_CHECK, IC_WARN, IC_STOP, IC_PLUG, IC_LID, IC_LIGHT, IC_BOLT };

static inline void ui_icon(Ui *u, int kind, float cx, float cy, float s, struct nk_color c) {
    struct nk_command_buffer *cv = u->cv;
    float t = s / 12.0f;           // grosor de trazo uniforme
    if (t < 1.8f) t = 1.8f;
    float h = s / 2;
    switch (kind) {
    case IC_CAMERA:
        nk_stroke_rect(cv, nk_rect(cx - h, cy - h * 0.55f, s, h * 1.45f), s * 0.12f, t, c);
        nk_stroke_rect(cv, nk_rect(cx - h * 0.35f, cy - h * 0.95f, h * 0.7f, h * 0.4f), 2, t, c);
        nk_stroke_circle(cv, nk_rect(cx - h * 0.42f, cy - h * 0.2f, h * 0.84f, h * 0.84f), t, c);
        break;
    case IC_MACHINE: {      // pórtico con cabezal y haz
        nk_stroke_rect(cv, nk_rect(cx - h, cy - h, s, h * 0.5f), 3, t, c);
        nk_stroke_rect(cv, nk_rect(cx - h * 0.3f, cy - h * 0.5f, h * 0.6f, h * 0.5f), 2, t, c);
        nk_stroke_line(cv, cx, cy, cx, cy + h * 0.7f, t, c);
        nk_stroke_line(cv, cx - h, cy + h, cx + h, cy + h, t, c);
        break; }
    case IC_DESIGN:         // curva vectorial con dos nodos
        nk_stroke_curve(cv, cx - h, cy + h * 0.7f, cx - h * 0.2f, cy - h * 1.3f, cx + h * 0.2f, cy + h * 1.3f, cx + h, cy - h * 0.7f, t, c);
        nk_stroke_rect(cv, nk_rect(cx - h - 3, cy + h * 0.7f - 3, 7, 7), 1, t * 0.8f, c);
        nk_stroke_rect(cv, nk_rect(cx + h - 4, cy - h * 0.7f - 3, 7, 7), 1, t * 0.8f, c);
        break;
    case IC_CHECK: {
        float p[6] = {cx - h * 0.75f, cy, cx - h * 0.2f, cy + h * 0.6f, cx + h * 0.8f, cy - h * 0.6f};
        nk_stroke_polyline(cv, p, 3, t * 1.4f, c);
        break; }
    case IC_WARN: {         // triángulo de peligro con exclamación
        float p[6] = {cx, cy - h, cx + h, cy + h * 0.8f, cx - h, cy + h * 0.8f};
        nk_stroke_polygon(cv, p, 3, t, c);
        nk_stroke_line(cv, cx, cy - h * 0.3f, cx, cy + h * 0.25f, t * 1.2f, c);
        nk_fill_circle(cv, nk_rect(cx - t * 0.7f, cy + h * 0.4f, t * 1.4f, t * 1.4f), c);
        break; }
    case IC_STOP:           // prohibido: aro y barra
        nk_stroke_circle(cv, nk_rect(cx - h, cy - h, s, s), t * 1.2f, c);
        nk_stroke_line(cv, cx - h * 0.7f, cy + h * 0.7f, cx + h * 0.7f, cy - h * 0.7f, t * 1.2f, c);
        break;
    case IC_PLUG:           // enchufe con barra tachada
        nk_stroke_rect(cv, nk_rect(cx - h * 0.5f, cy - h * 0.2f, h, h * 0.9f), 3, t, c);
        nk_stroke_line(cv, cx - h * 0.25f, cy - h * 0.2f, cx - h * 0.25f, cy - h * 0.8f, t, c);
        nk_stroke_line(cv, cx + h * 0.25f, cy - h * 0.2f, cx + h * 0.25f, cy - h * 0.8f, t, c);
        nk_stroke_line(cv, cx, cy + h * 0.7f, cx, cy + h, t, c);
        nk_stroke_line(cv, cx - h, cy + h, cx + h, cy - h, t, c);
        break;
    case IC_LID:
        nk_stroke_rect(cv, nk_rect(cx - h, cy - h * 0.2f, s, h * 1.1f), 3, t, c);
        nk_stroke_line(cv, cx - h, cy - h * 0.2f, cx - h * 0.6f, cy - h * 0.95f, t, c);
        nk_stroke_line(cv, cx - h * 0.6f, cy - h * 0.95f, cx + h * 0.6f, cy - h * 0.95f, t, c);
        break;
    case IC_LIGHT:
        nk_stroke_circle(cv, nk_rect(cx - h * 0.45f, cy - h * 0.9f, h * 0.9f, h * 0.9f), t, c);
        nk_stroke_line(cv, cx - h * 0.2f, cy + h * 0.2f, cx + h * 0.2f, cy + h * 0.2f, t, c);
        nk_stroke_line(cv, cx - h * 0.15f, cy + h * 0.55f, cx + h * 0.15f, cy + h * 0.55f, t, c);
        break;
    case IC_BOLT: {
        float p[10] = {cx + h * 0.2f, cy - h, cx - h * 0.5f, cy + h * 0.1f, cx, cy + h * 0.1f, cx - h * 0.2f, cy + h, cx + h * 0.5f, cy - h * 0.2f};
        nk_stroke_polyline(cv, p, 5, t, c);
        break; }
    }
}

// ---- componentes ----
// Placa de señal: panel de color con filete interior blanco de esquinas redondeadas (la firma visual).
static inline void ui_plate(Ui *u, struct nk_rect r, struct nk_color fill, struct nk_color rim, float rounding) {
    nk_fill_rect(u->cv, r, rounding, fill);
    nk_stroke_rect(u->cv, nk_rect(r.x + 5, r.y + 5, r.w - 10, r.h - 10), rounding * 0.6f, 2.0f, rim);
}

static inline int ui_hover(Ui *u, struct nk_rect r) { return nk_input_is_mouse_hovering_rect(&u->ctx->input, r); }
static inline int ui_clicked(Ui *u, struct nk_rect r) { return nk_input_mouse_clicked(&u->ctx->input, NK_BUTTON_LEFT, r); }

// Botón estándar. primary=1 -> amarillo de acción (uno por pantalla). Devuelve 1 si se pulsó.
static inline int ui_button(Ui *u, struct nk_rect r, const char *label, int primary, int enabled) {
    int hov = enabled && ui_hover(u, r);
    int down = hov && nk_input_is_mouse_down(&u->ctx->input, NK_BUTTON_LEFT);
    struct nk_color bg, fg = C_INK, bd = C_LINE;
    if (!enabled) { bg = nk_rgb(222, 227, 232); fg = nk_rgb(122, 134, 148); }
    else if (primary) { bg = down ? nk_rgb(222, 172, 0) : hov ? C_YELLOW_HOV : C_YELLOW; bd = nk_rgb(190, 148, 0); }
    else { bg = down ? nk_rgb(214, 222, 231) : hov ? nk_rgb(240, 244, 248) : C_WHITE; }
    nk_fill_rect(u->cv, r, 8, bg);
    nk_stroke_rect(u->cv, r, 8, 1.5f, bd);
    ui_text(u, F_BOLD, r.x, r.y + (r.h - ui_font(u, F_BOLD)->height) / 2, r.w, label, fg, NK_TEXT_CENTERED);
    return enabled && ui_clicked(u, r);
}

// Interruptor (para "En vivo"): pastilla con estado claro y texto. Devuelve 1 si cambió.
static inline int ui_toggle(Ui *u, struct nk_rect r, const char *label, int *on) {
    int hov = ui_hover(u, r);
    struct nk_color bg = *on ? C_BLUE : (hov ? nk_rgb(240, 244, 248) : C_WHITE);
    struct nk_color fg = *on ? C_WHITE : C_INK;
    nk_fill_rect(u->cv, r, 8, bg);
    nk_stroke_rect(u->cv, r, 8, 1.5f, *on ? C_BLUE_DEEP : C_LINE);
    // pista + pomo dibujados
    float tw = 46, th = 24, tx = r.x + 14, ty = r.y + (r.h - th) / 2;
    nk_fill_rect(u->cv, nk_rect(tx, ty, tw, th), th / 2, *on ? C_WHITE : C_LINE);
    float kx = *on ? tx + tw - th + 3 : tx + 3;
    nk_fill_circle(u->cv, nk_rect(kx, ty + 3, th - 6, th - 6), *on ? C_BLUE : C_GRAY_SIGN);
    ui_text(u, F_BOLD, r.x + tw + 28, r.y + (r.h - ui_font(u, F_BOLD)->height) / 2, r.w - tw - 34, label, fg, NK_TEXT_LEFT);
    if (ui_clicked(u, r)) { *on = !*on; return 1; }
    return 0;
}

// Estilos de los widgets reales de Nuklear (campo de texto, deslizador) con la paleta.
static inline void ui_apply_style(struct nk_context *ctx, struct nk_sdl *s) {
    struct nk_style *st = &ctx->style;
    nk_style_set_font(ctx, &s->fonts[F_REG]->handle);
    st->text.color = C_INK;
    st->window.fixed_background = nk_style_item_color(C_GROUND);
    st->window.background = C_GROUND;
    st->window.border = 0;
    st->window.padding = nk_vec2(0, 0);
    st->window.spacing = nk_vec2(0, 0);
    st->window.scrollbar_size = nk_vec2(0, 0);
    st->window.group_padding = nk_vec2(0, 0);
    st->window.min_row_height_padding = 0;

    st->edit.normal = nk_style_item_color(C_WHITE);
    st->edit.hover = nk_style_item_color(C_WHITE);
    st->edit.active = nk_style_item_color(C_WHITE);
    st->edit.border_color = C_LINE;
    st->edit.border = 1.5f;
    st->edit.rounding = 8;
    st->edit.text_normal = C_INK;
    st->edit.text_hover = C_INK;
    st->edit.text_active = C_INK;
    st->edit.cursor_normal = C_BLUE;
    st->edit.cursor_hover = C_BLUE;
    st->edit.cursor_text_normal = C_WHITE;
    st->edit.cursor_text_hover = C_WHITE;
    st->edit.selected_normal = C_BLUE;
    st->edit.selected_hover = C_BLUE;
    st->edit.selected_text_normal = C_WHITE;
    st->edit.selected_text_hover = C_WHITE;
    st->edit.padding = nk_vec2(12, 8);

    st->slider.bar_normal = nk_rgb(205, 213, 222);
    st->slider.bar_hover = nk_rgb(205, 213, 222);
    st->slider.bar_active = nk_rgb(205, 213, 222);
    st->slider.bar_filled = C_BLUE;
    st->slider.cursor_normal = nk_style_item_color(C_BLUE);
    st->slider.cursor_hover = nk_style_item_color(C_BLUE_HOVER);
    st->slider.cursor_active = nk_style_item_color(C_BLUE_DEEP);
    st->slider.bar_height = 8;
    st->slider.cursor_size = nk_vec2(24, 24);
    st->slider.padding = nk_vec2(0, 0);
    st->slider.normal = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    st->slider.hover = nk_style_item_color(nk_rgba(0, 0, 0, 0));
    st->slider.active = nk_style_item_color(nk_rgba(0, 0, 0, 0));
}

#endif
