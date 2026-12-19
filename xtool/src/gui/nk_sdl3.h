// Backend mínimo de Nuklear sobre SDL3 (SDL_Renderer, acelerado por GPU).
// Incluir UNA vez con NK_SDL3_IMPLEMENTATION definido.
#ifndef NK_SDL3_H
#define NK_SDL3_H

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#define NK_KEYSTATE_BASED_INPUT
#ifdef NK_SDL3_IMPLEMENTATION
#define NK_IMPLEMENTATION
#endif
#include "../../third_party/nuklear.h"
#include <SDL3/SDL.h>

struct nk_sdl {
    SDL_Window *win;
    SDL_Renderer *ren;
    struct nk_context ctx;
    struct nk_font_atlas atlas;
    struct nk_font *fonts[8];   // fuentes horneadas, en el orden de nk_sdl_init
    int nfonts;
    SDL_Texture *font_tex;
    struct nk_buffer cmds, verts, idx;
    struct nk_draw_null_texture null;
    float scale;
};

struct nk_sdl_vertex { float pos[2]; float uv[2]; float col[4]; };

struct nk_sdl_fontspec { const char *path; float size; };
NK_API struct nk_context *nk_sdl_init(struct nk_sdl *s, SDL_Window *win, SDL_Renderer *ren,
                                      const struct nk_sdl_fontspec *specs, int nspecs);
NK_API void nk_sdl_shutdown(struct nk_sdl *s);
NK_API void nk_sdl_input_begin(struct nk_sdl *s);
NK_API void nk_sdl_handle_event(struct nk_sdl *s, const SDL_Event *e);
NK_API void nk_sdl_input_end(struct nk_sdl *s);
NK_API void nk_sdl_render(struct nk_sdl *s);

#ifdef NK_SDL3_IMPLEMENTATION

NK_API struct nk_context *nk_sdl_init(struct nk_sdl *s, SDL_Window *win, SDL_Renderer *ren,
                                      const struct nk_sdl_fontspec *specs, int nspecs) {
    memset(s, 0, sizeof *s);
    s->win = win;
    s->ren = ren;
    s->scale = SDL_GetWindowDisplayScale(win);
    if (s->scale < 0.5f) s->scale = 1.0f;
    SDL_SetRenderScale(ren, s->scale, s->scale);

    nk_font_atlas_init_default(&s->atlas);
    nk_font_atlas_begin(&s->atlas);
    for (int i = 0; i < nspecs && i < 8; i++) {
        struct nk_font_config cfg = nk_font_config(specs[i].size);
        cfg.oversample_h = 1;
        cfg.oversample_v = 1;
        cfg.pixel_snap = 1;
        struct nk_font *f = nk_font_atlas_add_from_file(&s->atlas, specs[i].path, specs[i].size, &cfg);
        if (!f) f = nk_font_atlas_add_default(&s->atlas, specs[i].size, NULL);
        s->fonts[s->nfonts++] = f;
    }
    if (!s->nfonts) s->fonts[s->nfonts++] = nk_font_atlas_add_default(&s->atlas, 16.0f, NULL);
    int w, h;
    const void *img = nk_font_atlas_bake(&s->atlas, &w, &h, NK_FONT_ATLAS_RGBA32);
    s->font_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_UpdateTexture(s->font_tex, NULL, img, w * 4);
    SDL_SetTextureBlendMode(s->font_tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(s->font_tex, SDL_SCALEMODE_LINEAR);
    nk_font_atlas_end(&s->atlas, nk_handle_ptr(s->font_tex), &s->null);
    nk_init_default(&s->ctx, &s->fonts[0]->handle);
    nk_buffer_init_default(&s->cmds);
    nk_buffer_init_default(&s->verts);
    nk_buffer_init_default(&s->idx);
    SDL_StartTextInput(win);
    return &s->ctx;
}

NK_API void nk_sdl_shutdown(struct nk_sdl *s) {
    nk_font_atlas_clear(&s->atlas);
    nk_buffer_free(&s->cmds);
    nk_buffer_free(&s->verts);
    nk_buffer_free(&s->idx);
    nk_free(&s->ctx);
    if (s->font_tex) SDL_DestroyTexture(s->font_tex);
}

NK_API void nk_sdl_input_begin(struct nk_sdl *s) { nk_input_begin(&s->ctx); }
NK_API void nk_sdl_input_end(struct nk_sdl *s) { nk_input_end(&s->ctx); }

NK_API void nk_sdl_handle_event(struct nk_sdl *s, const SDL_Event *e) {
    struct nk_context *ctx = &s->ctx;
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        int down = e->type == SDL_EVENT_KEY_DOWN;
        SDL_Keymod mod = e->key.mod;
        int ctrl = (mod & SDL_KMOD_CTRL) != 0;
        switch (e->key.key) {
        case SDLK_RSHIFT: case SDLK_LSHIFT: nk_input_key(ctx, NK_KEY_SHIFT, down); break;
        case SDLK_DELETE: nk_input_key(ctx, NK_KEY_DEL, down); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: nk_input_key(ctx, NK_KEY_ENTER, down); break;
        case SDLK_TAB: nk_input_key(ctx, NK_KEY_TAB, down); break;
        case SDLK_BACKSPACE: nk_input_key(ctx, NK_KEY_BACKSPACE, down); break;
        case SDLK_HOME: nk_input_key(ctx, NK_KEY_TEXT_START, down); nk_input_key(ctx, NK_KEY_SCROLL_START, down); break;
        case SDLK_END: nk_input_key(ctx, NK_KEY_TEXT_END, down); nk_input_key(ctx, NK_KEY_SCROLL_END, down); break;
        case SDLK_PAGEDOWN: nk_input_key(ctx, NK_KEY_SCROLL_DOWN, down); break;
        case SDLK_PAGEUP: nk_input_key(ctx, NK_KEY_SCROLL_UP, down); break;
        case SDLK_LEFT: nk_input_key(ctx, ctrl ? NK_KEY_TEXT_WORD_LEFT : NK_KEY_LEFT, down); break;
        case SDLK_RIGHT: nk_input_key(ctx, ctrl ? NK_KEY_TEXT_WORD_RIGHT : NK_KEY_RIGHT, down); break;
        case SDLK_UP: nk_input_key(ctx, NK_KEY_UP, down); break;
        case SDLK_DOWN: nk_input_key(ctx, NK_KEY_DOWN, down); break;
        case SDLK_C: if (ctrl) nk_input_key(ctx, NK_KEY_COPY, down); break;
        case SDLK_V: if (ctrl) nk_input_key(ctx, NK_KEY_PASTE, down); break;
        case SDLK_X: if (ctrl) nk_input_key(ctx, NK_KEY_CUT, down); break;
        case SDLK_Z: if (ctrl) nk_input_key(ctx, NK_KEY_TEXT_UNDO, down); break;
        case SDLK_A: if (ctrl) nk_input_key(ctx, NK_KEY_TEXT_SELECT_ALL, down); break;
        default: break;
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        int down = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        int x = (int)e->button.x, y = (int)e->button.y;
        switch (e->button.button) {
        case SDL_BUTTON_LEFT:
            if (e->button.clicks > 1) nk_input_button(ctx, NK_BUTTON_DOUBLE, x, y, down);
            nk_input_button(ctx, NK_BUTTON_LEFT, x, y, down);
            break;
        case SDL_BUTTON_MIDDLE: nk_input_button(ctx, NK_BUTTON_MIDDLE, x, y, down); break;
        case SDL_BUTTON_RIGHT: nk_input_button(ctx, NK_BUTTON_RIGHT, x, y, down); break;
        default: break;
        }
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (ctx->input.mouse.grabbed) {
            int x = (int)ctx->input.mouse.prev.x, y = (int)ctx->input.mouse.prev.y;
            nk_input_motion(ctx, x + (int)e->motion.xrel, y + (int)e->motion.yrel);
        } else nk_input_motion(ctx, (int)e->motion.x, (int)e->motion.y);
        break;
    case SDL_EVENT_TEXT_INPUT: {
        nk_glyph g;
        memcpy(g, e->text.text, NK_UTF_SIZE);
        nk_input_glyph(ctx, g);
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        nk_input_scroll(ctx, nk_vec2(e->wheel.x, e->wheel.y));
        break;
    default: break;
    }
}

NK_API void nk_sdl_render(struct nk_sdl *s) {
    static const struct nk_draw_vertex_layout_element vl[] = {
        {NK_VERTEX_POSITION, NK_FORMAT_FLOAT, NK_OFFSETOF(struct nk_sdl_vertex, pos)},
        {NK_VERTEX_TEXCOORD, NK_FORMAT_FLOAT, NK_OFFSETOF(struct nk_sdl_vertex, uv)},
        {NK_VERTEX_COLOR, NK_FORMAT_R32G32B32A32_FLOAT, NK_OFFSETOF(struct nk_sdl_vertex, col)},
        {NK_VERTEX_LAYOUT_END}};
    struct nk_convert_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.vertex_layout = vl;
    cfg.vertex_size = sizeof(struct nk_sdl_vertex);
    cfg.vertex_alignment = NK_ALIGNOF(struct nk_sdl_vertex);
    cfg.tex_null = s->null;
    cfg.circle_segment_count = 22;
    cfg.curve_segment_count = 22;
    cfg.arc_segment_count = 22;
    cfg.global_alpha = 1.0f;
    cfg.shape_AA = NK_ANTI_ALIASING_ON;
    cfg.line_AA = NK_ANTI_ALIASING_ON;

    nk_buffer_clear(&s->cmds);
    nk_buffer_clear(&s->verts);
    nk_buffer_clear(&s->idx);
    nk_convert(&s->ctx, &s->cmds, &s->verts, &s->idx, &cfg);

    const struct nk_sdl_vertex *v = nk_buffer_memory_const(&s->verts);
    const nk_draw_index *ix = nk_buffer_memory_const(&s->idx);
    int nverts = (int)(nk_buffer_total(&s->verts) / sizeof(struct nk_sdl_vertex));
    (void)nverts;
    int nv = (int)(s->verts.allocated / sizeof(struct nk_sdl_vertex));
    const struct nk_draw_command *cmd;
    nk_draw_foreach(cmd, &s->ctx, &s->cmds) {
        if (!cmd->elem_count) continue;
        SDL_Rect clip = {(int)cmd->clip_rect.x, (int)cmd->clip_rect.y,
                         (int)cmd->clip_rect.w, (int)cmd->clip_rect.h};
        SDL_SetRenderClipRect(s->ren, &clip);
        SDL_RenderGeometryRaw(s->ren, (SDL_Texture *)cmd->texture.ptr,
                              &v->pos[0], sizeof *v, (const SDL_FColor *)&v->col[0], sizeof *v,
                              &v->uv[0], sizeof *v, nv, ix, (int)cmd->elem_count, 2);
        ix += cmd->elem_count;
    }
    SDL_SetRenderClipRect(s->ren, NULL);
    nk_clear(&s->ctx);
}

#endif // NK_SDL3_IMPLEMENTATION
#endif // NK_SDL3_H
