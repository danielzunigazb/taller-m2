// Pantalla Diseño: material -> dibujo -> ajustes -> revisar -> preparar -> grabar. Ver DESIGN.md.
#ifndef DESIGN_H
#define DESIGN_H

#include "../job.h"
#include "device.h"
#include "ui.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#define DS_PANEL_W 410.0f

#define DS_MAXPH 4
typedef struct {
    char label[120];
    char *gcode;
    double est, thickness;
    double mx, my, mang, mw;     // pose del material cuando se añadió la fase
} Phase;

typedef struct {
    Paths src;
    int has_svg;
    char name[96];
    double cx, cy, w, rot;       // colocación: centro y ancho (mm), giro (grados)
    int follow_mat;              // el dibujo sigue el centro del material detectado
    JobMode mode;
    double power, speed;
    int passes;
    int step;                    // 0 diseñar, 1 revisar, 2 grabar
    int stage;                   // 0 nada, 1 detectando, 2 preparando
    long long stage_t0;
    char msg[240];
    int msg_bad;
    int confirm;                 // casilla de seguridad antes de grabar
    uint32_t seen_mat_seq;
    double est;
    int dragging;
    // resultado de la revisión
    int chk_bed, chk_mat, chk_inmat, chk_lint;
    char lint_msg[160];
    char *gcode;                 // último G-code verificado (se envía al preparar)
    int gcode_lines;
    SDL_Texture *bg;             // foto rectificada de la mesa (vista cenital en mm)
    int show_bg;
    double thickness;            // grosor del material (mm)
    // imágenes (PNG/JPG): se tratan como un rectángulo y se graban por píxeles
    int has_img;
    char imgpath[700];
    double img_asp;              // alto / ancho
    int dither;                  // difuminado (fotos) en vez de umbral
    SDL_Renderer *ren;
    SDL_Texture *imgtex;         // vista previa de lo que se quemará
    double imgtex_w;             // ancho (mm) con el que se generó la vista previa
    int imgtex_dither;
    // lista de fases: cada una con sus ajustes; se verifica el material antes de preparar cada una
    Phase ph[DS_MAXPH];
    int nq, qcur, qrun;
} Design;

// ---------------------------------------------------------------- diálogo de archivos (asíncrono)
static SDL_AtomicInt g_file_flag;
static char g_file_path[700];

static void SDLCALL on_file_chosen(void *ud, const char *const *list, int filter) {
    (void)ud; (void)filter;
    if (list && list[0]) {
        snprintf(g_file_path, sizeof g_file_path, "%s", list[0]);
        SDL_SetAtomicInt(&g_file_flag, 1);
    }
}

static void design_open_dialog(SDL_Window *win) {
    static const SDL_DialogFileFilter filters[] = {{"Dibujos e imágenes", "svg;png;jpg;jpeg"}};
    SDL_ShowOpenFileDialog(on_file_chosen, NULL, win, filters, 1, NULL, 0);
}

// ---------------------------------------------------------------- lógica
static void design_defaults(Design *g) {
    memset(g, 0, sizeof *g);
    g->cx = 216; g->cy = 170; g->w = 60; g->rot = 0;
    g->mode = JOB_MARK; g->power = 20; g->speed = 40; g->passes = 1;
    g->follow_mat = 1;
    g->show_bg = 1;
    g->thickness = 3.0;
}

static void design_set_mode_img(Design *g) { g->mode = JOB_ENGRAVE; g->power = 30; g->speed = 40; g->passes = 1; }

static void design_set_mode(Design *g, JobMode m) {
    g->mode = m;
    if (m == JOB_MARK) { g->power = 20; g->speed = 40; g->passes = 1; }
    else if (m == JOB_ENGRAVE) { g->power = 35; g->speed = 30; g->passes = 1; }
    else { g->power = 100; g->speed = 5; g->passes = 2; }
}

static const char *mode_name(JobMode m) { return m == JOB_MARK ? "Marcar" : m == JOB_ENGRAVE ? "Grabar" : "Cortar"; }

static int path_is_image(const char *path) {
    const char *e = strrchr(path, '.');
    return e && (!strcasecmp(e, ".png") || !strcasecmp(e, ".jpg") || !strcasecmp(e, ".jpeg"));
}

// Rectángulo cerrado de proporción asp (alto/ancho) que representa la imagen en el lienzo.
static int rect_paths(Paths *out, double asp) {
    memset(out, 0, sizeof *out);
    out->p = calloc(1, sizeof(Poly));
    if (!out->p) return -1;
    out->n = 1;
    out->p[0].xy = malloc(10 * sizeof(float));
    if (!out->p[0].xy) { free(out->p); out->p = NULL; out->n = 0; return -1; }
    float v[10] = {0, 0, 100, 0, 100, (float)(100 * asp), 0, (float)(100 * asp), 0, 0};
    memcpy(out->p[0].xy, v, sizeof v);
    out->p[0].n = 5;
    out->p[0].closed = 1;
    return 0;
}

static int design_load(Design *g, const char *path, char *err, size_t en) {
    Paths p;
    int img = path_is_image(path);
    if (img) {
        Raster r;
        if (raster_from_image(path, 100, 0.5, RASTER_THRESHOLD, 128, 0, &r, err, en)) return -1;
        double asp = (double)r.h / r.w;
        raster_free(&r);
        if (rect_paths(&p, asp)) { snprintf(err, en, "sin memoria"); return -1; }
        g->img_asp = asp;
        snprintf(g->imgpath, sizeof g->imgpath, "%s", path);
        if (g->imgtex) { SDL_DestroyTexture(g->imgtex); g->imgtex = NULL; }
        g->imgtex_w = 0;
        g->rot = 0;
    } else if (svg_load(path, &p, err, en)) return -1;
    g->has_img = img;
    if (img) design_set_mode_img(g);
    paths_free(&g->src);
    g->src = p;
    g->has_svg = 1;
    const char *b = strrchr(path, '/');
    snprintf(g->name, sizeof g->name, "%s", b ? b + 1 : path);
    double x0, y0, x1, y1;
    paths_bbox(&g->src, &x0, &y0, &x1, &y1);
    g->w = img ? 60 : (x1 > 5 ? (x1 < 380 ? x1 : 380) : 60);
    g->rot = 0;
    g->step = 0;
    g->confirm = 0;
    g->msg[0] = 0;
    return 0;
}

static double design_aspect(const Design *g) {
    double x0, y0, x1, y1;
    paths_bbox(&g->src, &x0, &y0, &x1, &y1);
    return (x1 - x0) > 1e-6 ? (y1 - y0) / (x1 - x0) : 1;
}

static int design_place(const Design *g, Paths *out) { return paths_place(&g->src, out, g->cx, g->cy, g->w, g->rot); }

static int point_in_rot_rect(double px, double py, double cx, double cy, double w, double h, double ang, double tol) {
    double t = ang * M_PI / 180, c = cos(t), s = sin(t), dx = px - cx, dy = py - cy;
    double qx = dx * c + dy * s, qy = -dx * s + dy * c;
    return fabs(qx) <= w / 2 + tol && fabs(qy) <= h / 2 + tol;
}

static void design_fit_to_material(Design *g, const DevStatus *st) {
    if (!g->has_svg || st->mat_state != 2) return;
    // el dibujo debe caber en el rectángulo limpio del material, con el mismo giro
    double asp = design_aspect(g), a = (g->rot - st->mat.angle) * M_PI / 180;
    double ca = fabs(cos(a)), sa = fabs(sin(a));
    // alto/ancho del contorno girado en función de w: bw = w*(ca + asp*sa), bh = w*(sa + asp*ca)
    double kw = ca + asp * sa, kh = sa + asp * ca;
    double w1 = st->mat.rw / kw, w2 = st->mat.rh / kh;
    g->w = floor((w1 < w2 ? w1 : w2) * 10) / 10;
    if (g->w < 2) g->w = 2;
    g->cx = st->mat.rx; g->cy = st->mat.ry;
}

// Construye y verifica el G-code con la colocación actual. 0 = OK; deja los resultados de la revisión en g.
static int design_review(Design *g, const DevStatus *st, double *bbox_out) {
    g->chk_bed = g->chk_mat = g->chk_inmat = g->chk_lint = 0;
    g->lint_msg[0] = 0;
    free(g->gcode);
    g->gcode = NULL;
    if (!g->has_svg) { snprintf(g->lint_msg, sizeof g->lint_msg, "Abre un dibujo primero."); return -1; }
    Paths pl;
    if (design_place(g, &pl)) { snprintf(g->lint_msg, sizeof g->lint_msg, "Sin memoria."); return -1; }
    double x0, y0, x1, y1;
    paths_bbox(&pl, &x0, &y0, &x1, &y1);
    if (bbox_out) { bbox_out[0] = x0; bbox_out[1] = y0; bbox_out[2] = x1; bbox_out[3] = y1; }
    g->chk_bed = x0 >= 0 && y0 >= 0 && x1 <= BED_W && y1 <= BED_H;
    g->chk_mat = st->mat_state == 2;
    g->chk_inmat = 0;
    if (g->chk_mat) {
        g->chk_inmat = 1;
        for (int i = 0; i < pl.n && g->chk_inmat; i++)
            for (int j = 0; j < pl.p[i].n; j++)
                if (!point_in_rot_rect(pl.p[i].xy[2 * j], pl.p[i].xy[2 * j + 1], st->mat.cx, st->mat.cy, st->mat.w, st->mat.h, st->mat.angle, 1.0)) { g->chk_inmat = 0; break; }
    }
    if (!g->chk_bed) { snprintf(g->lint_msg, sizeof g->lint_msg, "El dibujo se sale de la mesa."); paths_free(&pl); return -1; }
    JobParams jp = {g->has_img ? JOB_ENGRAVE : g->mode, g->power, g->speed, g->passes, g->thickness};
    char err[160] = "";
    double est = 0;
    char *gc = NULL;
    if (g->has_img) {
        if (g->mode == JOB_CUT) { snprintf(g->lint_msg, sizeof g->lint_msg, "Una imagen solo se puede marcar o grabar, no cortar."); paths_free(&pl); return -1; }
        if (fabs(g->rot) > 0.01) { snprintf(g->lint_msg, sizeof g->lint_msg, "Las imágenes no se pueden girar."); paths_free(&pl); return -1; }
        Raster r;
        if (raster_from_image(g->imgpath, x1 - x0, 0.1, g->dither ? RASTER_DITHER : RASTER_THRESHOLD, 128, 0, &r, err, sizeof err)) {
            snprintf(g->lint_msg, sizeof g->lint_msg, "%s", err); paths_free(&pl); return -1;
        }
        gc = gcode_build_raster(&r, x0, y0, 0.1, &jp, &est, err, sizeof err);
        raster_free(&r);
    } else gc = gcode_build(&pl, &jp, &est, err, sizeof err);
    if (!gc) { snprintf(g->lint_msg, sizeof g->lint_msg, "%s", err); paths_free(&pl); return -1; }
    double box[4] = {x0 - 1.5, y0 - 1.5, x1 + 1.5, y1 + 1.5};
    double S = g->power * 10, F = g->speed * 60;
    if (gcode_lint(gc, box, S + 0.5, F - 0.5, F + 0.5, err, sizeof err) != 0) {
        snprintf(g->lint_msg, sizeof g->lint_msg, "Verificador de seguridad: %s", err);
        free(gc); paths_free(&pl);
        return -1;
    }
    g->chk_lint = 1;
    g->gcode = gc;
    g->est = est;
    int lines = 0;
    for (const char *q = gc; *q; q++) if (*q == '\n') lines++;
    g->gcode_lines = lines;
    paths_free(&pl);
    return 0;
}

// ---------------------------------------------------------------- dibujo
static void d_panel(Ui *u, struct nk_rect r) {
    nk_fill_rect(u->cv, r, 14, C_WHITE);
    nk_stroke_rect(u->cv, r, 14, 1.5f, C_LINE);
}

static void d_section(Ui *u, float x, float y, float w, const char *t) {
    ui_text(u, F_SEMI, x, y, w, t, C_BLUE, NK_TEXT_LEFT);
    nk_stroke_line(u->cv, x, y + 26, x + w, y + 26, 2.0f, C_BLUE);
}

static int d_stepper(Ui *u, float x, float y, float w, const char *label, const char *value, int *delta_out) {
    // [ - ]  valor  [ + ]
    ui_text(u, F_REG, x, y + 7, w * 0.42f, label, C_INK, NK_TEXT_LEFT);
    float bw = 40, vx = x + w * 0.42f;
    *delta_out = 0;
    if (ui_button(u, nk_rect(vx, y, bw, 36), "-", 0, 1)) *delta_out = -1;
    ui_text(u, F_BOLD, vx + bw, y + 7, w * 0.58f - 2 * bw, value, C_INK, NK_TEXT_CENTERED);
    if (ui_button(u, nk_rect(x + w - bw, y, bw, 36), "+", 0, 1)) *delta_out = 1;
    return *delta_out != 0;
}

static struct nk_vec2 d_map(struct nk_rect bed, double s, double x, double y) {
    return nk_vec2((float)(bed.x + x * s), (float)(bed.y + y * s));
}

// Vista previa de lo que se quemará (negro) como textura, a como mucho 800 px de ancho.
static void design_update_imgtex(Design *g) {
    if (!g->has_img || !g->ren) return;
    if (g->imgtex && fabs(g->imgtex_w - g->w) < 0.5 && g->imgtex_dither == g->dither) return;
    double pitch = g->w / 800.0;
    if (pitch < 0.1) pitch = 0.1;
    Raster r;
    char err[120];
    if (raster_from_image(g->imgpath, g->w, pitch, g->dither ? RASTER_DITHER : RASTER_THRESHOLD, 128, 0, &r, err, sizeof err)) return;
    uint8_t *px = malloc((size_t)r.w * r.h * 4);
    if (px) {
        for (int i = 0; i < r.w * r.h; i++) { px[4 * i] = 40; px[4 * i + 1] = 20; px[4 * i + 2] = 0; px[4 * i + 3] = r.m[i] ? 230 : 0; }
        if (g->imgtex) SDL_DestroyTexture(g->imgtex);
        g->imgtex = SDL_CreateTexture(g->ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, r.w, r.h);
        if (g->imgtex) {
            SDL_SetTextureBlendMode(g->imgtex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(g->imgtex, SDL_SCALEMODE_LINEAR);
            SDL_UpdateTexture(g->imgtex, NULL, px, r.w * 4);
        }
        g->imgtex_w = g->w;
        g->imgtex_dither = g->dither;
        free(px);
    }
    raster_free(&r);
}

static void draw_canvas(Design *g, Ui *u, const DevStatus *st, struct nk_rect area, float win_x0) {
    (void)win_x0;
    struct nk_context *ctx = u->ctx;
    double s = fmin(area.w / BED_W, area.h / BED_H);
    struct nk_rect bed = nk_rect(area.x + (area.w - (float)(BED_W * s)) / 2, area.y + (area.h - (float)(BED_H * s)) / 2, (float)(BED_W * s), (float)(BED_H * s));
    nk_fill_rect(u->cv, area, 14, nk_rgb(214, 221, 229));
    nk_fill_rect(u->cv, bed, 4, C_WHITE);
    int photo = g->bg && g->show_bg;
    if (photo) { struct nk_image im = nk_image_ptr(g->bg); nk_draw_image(u->cv, bed, &im, nk_white); }
    if (!photo) for (int mm = 50; mm < BED_W; mm += 50) nk_stroke_line(u->cv, (float)(bed.x + mm * s), bed.y, (float)(bed.x + mm * s), bed.y + bed.h, 1.0f, nk_rgb(231, 236, 241));
    if (!photo) for (int mm = 50; mm < BED_H; mm += 50) nk_stroke_line(u->cv, bed.x, (float)(bed.y + mm * s), bed.x + bed.w, (float)(bed.y + mm * s), 1.0f, nk_rgb(231, 236, 241));
    nk_stroke_rect(u->cv, bed, 4, 2.0f, C_GRAY_SIGN);
    ui_text(u, F_SMALL, bed.x + 6, bed.y + bed.h + 4, 260, "Mesa de la máquina  432 x 339 mm", C_MUTED, NK_TEXT_LEFT);
    if (g->bg) {
        struct nk_rect tb = nk_rect(bed.x + bed.w - 190, bed.y + bed.h + 2, 190, 26);
        int on = g->show_bg;
        ui_toggle(u, tb, "Foto de la mesa", &on);
        g->show_bg = on;
    }

    // material detectado
    if (st->mat_state == 2) {
        double t = st->mat.angle * M_PI / 180, c = cos(t), sn = sin(t), hw = st->mat.w / 2, hh = st->mat.h / 2;
        struct nk_vec2 pts[4];
        double cs[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        float poly[8];
        for (int i = 0; i < 4; i++) {
            double x = st->mat.cx + cs[i][0] * c - cs[i][1] * sn, y = st->mat.cy + cs[i][0] * sn + cs[i][1] * c;
            pts[i] = d_map(bed, s, x, y);
            poly[2 * i] = pts[i].x; poly[2 * i + 1] = pts[i].y;
        }
        if (!photo) nk_fill_polygon(u->cv, poly, 4, nk_rgb(232, 217, 190));
        nk_stroke_polygon(u->cv, poly, 4, 3.0f, photo ? nk_rgb(255, 210, 0) : nk_rgb(160, 130, 90));
        ui_text(u, F_SMALL, pts[0].x + 6, pts[0].y + 4, 260, "Material detectado", photo ? nk_rgb(255, 255, 255) : nk_rgb(110, 85, 50), NK_TEXT_LEFT);
    }

    // dibujo
    Paths pl;
    struct nk_rect dbox = nk_rect(0, 0, 0, 0);
    if (g->has_svg && design_place(g, &pl) == 0) {
        double x0, y0, x1, y1;
        paths_bbox(&pl, &x0, &y0, &x1, &y1);
        dbox = nk_rect((float)(bed.x + x0 * s), (float)(bed.y + y0 * s), (float)((x1 - x0) * s), (float)((y1 - y0) * s));
        if (g->has_img) {
            design_update_imgtex(g);
            if (g->imgtex) { struct nk_image im = nk_image_ptr(g->imgtex); nk_draw_image(u->cv, dbox, &im, nk_white); }
        }
        struct nk_color col = g->mode == JOB_CUT ? C_RED : C_BLUE;
        static float buf[4096];
        for (int i = 0; i < pl.n; i++) {
            int n = pl.p[i].n, k = 0;
            for (int j = 0; j < n && k < 2048; j++) {
                struct nk_vec2 p = d_map(bed, s, pl.p[i].xy[2 * j], pl.p[i].xy[2 * j + 1]);
                buf[2 * k] = p.x; buf[2 * k + 1] = p.y; k++;
            }
            if (k >= 2) nk_stroke_polyline(u->cv, buf, k, g->mode == JOB_CUT ? 2.0f : 1.4f, col);
        }
        paths_free(&pl);
        nk_stroke_rect(u->cv, dbox, 0, 1.0f, nk_rgba(14, 76, 146, 90));
    } else if (!g->has_svg) {
        ui_text(u, F_BOLD, area.x, area.y + area.h / 2 - 24, area.w, "Abre un dibujo para verlo sobre la mesa", C_MUTED, NK_TEXT_CENTERED);
        ui_text(u, F_REG, area.x, area.y + area.h / 2 + 8, area.w, "Aceptamos SVG (contornos) e imágenes PNG o JPG.", C_MUTED, NK_TEXT_CENTERED);
    }

    // arrastrar el dibujo con el ratón
    struct nk_input *in = &ctx->input;
    if (g->has_svg && g->step == 0) {
        if (nk_input_is_mouse_pressed(in, NK_BUTTON_LEFT) && dbox.w > 0 &&
            nk_input_is_mouse_hovering_rect(in, dbox)) g->dragging = 1;
        if (g->dragging && nk_input_is_mouse_down(in, NK_BUTTON_LEFT)) {
            g->cx += in->mouse.delta.x / s;
            g->cy += in->mouse.delta.y / s;
            g->follow_mat = 0;
        } else g->dragging = 0;
    }
}

// ---------------------------------------------------------------- panel derecho
static void step_diseno(Design *g, Dev *dev, Ui *u, const DevStatus *st, SDL_Window *win, struct nk_rect P, float ox) {
    struct nk_context *ctx = u->ctx;
    float x = P.x + 22, w = P.w - 44, y = P.y + 14;

    d_section(u, x, y, w, "Material");
    y += 32;
    if (ui_button(u, nk_rect(x, y, 170, 38), st->mat_state == 1 ? "Buscando..." : "Buscar material", 0, st->connected && st->mat_state != 1)) {
        g->seen_mat_seq = st->mat_seq;
        dev_detect_material(dev, 4.0);
    }
    const char *mm = st->mat_state == 0 ? "Pulsa para ver el material en la mesa" : st->mat_msg;
    ui_text_fit(u, F_SMALL, x + 182, y + 10, w - 182, mm, st->mat_state == 3 ? C_RED : C_MUTED);
    y += 46;
    if (st->mat_state == 2) {
        int f = g->follow_mat;
        if (ui_toggle(u, nk_rect(x, y, w, 36), "Centrar el dibujo en el material", &f)) {
            g->follow_mat = f;
            if (f) { g->cx = st->mat.rx; g->cy = st->mat.ry; }
        }
        y += 42;
    } else y += 4;
    y += 6;

    d_section(u, x, y, w, "Dibujo");
    y += 32;
    if (ui_button(u, nk_rect(x, y, 170, 38), "Abrir dibujo", 0, 1)) design_open_dialog(win);
    ui_text_fit(u, F_SMALL, x + 182, y + 10, w - 182, g->has_svg ? g->name : "Ningún dibujo abierto", C_MUTED);
    y += 46;
    char b[96];
    double asp = g->has_svg ? design_aspect(g) : 1;
    snprintf(b, sizeof b, "Tamaño: %.1f x %.1f mm", g->w, g->w * asp);
    ui_text(u, F_REG, x, y, w, b, g->has_svg ? C_INK : C_MUTED, NK_TEXT_LEFT);
    y += 22;
    float sy_size = y; y += 30;
    float sy_rot = y + 22;
    if (g->has_img) {
        int dz = g->dither;
        if (ui_toggle(u, nk_rect(x, y - 2, w, 36), "Difuminado (para fotos)", &dz)) g->dither = dz;
    } else {
        snprintf(b, sizeof b, "Giro: %.0f grados", g->rot);
        ui_text(u, F_REG, x, y, w, b, g->has_svg ? C_INK : C_MUTED, NK_TEXT_LEFT);
    }
    y += 22 + 30;
    float bw2 = (w - 10) / 2;
    if (ui_button(u, nk_rect(x, y, bw2, 36), "Centrar en la mesa", 0, g->has_svg)) { g->cx = 216; g->cy = 170; g->follow_mat = 0; }
    if (ui_button(u, nk_rect(x + bw2 + 10, y, bw2, 36), "Ajustar al material", 0, g->has_svg && st->mat_state == 2)) design_fit_to_material(g, st);
    y += 44;

    d_section(u, x, y, w, "Qué hacer");
    y += 32;
    static const char *tn[3] = {"Marcar", "Grabar", "Cortar"};
    float tw = (w - 16) / 3;
    for (int i = 0; i < 3; i++) {
        struct nk_rect r = nk_rect(x + i * (tw + 8), y, tw, 38);
        int sel = (int)g->mode == i, hov = ui_hover(u, r);
        nk_fill_rect(u->cv, r, 8, sel ? (i == 2 ? C_RED : C_BLUE) : hov ? nk_rgb(240, 244, 248) : C_WHITE);
        nk_stroke_rect(u->cv, r, 8, 1.5f, sel ? C_BLUE_DEEP : C_LINE);
        ui_text(u, F_BOLD, r.x, r.y + 8, r.w, tn[i], sel ? C_WHITE : C_INK, NK_TEXT_CENTERED);
        if (ui_clicked(u, r) && (int)g->mode != i) design_set_mode(g, (JobMode)i);
    }
    y += 42;
    ui_text(u, F_SMALL, x, y, w, g->mode == JOB_MARK ? "Marca la superficie, sin cortar." : g->mode == JOB_ENGRAVE ? "Oscurece la superficie." : "Atraviesa el material. Vigila la máquina.", C_MUTED, NK_TEXT_LEFT);
    y += 22;
    snprintf(b, sizeof b, "Potencia: %.0f %%", g->power);
    ui_text(u, F_REG, x, y, w, b, C_INK, NK_TEXT_LEFT);
    y += 22;
    float sy_pow = y; y += 30;
    snprintf(b, sizeof b, "Velocidad: %.0f mm/s", g->speed);
    ui_text(u, F_REG, x, y, w, b, C_INK, NK_TEXT_LEFT);
    y += 22;
    float sy_spd = y; y += 30;
    snprintf(b, sizeof b, "%d", g->passes);
    int dl;
    if (d_stepper(u, x, y, w, "Pasadas", b, &dl)) { g->passes += dl; if (g->passes < 1) g->passes = 1; if (g->passes > 6) g->passes = 6; }
    y += 42;
    snprintf(b, sizeof b, "%.1f mm", g->thickness);
    if (d_stepper(u, x, y, w, "Grosor", b, &dl)) { g->thickness += dl * 0.5; if (g->thickness < 0.5) g->thickness = 0.5; if (g->thickness > 10) g->thickness = 10; }

    // sliders reales de Nuklear (coordenadas de la ventana)
    float sx = x - ox + 12, sw = w - 24;
    if (g->has_svg) {
        float size = (float)g->w, rot = (float)g->rot;
        nk_layout_space_push(ctx, nk_rect(sx, sy_size, sw, 26));
        if (nk_slider_float(ctx, 2.0f, &size, 400.0f, 0.5f)) g->w = size;
        if (!g->has_img) {
            nk_layout_space_push(ctx, nk_rect(sx, sy_rot, sw, 26));
            if (nk_slider_float(ctx, -180.0f, &rot, 180.0f, 1.0f)) g->rot = rot;
        }
    }
    float pw = (float)g->power, sp = (float)g->speed;
    nk_layout_space_push(ctx, nk_rect(sx, sy_pow, sw, 26));
    if (nk_slider_float(ctx, 1.0f, &pw, (float)job_max_power(g->mode), 1.0f)) g->power = pw;
    nk_layout_space_push(ctx, nk_rect(sx, sy_spd, sw, 26));
    if (nk_slider_float(ctx, (float)job_min_speed(g->mode), &sp, 100.0f, 1.0f)) g->speed = sp;
    if (g->power > job_max_power(g->mode)) g->power = job_max_power(g->mode);
    if (g->speed < job_min_speed(g->mode)) g->speed = job_min_speed(g->mode);

    // continuar
    if (ui_button(u, nk_rect(x, P.y + P.h - 66, w, 50), "Revisar", 1, g->has_svg)) {
        design_review(g, st, NULL);
        g->step = 1;
        g->msg[0] = 0;
    }
}

static void check_row(Ui *u, float x, float y, float w, int state, const char *t, const char *detail) {
    // state: 1 ok, 0 aviso/error, 2 neutral
    struct nk_color c = state == 1 ? C_GREEN : state == 0 ? C_RED : C_GRAY_SIGN;
    nk_fill_circle(u->cv, nk_rect(x, y + 3, 28, 28), c);
    ui_icon(u, state == 1 ? IC_CHECK : IC_WARN, x + 14, y + 17, 15, C_WHITE);
    ui_text(u, F_BOLD, x + 40, y, w - 40, t, C_INK, NK_TEXT_LEFT);
    ui_text_fit(u, F_SMALL, x + 40, y + 24, w - 40, detail, C_MUTED);
}

static void design_start_prepare(Design *g, Dev *dev, const DevStatus *st) {
    g->stage = 1;
    g->stage_t0 = SDL_GetTicks();
    g->seen_mat_seq = st->mat_seq;
    g->msg_bad = 0;
    snprintf(g->msg, sizeof g->msg, "Mirando dónde está el material...");
    dev_detect_material(dev, 4.0);
}

static void phase_remove(Design *g, int i) {
    if (i < 0 || i >= g->nq) return;
    free(g->ph[i].gcode);
    for (int k = i; k + 1 < g->nq; k++) g->ph[k] = g->ph[k + 1];
    memset(&g->ph[--g->nq], 0, sizeof(Phase));
}

static void queue_clear(Design *g) { while (g->nq) phase_remove(g, 0); g->qrun = 0; g->qcur = 0; }

static int phase_add(Design *g, const DevStatus *st) {
    if (g->nq >= DS_MAXPH || !g->gcode || st->mat_state != 2) return -1;
    Phase *p = &g->ph[g->nq];
    p->gcode = strdup(g->gcode);
    if (!p->gcode) return -1;
    p->est = g->est; p->thickness = g->thickness;
    p->mx = st->mat.cx; p->my = st->mat.cy; p->mang = st->mat.angle; p->mw = st->mat.w;
    char nm[100];
    snprintf(nm, sizeof nm, "%s", g->name);
    if (strlen(nm) > 24) { nm[22] = '.'; nm[23] = '.'; nm[24] = 0; }
    snprintf(p->label, sizeof p->label, "%s %s %.0f %% %.0f mm/s x%d", mode_name(g->mode), nm, g->power, g->speed, g->passes);
    g->nq++;
    return 0;
}

static void step_revisar(Design *g, Dev *dev, Ui *u, const DevStatus *st, struct nk_rect P) {
    float x = P.x + 22, w = P.w - 44, y = P.y + 16;
    d_section(u, x, y, w, "Revisa antes de preparar");
    y += 40;
    char b[160];
    snprintf(b, sizeof b, "%s  %.0f %%  %.0f mm/s  %d pasada%s", mode_name(g->mode), g->power, g->speed, g->passes, g->passes == 1 ? "" : "s");
    (void)0;
    ui_text(u, F_HUGE, x, y, w, b, g->mode == JOB_CUT ? C_RED : C_INK, NK_TEXT_LEFT);
    y += 40;
    snprintf(b, sizeof b, "Tiempo estimado: %d min %02d s", (int)g->est / 60, (int)g->est % 60);
    ui_text(u, F_REG, x, y, w, g->chk_lint ? b : "Tiempo estimado: -", C_MUTED, NK_TEXT_LEFT);
    y += 40;
    check_row(u, x, y, w, g->chk_bed, "Dibujo dentro de la mesa", g->chk_bed ? "Cabe en el área de la máquina" : "Muévelo o hazlo más pequeño");
    y += 56;
    check_row(u, x, y, w, g->chk_mat ? 1 : 2, "Material detectado", g->chk_mat ? st->mat_msg : "Se buscará de nuevo al preparar");
    y += 56;
    check_row(u, x, y, w, g->chk_mat ? (g->chk_inmat ? 1 : 0) : 2, "Dibujo dentro del material",
              !g->chk_mat ? "Se comprobará al preparar" : g->chk_inmat ? "Todo el dibujo cae sobre el material" : "Parte del dibujo cae fuera: no se grabará");
    y += 56;
    check_row(u, x, y, w, g->chk_lint, "Verificación de seguridad", g->chk_lint ? "Trazos dentro de la zona, potencia y velocidad en rango" : g->lint_msg);
    y += 60;

    // lista de fases
    if (g->nq) {
        ui_text(u, F_BOLD, x, y - 4, w, "Fases a ejecutar", C_BLUE, NK_TEXT_LEFT);
        y += 26;
        for (int i = 0; i < g->nq; i++) {
            char lb[140];
            snprintf(lb, sizeof lb, "%d. %s", i + 1, g->ph[i].label);
            ui_text_fit(u, F_SMALL, x, y + 6, w - 80, lb, C_INK);
            if (ui_button(u, nk_rect(x + w - 70, y, 70, 30), "Quitar", 0, !g->stage)) { phase_remove(g, i); break; }
            y += 34;
        }
    }
    if (g->msg[0]) {
        float my = P.y + P.h - 190;
        nk_fill_rect(u->cv, nk_rect(x, my, w, 56), 8, g->msg_bad ? nk_rgb(253, 232, 232) : nk_rgb(255, 246, 214));
        ui_text_fit(u, F_SMALL, x + 12, my + 8, w - 24, g->msg, g->msg_bad ? C_RED : C_INK);
        ui_text_fit(u, F_SMALL, x + 12, my + 30, w - 24, g->stage ? "Un momento..." : "", C_MUTED);
    }
    int can_add = g->chk_lint && g->chk_bed && g->chk_mat && g->chk_inmat && g->nq < DS_MAXPH && !g->stage;
    if (ui_button(u, nk_rect(x, P.y + P.h - 126, w, 44), g->chk_mat ? "Añadir a la lista de fases" : "Añadir a la lista (busca el material antes)", 0, can_add)) {
        if (phase_add(g, st) == 0) { g->msg[0] = 0; g->step = 0; }
    }

    float bw = (w - 10) / 2;
    if (ui_button(u, nk_rect(x, P.y + P.h - 66, bw - 20, 50), "Atrás", 0, !g->stage)) { g->step = 0; g->msg[0] = 0; }
    int ok = (g->nq > 0 || (g->chk_lint && g->chk_bed)) && st->connected && !g->stage;
    char pl[48];
    if (g->nq > 0) snprintf(pl, sizeof pl, "Preparar fase 1 de %d", g->nq);
    else snprintf(pl, sizeof pl, "Preparar la máquina");
    if (ui_button(u, nk_rect(x + bw - 10, P.y + P.h - 66, bw + 10, 50), g->stage ? "Preparando..." : pl, 1, ok)) {
        g->qrun = g->nq > 0;
        g->qcur = 0;
        design_start_prepare(g, dev, st);
    }
}

static void step_grabar(Design *g, Dev *dev, Ui *u, const DevStatus *st, struct nk_rect P) {
    float x = P.x + 22, w = P.w - 44, y = P.y + 16;
    char b[160];
    if (st->job_state == JS_READY || st->job_state == JS_PREPARING) {
        d_section(u, x, y, w, "Todo listo en la máquina");
        y += 44;
        if (g->qrun && g->qcur < g->nq) {
            snprintf(b, sizeof b, "Fase %d de %d", g->qcur + 1, g->nq);
            ui_text(u, F_HUGE, x, y, w, b, C_INK, NK_TEXT_LEFT);
            y += 34;
            ui_text_fit(u, F_SMALL, x, y, w, g->ph[g->qcur].label, C_MUTED);
            y += 6;
        } else {
            snprintf(b, sizeof b, "%s  %.0f %%  %.0f mm/s  %d pasada%s", mode_name(g->mode), g->power, g->speed, g->passes, g->passes == 1 ? "" : "s");
            ui_text(u, F_HUGE, x, y, w, b, g->mode == JOB_CUT ? C_RED : C_INK, NK_TEXT_LEFT);
        }
        y += 40;
        ui_text(u, F_REG, x, y, w, "Antes de empezar:", C_MUTED, NK_TEXT_LEFT);
        y += 28;
        ui_text(u, F_REG, x, y, w, "1. La tapa está cerrada.", C_INK, NK_TEXT_LEFT); y += 26;
        ui_text(u, F_REG, x, y, w, "2. El material no se ha movido.", C_INK, NK_TEXT_LEFT); y += 26;
        ui_text(u, F_REG, x, y, w, "3. Estás delante de la máquina.", C_INK, NK_TEXT_LEFT); y += 26;
        ui_text(u, F_REG, x, y, w, "Si algo va mal, abre la tapa o pulsa PARAR.", C_RED, NK_TEXT_LEFT); y += 40;
        int c = g->confirm;
        ui_toggle(u, nk_rect(x, y, w, 46), "Lo he comprobado", &c);
        g->confirm = c;
        y += 60;
        if (st->job_msg[0]) ui_text_fit(u, F_SMALL, x, y, w, st->job_msg, C_MUTED);
        if (ui_button(u, nk_rect(x, P.y + P.h - 116, w, 56), "Iniciar", 1, g->confirm && st->job_state == JS_READY && st->connected)) { dev_job_start(dev); g->confirm = 0; }
        if (ui_button(u, nk_rect(x, P.y + P.h - 56, w, 42), "Atrás (descartar)", 0, st->job_state == JS_READY)) { dev_job_cancel(dev); g->step = 1; g->confirm = 0; }
    } else if (st->job_state == JS_RUNNING) {
        d_section(u, x, y, w, "Grabando");
        y += 50;
        double frac = st->job_est > 1 ? st->job_elapsed / st->job_est : 0;
        if (frac > 0.99) frac = 0.99;
        nk_fill_rect(u->cv, nk_rect(x, y, w, 26), 13, nk_rgb(214, 221, 229));
        nk_fill_rect(u->cv, nk_rect(x, y, (float)(w * frac), 26), 13, C_BLUE);
        y += 40;
        snprintf(b, sizeof b, "Han pasado %d min %02d s de unos %d min %02d s", (int)st->job_elapsed / 60, (int)st->job_elapsed % 60, (int)st->job_est / 60, (int)st->job_est % 60);
        ui_text(u, F_REG, x, y, w, b, C_MUTED, NK_TEXT_LEFT);
        y += 40;
        ui_text(u, F_REG, x, y, w, "No abras la tapa salvo para parar.", C_MUTED, NK_TEXT_LEFT);
        struct nk_rect r = nk_rect(x, P.y + P.h - 110, w, 92);
        int hov = ui_hover(u, r);
        nk_fill_rect(u->cv, r, 12, hov ? nk_rgb(232, 52, 62) : C_RED);
        ui_text(u, F_TITLE, r.x, r.y + 24, r.w, "PARAR", C_WHITE, NK_TEXT_CENTERED);
        if (ui_clicked(u, r)) dev_job_cancel(dev);
    } else if (st->job_state == JS_DONE) {
        d_section(u, x, y, w, "Terminado");
        y += 50;
        nk_fill_circle(u->cv, nk_rect(x + w / 2 - 36, y, 72, 72), C_GREEN);
        ui_icon(u, IC_CHECK, x + w / 2, y + 36, 36, C_WHITE);
        y += 92;
        ui_text(u, F_HUGE, x, y, w, "Trabajo completado", C_INK, NK_TEXT_CENTERED);
        y += 36;
        ui_text_fit(u, F_REG, x, y, w, st->job_msg, C_MUTED);
        y += 40;
        ui_text(u, F_REG, x, y, w, "Abre la tapa con cuidado: puede haber humo.", C_MUTED, NK_TEXT_LEFT);
        if (g->qrun && g->qcur + 1 < g->nq) {
            char nb[80];
            snprintf(nb, sizeof nb, "Siguiente: fase %d de %d", g->qcur + 2, g->nq);
            ui_text_fit(u, F_SMALL, x, P.y + P.h - 96, w, g->ph[g->qcur + 1].label, C_MUTED);
            if (ui_button(u, nk_rect(x, P.y + P.h - 66, w, 50), nb, 1, st->connected)) {
                g->qcur++;
                dev_job_clear(dev);
                g->step = 1; g->confirm = 0;
                design_start_prepare(g, dev, st);   // vuelve a buscar el material antes de preparar
            }
        } else if (ui_button(u, nk_rect(x, P.y + P.h - 66, w, 50), "Empezar otro", 1, 1)) { dev_job_clear(dev); queue_clear(g); g->step = 0; g->stage = 0; g->confirm = 0; }
    } else {
        d_section(u, x, y, w, "No hay trabajo preparado");
        y += 46;
        ui_text_fit(u, F_REG, x, y, w, st->job_msg[0] ? st->job_msg : "Vuelve a Revisar y prepara el trabajo.", st->job_state == JS_FAILED ? C_RED : C_MUTED);
        if (ui_button(u, nk_rect(x, P.y + P.h - 66, w, 50), "Volver a revisar", 1, 1)) { dev_job_clear(dev); g->step = 1; g->stage = 0; }
    }
}

// ---------------------------------------------------------------- avance del flujo de preparación
static void design_tick(Design *g, Dev *dev, const DevStatus *st) {
    // archivo elegido en el diálogo
    if (SDL_GetAtomicInt(&g_file_flag)) {
        SDL_SetAtomicInt(&g_file_flag, 0);
        char err[160];
        if (design_load(g, g_file_path, err, sizeof err) != 0) { snprintf(g->msg, sizeof g->msg, "%s", err); g->msg_bad = 1; }
        else if (st->mat_state == 2 && g->follow_mat) { g->cx = st->mat.rx; g->cy = st->mat.ry; }
    }
    if (g->follow_mat && st->mat_state == 2 && g->step == 0 && !g->dragging) { g->cx = st->mat.rx; g->cy = st->mat.ry; }

    if (g->stage == 1) {
        if (SDL_GetTicks() - g->stage_t0 > 60000) { g->stage = 0; g->msg_bad = 1; snprintf(g->msg, sizeof g->msg, "La búsqueda del material tardó demasiado. Inténtalo de nuevo."); }
        else if (st->mat_seq != g->seen_mat_seq && st->mat_state != 1) {
            g->seen_mat_seq = st->mat_seq;
            if (st->mat_state != 2) {
                g->stage = 0; g->msg_bad = 1;
                snprintf(g->msg, sizeof g->msg, "No veo material en la mesa: %s", st->mat_msg);
            } else {
                if (g->qrun && g->qcur < g->nq) {
                    Phase *p = &g->ph[g->qcur];
                    double dd = hypot(st->mat.cx - p->mx, st->mat.cy - p->my), da = fabs(st->mat.angle - p->mang), dw = fabs(st->mat.w - p->mw);
                    if (dd > 1.5 || da > 1.0 || dw > 3.0) {
                        g->stage = 0; g->msg_bad = 1;
                        snprintf(g->msg, sizeof g->msg, "El material se movió %.1f mm desde que añadiste esta fase. Vuelve a colocarlo o rehaz la lista.", dd);
                    } else {
                        g->stage = 2;
                        snprintf(g->msg, sizeof g->msg, "Enviando la fase %d de %d a la máquina...", g->qcur + 1, g->nq);
                        dev_job_prepare(dev, p->gcode, p->est, p->thickness);
                    }
                    return;
                }
                if (g->follow_mat) { g->cx = st->mat.rx; g->cy = st->mat.ry; }
                double bb[4];
                if (design_review(g, st, bb) != 0) { g->stage = 0; g->msg_bad = 1; snprintf(g->msg, sizeof g->msg, "%s", g->lint_msg); }
                else if (!g->chk_inmat) { g->stage = 0; g->msg_bad = 1; snprintf(g->msg, sizeof g->msg, "Parte del dibujo cae fuera del material. Muévelo o redúcelo."); }
                else {
                    g->stage = 2;
                    snprintf(g->msg, sizeof g->msg, "Enviando el trabajo a la máquina...");
                    dev_job_prepare(dev, g->gcode, g->est, g->thickness);
                }
            }
        }
    } else if (g->stage == 2) {
        if (st->job_state == JS_READY) { g->stage = 0; g->step = 2; g->msg[0] = 0; g->confirm = 0; }
        else if (st->job_state == JS_FAILED) { g->stage = 0; g->msg_bad = 1; snprintf(g->msg, sizeof g->msg, "%s", st->job_msg); }
    }
}

static void design_screen(Design *g, Dev *dev, Ui *u, const DevStatus *st, SDL_Window *win, float rail_w, float ww, float wh, float head_h, float foot_h, float pad) {
    struct nk_context *ctx = u->ctx;
    design_tick(g, dev, st);
    {   DevImage ri;
        if (dev_take_rect(dev, &ri)) {
            if (g->bg) SDL_DestroyTexture(g->bg);
            g->bg = SDL_CreateTexture(u->sdl->ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, ri.w, ri.h);
            if (g->bg) { SDL_UpdateTexture(g->bg, NULL, ri.rgba, ri.w * 4); SDL_SetTextureScaleMode(g->bg, SDL_SCALEMODE_LINEAR); }
            free(ri.rgba);
        }
    }
    float x0 = rail_w + pad, y0 = head_h + 28, ch = wh - head_h - foot_h - 56;
    struct nk_rect P = nk_rect(ww - pad - DS_PANEL_W, y0, DS_PANEL_W, ch);
    struct nk_rect C = nk_rect(x0, y0, P.x - 24 - x0, ch);
    d_panel(u, P);
    nk_layout_space_begin(ctx, NK_STATIC, wh, 16);
    draw_canvas(g, u, st, C, rail_w);
    if (g->step == 0) step_diseno(g, dev, u, st, win, P, rail_w);
    else if (g->step == 1) step_revisar(g, dev, u, st, P);
    else step_grabar(g, dev, u, st, P);
    nk_layout_space_end(ctx);
}

#endif
