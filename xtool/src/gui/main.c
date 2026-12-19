// xtool-studio: aplicación gráfica nativa para el xTool M2 (SDL3 + Nuklear, C17).
// Dirección visual: señalética de carretera (ver .impeccable/surfaces/).
#define _GNU_SOURCE
#define NK_SDL3_IMPLEMENTATION
#include "ui.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../third_party/stb_image_write.h"

#include "device.h"
#include "design.h"
#include "control.h"
#include "tools.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#define USB_IP "172.25.3.1"
#define RAIL_W 248.0f
#define HEAD_H 92.0f
#define FOOT_H 44.0f
#define PAD 32.0f

enum { TAB_MACHINE = 0, TAB_CAMERAS, TAB_DESIGN, TAB_CONTROL, TAB_TOOLS, TAB_COUNT };

typedef struct {
    SDL_Texture *tex;
    int w, h;
    uint32_t seq;
} CamView;

typedef struct {
    struct nk_sdl nk;
    SDL_Renderer *ren;
    Dev *dev;
    int tab;
    char ip[64];
    int ip_len;
    int cam_sel;             // 0 far 1 near 2 side
    int live;
    CamView cam[DEV_CAMS];
    int light_val[4];
    int light_init;
    int ip_enter;
    SDL_Window *win;
    Design design;
    Control control;
    Tools tools;
    const char *fake;     // solo capturas: simula un estado de trabajo (running|done|failed|ready)
} App;

static const char *TAB_TITLE[TAB_COUNT] = {"Máquina", "Cámaras", "Diseño", "Control", "Herramientas"};
static const char *TAB_DESC[TAB_COUNT] = {"Conexión y estado", "Ver dentro de la máquina", "Crear y grabar", "Mover y ajustar", "Medir y mantener"};
static const char *TAB_HEAD[TAB_COUNT] = {"Conecta y comprueba tu máquina", "Mira la mesa antes de grabar", "Prepara tu trabajo", "Mueve el cabezal y maneja los ajustes", "Medir, calibrar y mantener la máquina"};
static const int TAB_ICON[TAB_COUNT] = {IC_MACHINE, IC_CAMERA, IC_DESIGN, IC_BOLT, IC_WARN};

// cámara -> título y ayuda en lenguaje llano (orden de la máquina: far, near, side)
static const char *CAM_TITLE[DEV_CAMS] = {"Toda la mesa", "Bajo el cabezal", "Vista lateral"};
static const char *CAM_HELP[DEV_CAMS] = {"Para colocar el material", "Detalle exacto del grabado", "Para ver la altura"};
static const int CAM_ORDER[3] = {0, 1, 2};
static const char *LIGHT_LABEL[4] = {"Luz de la mesa", "Luz del cabezal", "Luz izquierda", "Luz derecha"};

// ---------------------------------------------------------------- estado de la placa
typedef struct {
    struct nk_color fill, fg;
    const char *word;
    char sub[96];
    int icon;
} Plate;

static int has_ci(const char *h, const char *n);
static const char *mode_es(const char *m) {
    if (!m || !m[0]) return "Sin datos";
    if (has_ci(m, "idle")) return "En reposo";
    if (has_ci(m, "process") || has_ci(m, "work") || has_ci(m, "run")) return "Grabando";
    if (has_ci(m, "pause")) return "En pausa";
    if (has_ci(m, "home")) return "Buscando el origen";
    return m;
}

static int has_ci(const char *h, const char *n) { return h && strcasestr(h, n) != NULL; }

static Plate plate_for(const DevStatus *st) {
    Plate p = {C_GRAY_SIGN, C_WHITE, "SIN CONEXIÓN", "", IC_PLUG};
    if (st->pairing) {
        p.fill = C_YELLOW; p.fg = C_INK; p.word = "AUTORIZA"; p.icon = IC_WARN;
        snprintf(p.sub, sizeof p.sub, "Pulsa el botón de la máquina");
        return p;
    }
    if (!st->connected) { snprintf(p.sub, sizeof p.sub, "Conecta el cable USB"); return p; }
    snprintf(p.sub, sizeof p.sub, "%s", st->name[0] ? st->name : "xTool M2");
    if (has_ci(st->state, "err") || has_ci(st->state, "alarm") || has_ci(st->state, "stop") || has_ci(st->state, "fault")) {
        p.fill = C_RED; p.fg = C_WHITE; p.word = "PARADA"; p.icon = IC_STOP; return p;
    }
    if (st->lid_open) { p.fill = C_YELLOW; p.fg = C_INK; p.word = "TAPA ABIERTA"; p.icon = IC_LID; return p; }
    if (has_ci(st->state, "ready")) {   // trabajo cargado esperando iniciar: no está grabando, pero hay algo preparado
        p.fill = C_YELLOW; p.fg = C_INK; p.word = "EN ESPERA"; p.icon = IC_WARN;
        snprintf(p.sub, sizeof p.sub, "Hay un trabajo preparado");
        return p;
    }
    if (st->homing || st->moving || (st->state[0] && !has_ci(st->state, "idle"))) {
        p.fill = C_YELLOW; p.fg = C_INK; p.word = "TRABAJANDO"; p.icon = IC_WARN; return p;
    }
    p.fill = C_GREEN; p.fg = C_WHITE; p.word = "LISTA"; p.icon = IC_CHECK;
    return p;
}

// ---------------------------------------------------------------- imágenes
static void upload_new_images(App *a) {
    for (int i = 0; i < DEV_CAMS; i++) {
        DevImage im;
        if (!dev_take_image(a->dev, i, &im)) continue;
        CamView *c = &a->cam[i];
        if (!c->tex || c->w != im.w || c->h != im.h) {
            if (c->tex) SDL_DestroyTexture(c->tex);
            c->tex = SDL_CreateTexture(a->ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, im.w, im.h);
            SDL_SetTextureScaleMode(c->tex, SDL_SCALEMODE_LINEAR);
            c->w = im.w;
            c->h = im.h;
        }
        SDL_UpdateTexture(c->tex, NULL, im.rgba, im.w * 4);
        c->seq = im.seq;
        free(im.rgba);
    }
}

// ---------------------------------------------------------------- carril izquierdo
static void draw_rail(App *a, Ui *u, float wh, const DevStatus *st) {
    nk_fill_rect(u->cv, nk_rect(0, 0, RAIL_W, wh), 0, C_BLUE);

    Plate p = plate_for(st);
    struct nk_rect pr = nk_rect(16, 16, RAIL_W - 32, 176);
    ui_plate(u, pr, p.fill, p.fg, 14);
    float cx = pr.x + pr.w / 2;
    nk_fill_circle(u->cv, nk_rect(cx - 34, pr.y + 22, 68, 68), p.fg);
    ui_icon(u, p.icon, cx, pr.y + 56, 34, p.fill);
    ui_text(u, F_HUGE, pr.x, pr.y + 100, pr.w, p.word, p.fg, NK_TEXT_CENTERED);
    ui_text_fit(u, F_SMALL, pr.x + 14, pr.y + 138, pr.w - 28, p.sub, p.fg);

    float y = pr.y + pr.h + 28;
    for (int i = 0; i < TAB_COUNT; i++) {
        struct nk_rect r = nk_rect(16, y, RAIL_W - 32, 76);
        int sel = a->tab == i, hov = ui_hover(u, r);
        struct nk_color bg = sel ? C_WHITE : hov ? C_BLUE_HOVER : C_BLUE_DEEP;
        struct nk_color fg = sel ? C_BLUE : C_WHITE;
        nk_fill_rect(u->cv, r, 12, bg);
        if (sel) nk_stroke_rect(u->cv, nk_rect(r.x + 4, r.y + 4, r.w - 8, r.h - 8), 9, 1.5f, C_BLUE);
        ui_icon(u, TAB_ICON[i], r.x + 38, r.y + r.h / 2, 30, fg);
        ui_text(u, F_BOLD, r.x + 72, r.y + 14, r.w - 80, TAB_TITLE[i], fg, NK_TEXT_LEFT);
        ui_text(u, F_SMALL, r.x + 72, r.y + 42, r.w - 80, TAB_DESC[i], sel ? C_MUTED : nk_rgb(205, 222, 242), NK_TEXT_LEFT);
        if (ui_clicked(u, r)) a->tab = i;
        y += 76 + 10;
    }
    // parada de emergencia visible desde cualquier pantalla mientras graba
    if (st->job_state == JS_RUNNING) {
        struct nk_rect r = nk_rect(16, wh - 120, RAIL_W - 32, 100);
        int hov = ui_hover(u, r);
        nk_fill_rect(u->cv, r, 14, hov ? nk_rgb(232, 52, 62) : C_RED);
        nk_stroke_rect(u->cv, nk_rect(r.x + 5, r.y + 5, r.w - 10, r.h - 10), 9, 2.0f, C_WHITE);
        ui_text(u, F_TITLE, r.x, r.y + 24, r.w, "PARAR", C_WHITE, NK_TEXT_CENTERED);
        ui_text(u, F_SMALL, r.x, r.y + 66, r.w, "Detiene el trabajo", C_WHITE, NK_TEXT_CENTERED);
        if (ui_clicked(u, r)) dev_job_cancel(a->dev);
    }
}

// ---------------------------------------------------------------- cabecera y pie
static void draw_itinerary(Ui *u, float right, float y, int current) {
    static const char *steps[3] = {"Diseñar", "Revisar", "Grabar"};
    float w[3], total = 0;
    for (int i = 0; i < 3; i++) { w[i] = ui_text_w(u, F_BOLD, steps[i]); total += w[i] + 38; }
    total += 2 * 36;
    float x = right - total;
    for (int i = 0; i < 3; i++) {
        struct nk_color c = i == current ? C_BLUE : C_MUTED;
        float cy = y + 22;
        if (i == current) nk_fill_circle(u->cv, nk_rect(x, cy - 11, 22, 22), C_BLUE);
        else nk_stroke_circle(u->cv, nk_rect(x + 1, cy - 10, 20, 20), 2.0f, C_MUTED);
        ui_text(u, F_BOLD, x + 32, y + 10, w[i] + 4, steps[i], c, NK_TEXT_LEFT);
        x += 32 + w[i] + 4;
        if (i < 2) { nk_stroke_line(u->cv, x + 8, cy, x + 36, cy, 2.0f, C_LINE); x += 44; }
    }
}

static void draw_header(App *a, Ui *u, float ww) {
    float x0 = RAIL_W;
    nk_fill_rect(u->cv, nk_rect(x0, 0, ww - RAIL_W, HEAD_H), 0, C_WHITE);
    nk_stroke_line(u->cv, x0, HEAD_H, ww, HEAD_H, 1.5f, C_LINE);
    ui_text(u, F_TITLE, x0 + PAD, 14, ww - RAIL_W - 2 * PAD, TAB_TITLE[a->tab], C_INK, NK_TEXT_LEFT);
    ui_text(u, F_REG, x0 + PAD, 56, ww - RAIL_W - 2 * PAD, TAB_HEAD[a->tab], C_MUTED, NK_TEXT_LEFT);
    if (a->tab == TAB_DESIGN) draw_itinerary(u, ww - PAD, 22, a->design.step);
}

static void draw_footer(Ui *u, float ww, float wh, const DevStatus *st) {
    float y = wh - FOOT_H;
    nk_fill_rect(u->cv, nk_rect(RAIL_W, y, ww - RAIL_W, FOOT_H), 0, C_WHITE);
    nk_stroke_line(u->cv, RAIL_W, y, ww, y, 1.5f, C_LINE);
    ui_text_fit(u, F_REG, RAIL_W + PAD, y + 11, ww - RAIL_W - 2 * PAD, st->msg, C_MUTED);
}

// ---------------------------------------------------------------- panel blanco
static void panel(Ui *u, struct nk_rect r) {
    nk_fill_rect(u->cv, r, 14, C_WHITE);
    nk_stroke_rect(u->cv, r, 14, 1.5f, C_LINE);
}

// ---------------------------------------------------------------- pantalla Máquina
static void row_kv(Ui *u, float x, float y, float w, const char *k, const char *v, int last) {
    ui_text(u, F_REG, x, y + 11, w * 0.46f, k, C_MUTED, NK_TEXT_LEFT);
    ui_text_fit(u, F_BOLD, x + w * 0.46f, y + 10, w * 0.54f, v, C_INK);
    if (!last) nk_stroke_line(u->cv, x, y + 42, x + w, y + 42, 1.0f, nk_rgb(224, 230, 236));
}

static void section_label(Ui *u, float x, float y, float w, const char *t) {
    ui_text(u, F_SEMI, x, y, w, t, C_BLUE, NK_TEXT_LEFT);
    nk_stroke_line(u->cv, x, y + 28, x + w, y + 28, 2.0f, C_BLUE);
}

static void screen_machine(App *a, Ui *u, float ww, float wh, const DevStatus *st) {
    struct nk_context *ctx = u->ctx;
    float x0 = RAIL_W + PAD, y0 = HEAD_H + 28;
    float ch = wh - HEAD_H - FOOT_H - 56;
    float lw = 430, rw = ww - RAIL_W - 2 * PAD - lw - 24;
    struct nk_rect L = nk_rect(x0, y0, lw, 372), R = nk_rect(x0 + lw + 24, y0, rw, ch);
    panel(u, L);
    panel(u, R);

    // --- Conexión
    ui_text(u, F_BOLD, L.x + 24, L.y + 20, L.w - 48, "Conexión", C_INK, NK_TEXT_LEFT);
    ui_text(u, F_REG, L.x + 24, L.y + 56, L.w - 48, "Dirección de la máquina", C_MUTED, NK_TEXT_LEFT);
    struct nk_rect ed = nk_rect(L.x + 24, L.y + 86, L.w - 48, 50);
    struct nk_rect b1 = nk_rect(L.x + 24, L.y + 156, L.w - 48, 52);
    struct nk_rect b2 = nk_rect(L.x + 24, L.y + 220, L.w - 48, 56);

    if (ui_button(u, b1, "Usar el cable USB", 0, 1)) { snprintf(a->ip, sizeof a->ip, "%s", USB_IP); a->ip_len = (int)strlen(a->ip); }
    int primary_click = ui_button(u, b2, st->pairing ? "Esperando autorización..." : st->connected ? "Desconectar" : "Conectar",
                                  !st->connected && !st->pairing, !st->pairing);
    if (primary_click || a->ip_enter) {
        if (st->connected && primary_click) dev_disconnect(a->dev);
        else if (!st->connected) { a->ip[a->ip_len] = 0; dev_connect(a->dev, a->ip); }
    }
    a->ip_enter = 0;
    ui_text(u, F_SMALL, L.x + 24, L.y + 298, L.w - 48, "Con el cable USB la dirección es siempre la misma.", C_MUTED, NK_TEXT_LEFT);
    ui_text(u, F_SMALL, L.x + 24, L.y + 322, L.w - 48, "Por WiFi, escribe la dirección que muestra la máquina.", C_MUTED, NK_TEXT_LEFT);

    // campo de texto real de Nuklear, colocado con layout_space (origen = esquina de la ventana "main")
    nk_layout_space_begin(ctx, NK_STATIC, wh, 4);
    nk_layout_space_push(ctx, nk_rect(ed.x - RAIL_W, ed.y, ed.w, ed.h));
    nk_flags ev = nk_edit_string(ctx, NK_EDIT_FIELD | NK_EDIT_SIG_ENTER, a->ip, &a->ip_len, (int)sizeof a->ip - 1, nk_filter_default);
    if (ev & NK_EDIT_COMMITED) a->ip_enter = 1;
    nk_layout_space_end(ctx);

    // --- Información
    ui_text(u, F_BOLD, R.x + 24, R.y + 20, R.w - 48, "Tu máquina", C_INK, NK_TEXT_LEFT);
    if (st->pairing) {
        float cx = R.x + R.w / 2, cy = R.y + R.h / 2 - 70;
        nk_fill_circle(u->cv, nk_rect(cx - 44, cy - 44, 88, 88), C_YELLOW);
        ui_icon(u, IC_WARN, cx, cy, 44, C_INK);
        ui_text(u, F_HUGE, R.x, cy + 62, R.w, "Autoriza este ordenador", C_INK, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 100, R.w, "Pulsa una vez el botón de la máquina.", C_MUTED, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 128, R.w, "Solo hace falta la primera vez por WiFi.", C_MUTED, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 156, R.w, "Tienes un minuto.", C_MUTED, NK_TEXT_CENTERED);
        return;
    }
    if (!st->connected) {
        float cx = R.x + R.w / 2, cy = R.y + R.h / 2 - 70;
        nk_fill_circle(u->cv, nk_rect(cx - 44, cy - 44, 88, 88), C_GROUND);
        ui_icon(u, IC_PLUG, cx, cy, 44, C_GRAY_SIGN);
        ui_text(u, F_HUGE, R.x, cy + 62, R.w, "Aún no hay conexión", C_INK, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 100, R.w, "1. Enciende la máquina.", C_MUTED, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 128, R.w, "2. Conecta el cable USB al ordenador.", C_MUTED, NK_TEXT_CENTERED);
        ui_text(u, F_REG, R.x, cy + 156, R.w, "3. Pulsa «Conectar».", C_MUTED, NK_TEXT_CENTERED);
        return;
    }
    char b[96];
    float rx = R.x + 24, rwid = R.w - 48, ry = R.y + 64;
    section_label(u, rx, ry, rwid, "Estado");
    ry += 38;
    row_kv(u, rx, ry, rwid, "Modo", mode_es(st->state), 0); ry += 42;
    row_kv(u, rx, ry, rwid, "Tapa", st->lid_open ? "Abierta" : "Cerrada", 0); ry += 42;
    snprintf(b, sizeof b, "%.1f °C", st->head_temp);
    row_kv(u, rx, ry, rwid, "Temperatura del cabezal", b, 1); ry += 62;

    section_label(u, rx, ry, rwid, "Identificación");
    ry += 38;
    row_kv(u, rx, ry, rwid, "Nombre", st->name, 0); ry += 42;
    row_kv(u, rx, ry, rwid, "Modelo", strcmp(st->code, "JS002") == 0 ? "xTool M2" : st->code, 0); ry += 42;
    row_kv(u, rx, ry, rwid, "Número de serie", st->sn, 0); ry += 42;
    row_kv(u, rx, ry, rwid, "Programa interno", st->fw, 1); ry += 62;

    section_label(u, rx, ry, rwid, "Uso y red");
    ry += 38;
    row_kv(u, rx, ry, rwid, "Láser", st->laser[0] ? st->laser : "—", 0); ry += 42;
    snprintf(b, sizeof b, "%d", st->work_count);
    row_kv(u, rx, ry, rwid, "Trabajos realizados", b, 0); ry += 42;
    snprintf(b, sizeof b, "%.1f h", st->laser_hours);
    row_kv(u, rx, ry, rwid, "Horas de láser", b, 0); ry += 42;
    if (st->wifi_ssid[0]) snprintf(b, sizeof b, "%s  (%d dBm)", st->wifi_ssid, st->wifi_rssi);
    else snprintf(b, sizeof b, "Sin WiFi");
    row_kv(u, rx, ry, rwid, "Red WiFi de la máquina", b, 1);
    if (st->head_print) {   // tarjeta propia bajo «Conexión»
        struct nk_rect M = nk_rect(L.x, L.y + L.h + 18, L.w, 196);
        nk_fill_rect(u->cv, M, 14, C_WHITE);
        nk_stroke_rect(u->cv, M, 14, 1.5f, C_LINE);
        float mx = M.x + 24, mw = M.w - 48, my = M.y + 18;
        ui_text(u, F_BOLD, mx, my, mw, "Módulo de color", C_INK, NK_TEXT_LEFT);
        my += 40;
        if (st->ink[0] >= 0) snprintf(b, sizeof b, "C %.0f  M %.0f  Y %.0f  K %.0f %%", st->ink[0], st->ink[1], st->ink[2], st->ink[3]);
        else snprintf(b, sizeof b, "Sin datos");
        row_kv(u, mx, my, mw, "Tinta", b, 0); my += 42;
        row_kv(u, mx, my, mw, "Tapa del cartucho", st->cap_off == 1 ? "Quitada" : st->cap_off == 0 ? "Puesta" : "—", 0); my += 42;
        ui_text_fit(u, F_SMALL, mx, my + 4, mw, st->cap_off == 1 ? "Lista para imprimir." : st->cap_off == 0 ? "Quítala del cartucho antes de imprimir." : "", st->cap_off == 0 ? C_RED : C_MUTED);
    }
}

// ---------------------------------------------------------------- pantalla Cámaras
static void draw_image_fit(Ui *u, SDL_Texture *tex, int iw, int ih, struct nk_rect box, const DevStatus *st) {
    nk_fill_rect(u->cv, box, 14, C_CAMERA_BG);
    if (!tex || iw <= 0 || ih <= 0) {
        float cx = box.x + box.w / 2, cy = box.y + box.h / 2 - 30;
        ui_icon(u, IC_CAMERA, cx, cy, 56, nk_rgb(150, 166, 184));
        ui_text(u, F_BOLD, box.x, cy + 50, box.w, st->connected ? "Pulsa «Capturar foto»" : "Conecta la máquina para ver la mesa",
                nk_rgb(226, 232, 240), NK_TEXT_CENTERED);
        return;
    }
    float inset = 6;
    struct nk_rect b = nk_rect(box.x + inset, box.y + inset, box.w - 2 * inset, box.h - 2 * inset);
    float s = b.w / iw < b.h / ih ? b.w / iw : b.h / ih;
    float w = iw * s, h = ih * s;
    struct nk_rect r = nk_rect(b.x + (b.w - w) / 2, b.y + (b.h - h) / 2, w, h);
    struct nk_image img = nk_image_ptr(tex);
    nk_draw_image(u->cv, r, &img, nk_white);
}

// Solo capturas de pantalla: material simulado, para ver pantallas que lo exigen sin tocar la máquina.
static int g_fake_mat = 0;
static void inject_fake_mat(DevStatus *st) {
    if (!g_fake_mat) return;
    st->mat_state = 2;
    st->mat = (Material){1, 230.2, 154.7, 211.4, 149.4, 0.8, 230.2, 154.7, 202.4, 139.8, 31.0};
    snprintf(st->mat_msg, sizeof st->mat_msg, "Material simulado 211 x 149 mm");
}

static void screen_cameras(App *a, Ui *u, float ww, float wh, const DevStatus *st) {
    struct nk_context *ctx = u->ctx;
    float x0 = RAIL_W + PAD, y0 = HEAD_H + 28;
    float ch = wh - HEAD_H - FOOT_H - 56;
    float cw = 340;
    struct nk_rect IMG = nk_rect(x0, y0, ww - RAIL_W - 2 * PAD - cw - 24, ch);
    struct nk_rect CTL = nk_rect(IMG.x + IMG.w + 24, y0, cw, ch);

    if (!a->light_init && st->connected) {
        for (int i = 0; i < 4; i++) a->light_val[i] = st->light[i] < 0 ? 0 : st->light[i];
        a->light_init = 1;
    }
    if (!st->connected) a->light_init = 0;

    CamView *c = &a->cam[a->cam_sel];
    draw_image_fit(u, c->tex, c->w, c->h, IMG, st);
    if (a->live && st->connected) {
        char fb[80];
        snprintf(fb, sizeof fb, "Vídeo: %.0f fps (máx. de esta cámara)", dev_video_fps(a->dev));
        ui_text(u, F_SMALL, IMG.x + 12, IMG.y + IMG.h - 28, IMG.w - 24, fb, C_WHITE, NK_TEXT_LEFT);
    }

    panel(u, CTL);
    float x = CTL.x + 20, w = CTL.w - 40, y = CTL.y + 18;
    ui_text(u, F_BOLD, x, y, w, "¿Qué quieres ver?", C_INK, NK_TEXT_LEFT);
    y += 40;
    for (int k = 0; k < 3; k++) {
        int cam = CAM_ORDER[k];
        struct nk_rect r = nk_rect(x, y, w, 62);
        int sel = a->cam_sel == cam, hov = ui_hover(u, r);
        nk_fill_rect(u->cv, r, 10, sel ? C_BLUE : hov ? nk_rgb(240, 244, 248) : C_WHITE);
        nk_stroke_rect(u->cv, r, 10, 1.5f, sel ? C_BLUE_DEEP : C_LINE);
        ui_text(u, F_BOLD, r.x + 16, r.y + 8, r.w - 32, CAM_TITLE[cam], sel ? C_WHITE : C_INK, NK_TEXT_LEFT);
        ui_text(u, F_SMALL, r.x + 16, r.y + 35, r.w - 32, CAM_HELP[cam], sel ? nk_rgb(205, 222, 242) : C_MUTED, NK_TEXT_LEFT);
        if (ui_clicked(u, r) && a->cam_sel != cam) { a->cam_sel = cam; if (a->live) dev_set_live(a->dev, cam, 1); }
        y += 70;
    }
    y += 6;
    if (ui_button(u, nk_rect(x, y, w, 56), "Capturar foto", 1, st->connected)) dev_request_snap(a->dev, a->cam_sel);
    y += 66;
    int live = a->live;
    if (ui_toggle(u, nk_rect(x, y, w, 52), "Ver en vivo", &live) && st->connected) { a->live = live; dev_set_live(a->dev, a->cam_sel, live); }
    else if (!st->connected && live != a->live) { /* sin conexión no se activa */ }
    y += 64;

    ui_icon(u, IC_LIGHT, x + 11, y + 14, 22, C_INK);
    ui_text(u, F_BOLD, x + 32, y, w - 32, "Luces", C_INK, NK_TEXT_LEFT);
    y += 36;

    nk_layout_space_begin(ctx, NK_STATIC, wh, 8);
    for (int i = 0; i < 4; i++) {
        char t[48];
        snprintf(t, sizeof t, "%d %%", a->light_val[i]);
        ui_text(u, F_REG, x, y, w, LIGHT_LABEL[i], st->connected ? C_INK : C_MUTED, NK_TEXT_LEFT);
        ui_text(u, F_BOLD, x, y, w, t, C_INK, NK_TEXT_RIGHT);
        if (st->connected) {
            nk_layout_space_push(ctx, nk_rect(x - RAIL_W + 12, y + 26, w - 24, 26));
            int v = a->light_val[i];
            if (nk_slider_int(ctx, 0, &v, 100, 5) && v != a->light_val[i]) { a->light_val[i] = v; dev_set_light(a->dev, i, v); }
        }
        y += 56;
    }
    nk_layout_space_end(ctx);
}

// ---------------------------------------------------------------- fotograma
static void frame_ui(App *a, int ww, int wh) {
    struct nk_context *ctx = &a->nk.ctx;
    Ui u = {ctx, &a->nk, NULL};
    DevStatus st;
    dev_get_status(a->dev, &st);
    inject_fake_mat(&st);
    upload_new_images(a);
    if (a->fake) {
        st.connected = 1;
        a->design.step = 2;
        if (!strcmp(a->fake, "running")) { st.job_state = JS_RUNNING; st.job_est = 134; st.job_elapsed = 47; snprintf(st.state, sizeof st.state, "WorkPlay"); snprintf(st.job_msg, sizeof st.job_msg, "Grabando..."); }
        else if (!strcmp(a->fake, "done")) { st.job_state = JS_DONE; snprintf(st.job_msg, sizeof st.job_msg, "Terminado en 128 s"); }
        else if (!strcmp(a->fake, "failed")) { st.job_state = JS_FAILED; snprintf(st.job_msg, sizeof st.job_msg, "El material se ha movido desde que preparaste el trabajo (9 %% de cambio). Colócalo y vuelve a preparar."); }
        else { st.job_state = JS_READY; snprintf(st.job_msg, sizeof st.job_msg, "Trabajo listo en la máquina"); }
    }

    int flags = NK_WINDOW_NO_SCROLLBAR | NK_WINDOW_BACKGROUND;
    ctx->style.window.fixed_background = nk_style_item_color(C_BLUE);
    if (nk_begin(ctx, "rail", nk_rect(0, 0, RAIL_W, (float)wh), flags)) {
        u.cv = nk_window_get_canvas(ctx);
        draw_rail(a, &u, (float)wh, &st);
    }
    nk_end(ctx);

    ctx->style.window.fixed_background = nk_style_item_color(C_GROUND);
    if (nk_begin(ctx, "main", nk_rect(RAIL_W, 0, (float)ww - RAIL_W, (float)wh), flags)) {
        u.cv = nk_window_get_canvas(ctx);
        draw_header(a, &u, (float)ww);
        draw_footer(&u, (float)ww, (float)wh, &st);
        switch (a->tab) {
        case TAB_MACHINE: screen_machine(a, &u, (float)ww, (float)wh, &st); break;
        case TAB_CAMERAS: screen_cameras(a, &u, (float)ww, (float)wh, &st); break;
        case TAB_CONTROL: control_screen(&a->control, a->dev, &u, &st, RAIL_W, (float)ww, (float)wh, HEAD_H, FOOT_H, PAD); break;
        case TAB_TOOLS: tools_screen(&a->tools, a->dev, &u, &st, RAIL_W, (float)ww, (float)wh, HEAD_H, FOOT_H, PAD); break;
        default: design_screen(&a->design, a->dev, &u, &st, a->win, RAIL_W, (float)ww, (float)wh, HEAD_H, FOOT_H, PAD); break;
        }
    }
    nk_end(ctx);
}

static void save_screenshot(SDL_Renderer *ren, const char *path) {
    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    if (!s) { fprintf(stderr, "captura: %s\n", SDL_GetError()); return; }
    SDL_Surface *c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(s);
    if (c) {
        stbi_write_png(path, c->w, c->h, 4, c->pixels, c->pitch);
        SDL_DestroySurface(c);
        printf("captura: %s\n", path);
    }
}

static void font_path(char *out, size_t n, const char *file) {
    const char *env = getenv("XTOOL_ASSETS");
    const char *base = SDL_GetBasePath();
    if (env) snprintf(out, n, "%s/fonts/%s", env, file);
    else snprintf(out, n, "%s../assets/fonts/%s", base ? base : "./", file);
}

int main(int argc, char **argv) {
    const char *shot = NULL, *auto_ip = NULL, *svg = NULL;
    int do_detect = 0, step_arg = -1, auto_prepare = 0, prep_done = 0;
    const char *fake = NULL;
    int add_phases = 0, auto_start = 0, started = 0, stopped = 0, have_place = 0, have_pw = 0, have_sp = 0;
    double stop_after = -1, pl_x = 0, pl_y = 0, pl_w = 0, o_pw = 0, o_sp = 0;
    int start_live = -1, shot_frames = 90, start_tab = TAB_MACHINE, win_w = 1440, win_h = 880;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--screenshot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--live") && i + 1 < argc) start_live = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--add-phases") && i + 1 < argc) add_phases = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fake-material")) g_fake_mat = 1;
        else if (!strcmp(argv[i], "--auto-start")) auto_start = 1;
        else if (!strcmp(argv[i], "--stop-after") && i + 1 < argc) stop_after = atof(argv[++i]);
        else if (!strcmp(argv[i], "--place") && i + 3 < argc) { pl_x = atof(argv[++i]); pl_y = atof(argv[++i]); pl_w = atof(argv[++i]); have_place = 1; }
        else if (!strcmp(argv[i], "--power") && i + 1 < argc) { o_pw = atof(argv[++i]); have_pw = 1; }
        else if (!strcmp(argv[i], "--speed") && i + 1 < argc) { o_sp = atof(argv[++i]); have_sp = 1; }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) shot_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--connect") && i + 1 < argc) auto_ip = argv[++i];
        else if (!strcmp(argv[i], "--tab") && i + 1 < argc) start_tab = atoi(argv[++i]);
        else if ((!strcmp(argv[i], "--svg") || !strcmp(argv[i], "--img")) && i + 1 < argc) svg = argv[++i];
        else if (!strcmp(argv[i], "--detect")) do_detect = 1;
        else if (!strcmp(argv[i], "--step") && i + 1 < argc) step_arg = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--auto-prepare")) auto_prepare = 1;
        else if (!strcmp(argv[i], "--fake-job") && i + 1 < argc) fake = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 2 < argc) { win_w = atoi(argv[++i]); win_h = atoi(argv[++i]); }
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    SDL_Window *win = SDL_CreateWindow("xTool Studio", win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) { fprintf(stderr, "ventana: %s\n", SDL_GetError()); return 1; }
    SDL_SetWindowMinimumSize(win, 1100, 700);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    if (!ren) { fprintf(stderr, "renderer: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderVSync(ren, 1);

    static App app;
    app.ren = ren;
    app.win = win;
    app.fake = fake;
    design_defaults(&app.design);
    control_defaults(&app.control);
    tools_defaults(&app.tools);
    snprintf(app.ip, sizeof app.ip, "%s", USB_IP);
    app.ip_len = (int)strlen(app.ip);
    app.cam_sel = 1;
    app.tab = start_tab >= 0 && start_tab < TAB_COUNT ? start_tab : 0;

    char fr[512], fs[512], fb[512];
    font_path(fr, sizeof fr, "Overpass-Regular.ttf");
    font_path(fs, sizeof fs, "Overpass-SemiBold.ttf");
    font_path(fb, sizeof fb, "Overpass-Bold.ttf");
    const struct nk_sdl_fontspec specs[] = {
        {fr, 17.0f}, {fs, 17.0f}, {fb, 19.0f}, {fb, 30.0f}, {fr, 15.0f}, {fb, 24.0f},
    };
    nk_sdl_init(&app.nk, win, ren, specs, 6);
    ui_apply_style(&app.nk.ctx, &app.nk);
    app.dev = dev_create();
    app.design.ren = ren;
    if (svg) { char er[160]; if (design_load(&app.design, svg, er, sizeof er)) fprintf(stderr, "svg: %s\n", er); }
    if (auto_ip) { snprintf(app.ip, sizeof app.ip, "%s", auto_ip); app.ip_len = (int)strlen(app.ip); dev_connect(app.dev, auto_ip); }
    if (have_place) { app.design.follow_mat = 0; app.design.cx = pl_x; app.design.cy = pl_y; app.design.w = pl_w; }
    if (have_pw) app.design.power = o_pw;
    if (have_sp) app.design.speed = o_sp;
    if (start_live >= 0) { app.cam_sel = start_live; app.live = 1; dev_set_live(app.dev, start_live, 1); }

    int running = 1, frames = 0, snapped = 0;
    while (running) {
        SDL_Event e;
        nk_sdl_input_begin(&app.nk);
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) running = 0;
            nk_sdl_handle_event(&app.nk, &e);
        }
        nk_sdl_input_end(&app.nk);

        int pw, ph;
        SDL_GetWindowSize(win, &pw, &ph);
        frame_ui(&app, pw, ph);

        SDL_SetRenderDrawColor(ren, 233, 237, 241, 255);
        SDL_RenderClear(ren);
        nk_sdl_render(&app.nk);
        frames++;
        if (shot && frames == shot_frames) { save_screenshot(ren, shot); running = 0; }
        SDL_RenderPresent(ren);
        if (shot && do_detect && !snapped && app.tab == TAB_DESIGN) {
            DevStatus st0;
            dev_get_status(app.dev, &st0);
            if (st0.connected && frames > 20) {
                dev_detect_material(app.dev, 4.0);
                snapped = 1;
            }
        }
        if (shot && auto_prepare && !prep_done && frames > 30) {
            DevStatus st2;
            dev_get_status(app.dev, &st2);
            if (st2.connected) {
                app.tab = TAB_DESIGN;
                design_review(&app.design, &st2, NULL);
                app.design.step = 1;
                design_start_prepare(&app.design, app.dev, &st2);
                prep_done = 1;
            }
        }
        if (add_phases && frames == 60) {   // fases de prueba: la 1.ª marca, las demás cortan, sobre el material ya detectado
            DevStatus sp;
            dev_get_status(app.dev, &sp);
            inject_fake_mat(&sp);
            for (int k = 0; k < add_phases; k++) {
                if (k == 0) { if (!have_pw) app.design.power = 20; if (!have_sp) app.design.speed = 40; } else design_set_mode(&app.design, JOB_CUT);
                if (design_review(&app.design, &sp, NULL) == 0) phase_add(&app.design, &sp);
            }
            app.tab = TAB_DESIGN;
            app.design.step = 1;
        }
        if (shot && auto_start && !started) {
            DevStatus s3;
            dev_get_status(app.dev, &s3);
            if (s3.job_state == JS_READY) { dev_job_start(app.dev); started = 1; fprintf(stderr, "[prueba] Iniciar pulsado (frame %d)\n", frames); }
        }
        if (shot && stop_after >= 0 && started && !stopped) {
            DevStatus s4;
            dev_get_status(app.dev, &s4);
            if (s4.job_state == JS_RUNNING && s4.job_elapsed >= stop_after) { dev_job_cancel(app.dev); stopped = 1; fprintf(stderr, "[prueba] PARAR pulsado tras %.1f s\n", s4.job_elapsed); }
        }
        if (shot && step_arg >= 0 && frames == shot_frames - 5) {
            DevStatus st1;
            dev_get_status(app.dev, &st1);
            app.design.step = step_arg;
            if (step_arg == 1) design_review(&app.design, &st1, NULL);
        }
        if (shot && !snapped && app.tab == TAB_CAMERAS) {
            DevStatus st;
            dev_get_status(app.dev, &st);
            if (st.connected && frames > 20) { dev_request_snap(app.dev, app.cam_sel); snapped = 1; }
        }
    }
    dev_destroy(app.dev);
    paths_free(&app.design.src);
    free(app.design.gcode);
    nk_sdl_shutdown(&app.nk);
    for (int i = 0; i < DEV_CAMS; i++) if (app.cam[i].tex) SDL_DestroyTexture(app.cam[i].tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
