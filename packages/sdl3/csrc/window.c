#include "window.h"

#include <stdio.h>
#include <string.h>

#define MAX_CURSOR_SIDE 512
#define MAX_ICON_SIDE 1024

static bool same_cursor(SgCursorMode a, SgCursorMode b) { return memcmp(&a, &b, sizeof(a)) == 0; }

// --- cursor modes ---

// From pixels to the units of the window, and no further than its edges: a cursor confined to nothing is lost.
static bool confine_area(SDL_Window *window, SgRect r, SDL_Rect *out) {
    const float density = SDL_max(SDL_GetWindowPixelDensity(window), 0.01f);
    SDL_Rect all = { 0 };
    SDL_GetWindowSize(window, &all.w, &all.h);
    const int x = (int)SDL_floorf(r.x / density), y = (int)SDL_floorf(r.y / density);
    const SDL_Rect wanted = { x, y, (int)SDL_ceilf((r.x + r.w) / density) - x, (int)SDL_ceilf((r.y + r.h) / density) - y };
    return SDL_GetRectIntersection(&all, &wanted, out);
}

static bool apply_cursor(SDL_Window *window, SgCursorMode m) {
    if (!window) return true;
    const bool confined = m.kind == SG_CURSOR_CONFINED || m.kind == SG_CURSOR_CONFINED_TO;
    const bool locked = m.kind == SG_CURSOR_LOCKED;
    SDL_Rect area;
    const bool has_area = m.kind == SG_CURSOR_CONFINED_TO && confine_area(window, m.rect, &area);
    // Letting go always works, or there was nothing to let go of.
    bool ok = SDL_SetWindowRelativeMouseMode(window, locked) || !locked;
    ok = (SDL_SetWindowMouseRect(window, has_area ? &area : NULL) || !has_area) && ok;
    ok = (SDL_SetWindowMouseGrab(window, confined) || !confined) && ok;
    if (m.kind == SG_CURSOR_HIDDEN) SDL_HideCursor();
    else SDL_ShowCursor();
    return ok;
}

// The only way to the effective mode. What the game wants waits while the player or the host needs the cursor.
static void update_cursor(SgWin *w, bool again) {
    const SgCursorMode normal = { 0 };
    const SgCursorMode wanted = w->focused && !w->awaits_click && !w->cursor_held ? w->desired : normal;
    if (!again && same_cursor(wanted, w->applied)) return;
    w->applied = w->effective = wanted;
    if (apply_cursor(w->window, wanted)) return;
    sg_fail("window.no_cursor_mode", "the desktop refused to hold the cursor: %s", SDL_GetError());
    apply_cursor(w->window, normal);
    w->effective = normal;
}

void sausage_sdl_set_cursor_mode(uint64_t ctx, const SgCursorMode *mode, size_t count) {
    if (count == 0) return;
    SgWin *w = sg_win_of(ctx);
    SgCursorMode m = *mode;
    const SgRect r = m.rect;
    if (m.kind != SG_CURSOR_CONFINED_TO) m.rect = (SgRect){ 0 };
    // A NaN fails the comparisons.
    else if (!(r.w > 0.0f && r.h > 0.0f && r.w < 1e6f && r.h < 1e6f && SDL_fabsf(r.x) < 1e6f && SDL_fabsf(r.y) < 1e6f)) {
        sg_fail("window.bad_rect", "the cursor cannot be confined to %gx%g at %g,%g, so it has the whole window", r.w, r.h, r.x, r.y);
        m = (SgCursorMode){ .kind = SG_CURSOR_CONFINED };
    }
    // Asking for the cursor anew is the game's way to resume. Saying the same every tick is not.
    if (w->focused && w->desired.kind == SG_CURSOR_NORMAL && m.kind != SG_CURSOR_NORMAL) w->awaits_click = false;
    w->desired = m;
    update_cursor(w, false);
}

void sausage_sdl_hold_cursor(uint64_t ctx, uint32_t held) {
    SgWin *w = sg_win_of(ctx);
    w->cursor_held = held != 0;
    update_cursor(w, false);
}

// A click on what the host holds the cursor for is not one on the game.
void sg_win_click(SgWin *w) {
    if (!w->focused || w->cursor_held) return;
    w->awaits_click = false;
    update_cursor(w, false);
}

// --- events ---

static bool update_awake(const SgWin *w) {
    if (!w->window) return true;
    return w->keep_awake && w->focused && !w->minimized ? SDL_DisableScreenSaver() : SDL_EnableScreenSaver();
}

// A newer event takes the place of one of its kind that nobody has asked for, so a game that never asks loses nothing.
static void tell(SgWin *w, SgWindowEvent ev) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < w->event_count; ++i)
        if (w->events[i].kind != ev.kind) w->events[kept++] = w->events[i];
    w->events[kept++] = ev;
    w->event_count = kept;
}

static bool changed(bool *flag, uint32_t now) {
    const bool was = *flag;
    *flag = now != 0;
    return was != *flag;
}

static void take_event(SgWin *w, SgWindowEvent ev) {
    switch (ev.kind) {
    case SG_WINDOW_RESIZED:
        w->pixel_w = ev.a;
        w->pixel_h = ev.b;
        break;
    case SG_WINDOW_SCALE:
        w->density = ev.x;
        w->scale = ev.y;
        break;
    case SG_WINDOW_DISPLAY: w->display = ev.a; break;
    case SG_WINDOW_FOCUS:
        if (!changed(&w->focused, ev.a)) return;
        if (!w->focused) w->awaits_click = true;
        update_cursor(w, false);
        update_awake(w);
        break;
    case SG_WINDOW_MINIMIZED:
        if (!changed(&w->minimized, ev.a)) return;
        update_awake(w);
        break;
    case SG_WINDOW_OCCLUDED:
        if (!changed(&w->occluded, ev.a)) return;
        break;
    case SG_WINDOW_CLOSE:
        if (!w->intercept_close) w->quit = true;
        break;
    default: return;
    }
    tell(w, ev);
    // The area is in pixels, which are now elsewhere.
    if ((ev.kind == SG_WINDOW_RESIZED || ev.kind == SG_WINDOW_SCALE) && w->applied.kind == SG_CURSOR_CONFINED_TO) update_cursor(w, true);
}

static void take_flag(SgWin *w, uint32_t kind, bool on) { take_event(w, (SgWindowEvent){ .kind = kind, .a = on }); }

static void check_scale(SgWin *w) {
    const float density = SDL_GetWindowPixelDensity(w->window), scale = SDL_GetWindowDisplayScale(w->window);
    // The density is a quotient of whole numbers, and trembles while a window with a fractional one is resized.
    if (SDL_fabsf(density - w->density) > 0.01f || SDL_fabsf(scale - w->scale) > 0.001f) take_event(w, (SgWindowEvent){ .kind = SG_WINDOW_SCALE, .x = density, .y = scale });
}

void sg_win_event(SgWin *w, const SDL_Event *ev) {
    if (!w->window) return;
    if (ev->type == SDL_EVENT_DISPLAY_ADDED || ev->type == SDL_EVENT_DISPLAY_REMOVED) {
        take_event(w, (SgWindowEvent){ .kind = SG_WINDOW_DISPLAY, .a = SDL_GetDisplayForWindow(w->window) });
        return;
    }
    if (ev->type < SDL_EVENT_WINDOW_FIRST || ev->type > SDL_EVENT_WINDOW_LAST || ev->window.windowID != SDL_GetWindowID(w->window)) return;
    switch (ev->type) {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        take_event(w, (SgWindowEvent){ .kind = SG_WINDOW_RESIZED, .a = (uint32_t)SDL_max(ev->window.data1, 0), .b = (uint32_t)SDL_max(ev->window.data2, 0) });
        check_scale(w);
        break;
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: check_scale(w); break;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED: take_event(w, (SgWindowEvent){ .kind = SG_WINDOW_DISPLAY, .a = (uint32_t)ev->window.data1 }); break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED: take_flag(w, SG_WINDOW_FOCUS, true); break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: take_flag(w, SG_WINDOW_FOCUS, false); break;
    case SDL_EVENT_WINDOW_MINIMIZED: take_flag(w, SG_WINDOW_MINIMIZED, true); break;
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED: take_flag(w, SG_WINDOW_MINIMIZED, false); break;
    case SDL_EVENT_WINDOW_OCCLUDED: take_flag(w, SG_WINDOW_OCCLUDED, true); break;
    case SDL_EVENT_WINDOW_EXPOSED: take_flag(w, SG_WINDOW_OCCLUDED, false); break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: take_flag(w, SG_WINDOW_CLOSE, true); break;
    default: break;
    }
}

void sausage_sdl_pretend_window(uint64_t ctx, const SgWindowEvent *events, size_t count) {
    for (size_t i = 0; i < count; ++i) take_event(sg_win_of(ctx), events[i]);
}

uint32_t sausage_sdl_window_events(uint64_t ctx, SgWindowEvent *out, size_t out_len) {
    SgWin *w = sg_win_of(ctx);
    const uint32_t n = (uint32_t)SDL_min(w->event_count, out_len);
    if (n) memcpy(out, w->events, n * sizeof(*out));
    w->event_count -= n;
    memmove(w->events, w->events + n, w->event_count * sizeof(*out));
    return n;
}

void sausage_sdl_intercept_close(uint64_t ctx, uint32_t on) { sg_win_of(ctx)->intercept_close = on != 0; }
void sausage_sdl_confirm_close(uint64_t ctx) { sg_win_of(ctx)->quit = true; }

bool sg_win_take_quit(SgWin *w) {
    const bool quit = w->quit;
    w->quit = false;
    return quit;
}

// --- displays, size and mode ---

uint32_t sausage_sdl_displays(uint64_t ctx, SgDisplay *out, size_t out_len) {
    if (!sg_win_of(ctx)->window) return 0;
    int count = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&count);
    const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
    uint32_t n = 0;
    for (int i = 0; ids && i < count && n < out_len; ++i) {
        SDL_Rect all, usable;
        if (!SDL_GetDisplayBounds(ids[i], &all)) continue;
        if (!SDL_GetDisplayUsableBounds(ids[i], &usable)) usable = all;
        const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(ids[i]);
        out[n++] = (SgDisplay){
            .id = ids[i],
            .bounds = { (float)all.x, (float)all.y, (float)all.w, (float)all.h },
            .usable = { (float)usable.x, (float)usable.y, (float)usable.w, (float)usable.h },
            .refresh_hz = mode && mode->refresh_rate > 0.0f ? mode->refresh_rate : 60.0f,
            .content_scale = SDL_GetDisplayContentScale(ids[i]),
            .primary = ids[i] == primary,
        };
    }
    SDL_free(ids);
    return n;
}

static uint32_t mode_of(SDL_Window *window) {
    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) return SG_MODE_WINDOWED;
    return SDL_GetWindowFullscreenMode(window) ? SG_MODE_EXCLUSIVE : SG_MODE_BORDERLESS;
}

void sausage_sdl_window_state(uint64_t ctx, SgWindowState *out, size_t out_len) {
    if (out_len == 0) return;
    const SgWin *w = sg_win_of(ctx);
    *out = (SgWindowState){
        .pixel_w = w->pixel_w, .pixel_h = w->pixel_h,
        .logical_w = (uint32_t)(w->pixel_w / w->density + 0.5f), .logical_h = (uint32_t)(w->pixel_h / w->density + 0.5f),
        .pixel_density = w->density, .content_scale = w->scale,
        .focused = w->focused, .minimized = w->minimized, .occluded = w->occluded,
        .active_display = w->display, .mode = SG_MODE_WINDOWED, .present_mode = w->gpu ? sg_gpu_present_mode(w->gpu) : 0,
        .keep_awake = w->keep_awake, .desired = w->desired, .effective = w->effective,
    };
    if (!w->window) return;
    int pw = 0, ph = 0, lw = 0, lh = 0;
    SDL_GetWindowSizeInPixels(w->window, &pw, &ph);
    SDL_GetWindowSize(w->window, &lw, &lh);
    out->pixel_w = (uint32_t)pw;
    out->pixel_h = (uint32_t)ph;
    out->logical_w = (uint32_t)lw;
    out->logical_h = (uint32_t)lh;
    out->pixel_density = SDL_GetWindowPixelDensity(w->window);
    out->content_scale = SDL_GetWindowDisplayScale(w->window);
    out->active_display = SDL_GetDisplayForWindow(w->window);
    out->mode = mode_of(w->window);
}

static int title_bar(SDL_Window *window) {
    int top = 0;
    return SDL_GetWindowBordersSize(window, &top, NULL, NULL, NULL) ? top : 0;
}

uint32_t sausage_sdl_title_bar(uint64_t ctx) {
    SDL_Window *window = sg_win_of(ctx)->window;
    return window ? (uint32_t)title_bar(window) : 0;
}

static bool place(SDL_Window *window, int x, int y, int width, int height) {
    // A maximized window keeps its size, whatever it is told.
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(window);
    const bool sized = SDL_SetWindowSize(window, width, height);
    // Wayland places windows itself, and that is no failure.
    if (!SDL_SetWindowPosition(window, x, y)) SDL_ClearError();
    return sized;
}

uint32_t sausage_sdl_set_rect(uint64_t ctx, const SgRect *rect, size_t count) {
    SDL_Window *window = sg_win_of(ctx)->window;
    if (!window || count == 0) return 0;
    if (place(window, (int)SDL_roundf(rect->x), (int)SDL_roundf(rect->y), SDL_max((int)rect->w, 1), SDL_max((int)rect->h, 1))) return 1;
    return sg_fail("window.no_rect", "%s", SDL_GetError());
}

// 0 is the display the window is on. One that is gone is the primary one.
static SDL_DisplayID display_or_primary(SDL_DisplayID id, SDL_DisplayID here) {
    SDL_Rect r;
    if (id == 0) return here;
    if (SDL_GetDisplayBounds(id, &r)) return id;
    sg_fail("window.no_display", "display %u is not connected, so the primary one is used", id);
    return SDL_GetPrimaryDisplay();
}

uint32_t sausage_sdl_set_mode(uint64_t ctx, uint32_t mode, uint32_t width, uint32_t height, uint32_t display) {
    SDL_Window *window = sg_win_of(ctx)->window;
    if (!window) return 0;
    const SDL_DisplayID here = SDL_GetDisplayForWindow(window), on = display_or_primary(display, here);
    const bool sized = width && height;
    if (mode_of(window) != SG_MODE_WINDOWED && (mode == SG_MODE_WINDOWED || on != here)) {
        SDL_SetWindowFullscreen(window, false);
        SDL_SyncWindow(window);
    }
    bool ok = true;
    if (mode == SG_MODE_WINDOWED) {
        SDL_Rect usable;
        if ((sized || on != here) && SDL_GetDisplayUsableBounds(on, &usable)) {
            int w = (int)SDL_min(width, 16384), h = (int)SDL_min(height, 16384);
            if (!sized) SDL_GetWindowSize(window, &w, &h);
            const int top = title_bar(window);
            w = SDL_min(w, usable.w);
            h = SDL_min(h, SDL_max(usable.h - top, 1));
            ok = place(window, usable.x + (usable.w - w) / 2, usable.y + top + (usable.h - top - h) / 2, w, h);
        }
    } else {
        if (on != here) {
            SDL_SetWindowPosition(window, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(on), (int)SDL_WINDOWPOS_CENTERED_DISPLAY(on));
            SDL_SyncWindow(window);
        }
        SDL_DisplayMode found;
        const SDL_DisplayMode *exclusive = NULL; // borderless
        if (mode == SG_MODE_EXCLUSIVE) {
            if (sized && SDL_GetClosestFullscreenDisplayMode(on, (int)SDL_min(width, 16384), (int)SDL_min(height, 16384), 0.0f, true, &found)) exclusive = &found;
            else {
                if (sized) sg_fail("window.no_resolution", "display %u has nothing as large as %ux%u, so it keeps its own resolution", on, width, height);
                exclusive = SDL_GetDesktopDisplayMode(on);
            }
        }
        ok = SDL_SetWindowFullscreenMode(window, exclusive) && SDL_SetWindowFullscreen(window, true);
    }
    // So that `state` tells of it already. A desktop that takes longer is no failure.
    if (ok) SDL_SyncWindow(window);
    return ok ? 1 : sg_fail("window.no_mode", "%s", SDL_GetError());
}

uint32_t sausage_sdl_set_present_mode(uint64_t ctx, uint32_t mode) {
    const SgWin *w = sg_win_of(ctx);
    return w->window && (w->gpu ? sg_gpu_set_present_mode(w->gpu, mode) : mode == 0);
}

// --- images ---

static SDL_Surface *image_from(const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t most, const char *what) {
    if (!width || !height || width > most || height > most || len != (size_t)width * height * 4) {
        sg_fail("window.bad_image", "%zu bytes are not a %ux%u %s in RGBA8 with 1 to %u pixels a side", len, width, height, what, most);
        return NULL;
    }
    SDL_Surface *view = SDL_CreateSurfaceFrom((int)width, (int)height, SDL_PIXELFORMAT_RGBA32, (void *)rgba, (int)width * 4);
    // Cursors are ARGB8888 in the end. As one from the start, SDL makes no other copy, which would lose the variants.
    SDL_Surface *image = view ? SDL_ConvertSurface(view, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(view);
    if (!image) sg_fail("window.bad_image", "%s", SDL_GetError());
    return image;
}

static bool same_image(const SDL_Surface *a, const SDL_Surface *b) {
    if (a->w != b->w || a->h != b->h) return false;
    for (int y = 0; y < a->h; ++y)
        if (memcmp((const uint8_t *)a->pixels + y * a->pitch, (const uint8_t *)b->pixels + y * b->pitch, (size_t)a->w * 4) != 0) return false;
    return true;
}

static SgCursor *cursor_of(SgWin *w, uint32_t id) {
    if (id - 1 < w->cursor_count) return &w->cursors[id - 1];
    sg_fail("window.unknown_cursor", "there is no cursor %u", id);
    return NULL;
}

uint32_t sausage_sdl_create_cursor(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height, uint32_t hot_x, uint32_t hot_y) {
    SgWin *w = sg_win_of(ctx);
    SDL_Surface *image = image_from(rgba, len, width, height, MAX_CURSOR_SIDE, "cursor");
    if (!image) return 0;
    if (hot_x >= width || hot_y >= height) {
        SDL_DestroySurface(image);
        return sg_fail("window.bad_cursor", "the point %u,%u is outside the %ux%u cursor", hot_x, hot_y, width, height);
    }
    // A game makes its cursors again each time it is reloaded, and gets those it had.
    for (uint32_t i = 0; i < w->cursor_count; ++i) {
        const SgCursor *c = &w->cursors[i];
        if (c->hot_x != hot_x || c->hot_y != hot_y || !same_image(c->image, image)) continue;
        SDL_DestroySurface(image);
        return i + 1;
    }
    if (w->cursor_count == SG_MAX_CURSORS) {
        SDL_DestroySurface(image);
        return sg_fail("window.too_many_cursors", "there are %d cursors already", SG_MAX_CURSORS);
    }
    w->cursors[w->cursor_count++] = (SgCursor){ .image = image, .hot_x = hot_x, .hot_y = hot_y };
    return w->cursor_count;
}

static bool show_cursor(SgWin *w, SgCursor *c) {
    if (!w->window) return true;
    if (!c->cursor) c->cursor = SDL_CreateColorCursor(c->image, (int)c->hot_x, (int)c->hot_y);
    return (c->cursor && SDL_SetCursor(c->cursor)) || sg_fail("window.bad_cursor", "%s", SDL_GetError());
}

uint32_t sausage_sdl_cursor_variant(uint64_t ctx, uint32_t id, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height) {
    SgWin *w = sg_win_of(ctx);
    SgCursor *c = cursor_of(w, id);
    SDL_Surface *image = c ? image_from(rgba, len, width, height, MAX_CURSOR_SIDE, "cursor") : NULL;
    if (!image) return 0;
    int count = 0;
    SDL_Surface **images = SDL_GetSurfaceImages(c->image, &count);
    bool known = false;
    for (int i = 0; images && i < count; ++i) known = known || same_image(images[i], image);
    SDL_free(images);
    bool ok = known || SDL_AddSurfaceAlternateImage(c->image, image);
    SDL_DestroySurface(image);
    if (!ok) return sg_fail("window.bad_cursor", "%s", SDL_GetError());
    if (known || !c->cursor) return 1;
    // SDL read the images when it made the cursor.
    SDL_Cursor *old = c->cursor;
    c->cursor = NULL;
    if (w->shown == id) ok = show_cursor(w, c);
    SDL_DestroyCursor(old);
    return ok;
}

void sausage_sdl_set_system_cursor(uint64_t ctx, uint32_t kind) {
    static const SDL_SystemCursor KINDS[SG_SYSTEM_CURSORS] = {
        SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_WAIT, SDL_SYSTEM_CURSOR_CROSSHAIR,
        SDL_SYSTEM_CURSOR_POINTER, SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_NOT_ALLOWED,
    };
    SgWin *w = sg_win_of(ctx);
    if (kind >= SG_SYSTEM_CURSORS || (w->shown == 0 && w->shown_system == kind)) return;
    w->shown = 0;
    w->shown_system = kind;
    if (!w->window) return;
    if (!w->system[kind]) w->system[kind] = SDL_CreateSystemCursor(KINDS[kind]);
    // Not every theme has every shape.
    if (!SDL_SetCursor(w->system[kind] ? w->system[kind] : SDL_GetDefaultCursor())) sg_fail("window.bad_cursor", "%s", SDL_GetError());
}

void sausage_sdl_set_cursor(uint64_t ctx, uint32_t id) {
    SgWin *w = sg_win_of(ctx);
    if (id == 0) {
        sausage_sdl_set_system_cursor(ctx, 0);
        return;
    }
    if (w->shown == id) return;
    SgCursor *c = cursor_of(w, id);
    if (c && show_cursor(w, c)) w->shown = id;
}

uint32_t sausage_sdl_shown_cursor(uint64_t ctx) { return sg_win_of(ctx)->shown; }

uint32_t sausage_sdl_set_icon(uint64_t ctx, const uint8_t *rgba, size_t len, uint32_t width, uint32_t height) {
    SDL_Window *window = sg_win_of(ctx)->window;
    SDL_Surface *image = image_from(rgba, len, width, height, MAX_ICON_SIDE, "icon");
    if (!image) return 0;
    const bool ok = window && SDL_SetWindowIcon(window, image);
    SDL_DestroySurface(image);
    if (window && !ok) sg_fail("window.no_icon", "%s", SDL_GetError());
    return ok;
}

// --- the rest ---

void sausage_sdl_set_title(uint64_t ctx, const uint8_t *title, size_t len) {
    SDL_Window *window = sg_win_of(ctx)->window;
    char *copy = window ? SDL_strndup((const char *)title, len) : NULL;
    if (window && (!copy || !SDL_SetWindowTitle(window, copy))) sg_fail("window.no_title", "%s", SDL_GetError());
    SDL_free(copy);
}

void sausage_sdl_flash(uint64_t ctx, uint32_t kind) {
    SDL_Window *window = sg_win_of(ctx)->window;
    if (!window) return;
    if (kind == SG_FLASH_CANCEL) SDL_FlashWindow(window, SDL_FLASH_CANCEL);
    else if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS)) SDL_FlashWindow(window, kind == SG_FLASH_BRIEF ? SDL_FLASH_BRIEFLY : SDL_FLASH_UNTIL_FOCUSED);
}

void sausage_sdl_keep_awake(uint64_t ctx, uint32_t on) {
    SgWin *w = sg_win_of(ctx);
    if (w->keep_awake == (on != 0)) return;
    w->keep_awake = on != 0;
    if (!update_awake(w)) sg_fail("window.no_keep_awake", "%s", SDL_GetError());
}

// --- the host ---

// Steam sets these to 1 for the games it starts; we found none of them in its documentation. An empty one, or 0, is no.
static bool env_on(const char *name) {
    const char *value = SDL_getenv(name);
    return value && *value && SDL_strcmp(value, "0") != 0;
}

static SgHost read_host(void) {
    const char *desktop = SDL_getenv("XDG_CURRENT_DESKTOP");
    return (SgHost){
        .steam_deck = env_on("SteamDeck"),
        .big_picture = env_on("SteamTenfoot") || env_on("SteamGamepadUI") || env_on("SteamOS"),
        .gamescope = env_on("GAMESCOPE_WAYLAND_DISPLAY") || (desktop && SDL_strcasecmp(desktop, "gamescope") == 0),
    };
}

void sausage_sdl_host(uint64_t ctx, SgHost *out, size_t out_len) {
    if (out_len) *out = sg_win_of(ctx)->host;
}

void sausage_sdl_set_host_preset(uint64_t ctx, uint32_t preset) { sg_win_of(ctx)->host.preset = preset; }

uint32_t sausage_sdl_opens_keyboard(uint64_t ctx) { return sg_win_of(ctx)->window && SDL_HasScreenKeyboardSupport(); }

void sg_win_open(SgWin *w, SDL_Window *window, SgGpu *gpu, uint32_t width, uint32_t height) {
    *w = (SgWin){ .window = window, .gpu = gpu, .pixel_w = width, .pixel_h = height, .density = 1.0f, .scale = 1.0f, .focused = true, .keep_awake = true, .host = read_host() };
    if (!window) return;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    w->density = SDL_GetWindowPixelDensity(window);
    w->scale = SDL_GetWindowDisplayScale(window);
    w->display = SDL_GetDisplayForWindow(window);
    w->focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    w->minimized = (flags & SDL_WINDOW_MINIMIZED) != 0;
    w->occluded = (flags & SDL_WINDOW_OCCLUDED) != 0;
    update_awake(w);
}

void sg_win_close(SgWin *w) {
    for (uint32_t i = 0; i < w->cursor_count; ++i) {
        SDL_DestroyCursor(w->cursors[i].cursor);
        SDL_DestroySurface(w->cursors[i].image);
    }
    for (int i = 0; i < SG_SYSTEM_CURSORS; ++i) SDL_DestroyCursor(w->system[i]);
    if (w->window) SDL_ShowCursor(); // hiding is not the window's, but SDL's
}

// --- a word to the player ---

uint32_t sausage_sdl_tell(const uint8_t *title, size_t title_len, const uint8_t *text, size_t text_len) {
    char *head = SDL_strndup((const char *)title, title_len), *body = SDL_strndup((const char *)text, text_len);
    // SDL can do this before it is started, and after it has stopped.
    const bool shown = head && body && SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, head, body, NULL);
    SDL_free(head);
    SDL_free(body);
    return shown;
}

uint32_t sausage_sdl_warn(const uint8_t *text, size_t text_len, const uint8_t *line, size_t line_len) {
    fprintf(stderr, "%.*s\n", (int)line_len, (const char *)line);
    fflush(stderr);
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    char *body = count > 0 ? SDL_strndup((const char *)text, text_len) : NULL;
    const bool shown = body && SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, SDL_GetWindowTitle(windows[0]), body, windows[0]);
    SDL_free(body);
    SDL_free(windows);
    return shown;
}
