#pragma once
// Gamepads: up to 8 in raw slots, each as it is (ADR 0026), and the first four seats of an InputFrame for games that leave
// seating to the shim. haptics.c shakes them. Virtual pads are gamepads without hardware, which SDL reports as real ones.
#include "sdl3_shim.h"

#include <SDL3/SDL.h>

#define SG_MAX_VIRTUAL_PADS 8

// platform.BTN_* and platform.UI_*
enum {
    BTN_SOUTH = 1, BTN_EAST = 2, BTN_WEST = 4, BTN_NORTH = 8,
    BTN_L1 = 16, BTN_R1 = 32, BTN_L2 = 64, BTN_R2 = 128, BTN_L3 = 256, BTN_R3 = 512,
    BTN_SELECT = 1024, BTN_START = 2048,
    BTN_UP = 4096, BTN_DOWN = 8192, BTN_LEFT = 16384, BTN_RIGHT = 32768,
};
enum { UI_UP = 1, UI_DOWN = 2, UI_LEFT = 4, UI_RIGHT = 8, UI_CONFIRM = 16, UI_CANCEL = 32, UI_PAUSE = 64 };

typedef struct SgPad {
    SDL_Gamepad *gamepad; // NULL: the slot is empty
    uint32_t id;          // SDL_JoystickID, never used twice
    uint32_t family;      // platform.DeviceFamily
    uint64_t fingerprint;
    bool shaking;
} SgPad;

typedef struct SgVirtualPad {
    SDL_Joystick *joystick; // NULL: not attached
    bool has_identity;
    uint64_t fingerprint;
    SgRumble felt;
} SgVirtualPad;

// The confirm and cancel of a pad, held back while typed text still waits to come, so that they do not end what is being written
// before all of it is there. A press meanwhile comes once the text is through.
typedef struct SgEnds {
    uint32_t was, shown, latched;
} SgEnds;

typedef struct SgPads {
    bool real; // whether pads with hardware count too
    SgPad slots[SG_RAW_PADS];
    bool no_seats;            // somebody else seats them
    uint32_t seats[SG_SEATS]; // ids, 0 for none
    SgVirtualPad virtual_pads[SG_MAX_VIRTUAL_PADS]; // by slot - 1
    bool pad_plays;   // the first seat was last played with its pad, not with the keyboard and mouse
    bool hosts_seats; // `shake_ids` says who sits where, not `seats`
    uint32_t shake_ids[SG_SEATS];
    SgHapticsStats haptics;
    bool hold_ends; // typed text waits: see SgEnds
    SgEnds seat_ends[SG_SEATS], raw_ends[SG_RAW_PADS];
} SgPads;

// `ui` as the game may see it now: its confirm and cancel held back while `p->hold_ends`.
void sg_hold_ends(const SgPads *p, SgEnds *e, uint32_t *ui);

// Defined in sdl3_shim.c.
SgPads *sg_pads_of(uint64_t ctx);

// Lets go of pads that are gone and takes in new ones. A pad keeps its slot and its seat until it is unplugged.
void sg_pads_sync(SgPads *p);
void sg_pads_close(SgPads *p);
SgPad *sg_pad_with_id(SgPads *p, uint32_t id); // NULL for 0 and for what is gone
// Adds the pad to what `in` has already. A stick at rest changes nothing.
void sg_pad_read(SDL_Gamepad *pad, SgSeatInput *in);
bool sg_pad_used(const SgSeatInput *in);
void sg_clamp_to_unit(float *x, float *y);
