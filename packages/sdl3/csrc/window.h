#pragma once
// The window side of platform.Window: displays, modes, the cursor and closing (ADR 0029). sdl3_shim.c owns the SDL_Window
// and hands its events on; without a window, all of it goes on working on what sausage_sdl_pretend_window said.
#include "sdl3_shim.h"

#include <SDL3/SDL.h>

#define SG_MAX_CURSORS 256
#define SG_SYSTEM_CURSORS 7

typedef struct SgCursor {
    SDL_Surface *image; // with its variants
    SDL_Cursor *cursor; // made when it is first shown
    uint32_t hot_x, hot_y;
} SgCursor;

typedef struct SgWin {
    SDL_Window *window; // NULL when headless
    SgGpu *gpu;

    // Of a real window, these are what was last told; sausage_sdl_window_state asks SDL.
    uint32_t pixel_w, pixel_h, display;
    float density, scale;
    bool focused, minimized, occluded;

    SgWindowEvent events[SG_WINDOW_EVENTS]; // at most one of each kind
    uint32_t event_count;
    bool intercept_close, quit;
    bool keep_awake;

    SgCursorMode desired, applied, effective; // `applied` was asked of SDL, which may have refused
    bool awaits_click;                        // the focus is back, but the player may be after the title bar
    bool cursor_held;                         // something of the host's needs the cursor

    SgCursor cursors[SG_MAX_CURSORS];
    uint32_t cursor_count;
    SDL_Cursor *system[SG_SYSTEM_CURSORS];
    uint32_t shown;        // CursorId, 0 for a system cursor
    uint32_t shown_system; // platform.SystemCursor

    SgHost host;
} SgWin;

// Defined in sdl3_shim.c.
SgWin *sg_win_of(uint64_t ctx);

void sg_win_open(SgWin *w, SDL_Window *window, SgGpu *gpu, uint32_t width, uint32_t height);
void sg_win_close(SgWin *w);
void sg_win_event(SgWin *w, const SDL_Event *ev);
void sg_win_click(SgWin *w);
// Whether the game should end. Asking forgets it.
bool sg_win_take_quit(SgWin *w);

// Shows `text` in a small window of its own, and waits until the player closes it. 0 without a display.
uint32_t sausage_sdl_tell(const uint8_t *title, size_t title_len, const uint8_t *text, size_t text_len);
// For a game that goes on. Writes `line` to stderr, and shows `text` over the game's window as sausage_sdl_tell does. 0 without
// a window, or where the video driver has no such thing, and then it does not wait.
uint32_t sausage_sdl_warn(const uint8_t *text, size_t text_len, const uint8_t *line, size_t line_len);
