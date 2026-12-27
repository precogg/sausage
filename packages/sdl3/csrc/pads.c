#include "pads.h"

#include <math.h>
#include <string.h>

static const struct {
    SDL_GamepadButton pad;
    uint32_t button, ui;
} PAD_BUTTONS[] = {
    { SDL_GAMEPAD_BUTTON_SOUTH, BTN_SOUTH, UI_CONFIRM },
    { SDL_GAMEPAD_BUTTON_EAST, BTN_EAST, UI_CANCEL },
    { SDL_GAMEPAD_BUTTON_WEST, BTN_WEST, 0 },
    { SDL_GAMEPAD_BUTTON_NORTH, BTN_NORTH, 0 },
    { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, BTN_L1, 0 },
    { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, BTN_R1, 0 },
    { SDL_GAMEPAD_BUTTON_LEFT_STICK, BTN_L3, 0 },
    { SDL_GAMEPAD_BUTTON_RIGHT_STICK, BTN_R3, 0 },
    { SDL_GAMEPAD_BUTTON_BACK, BTN_SELECT, 0 },
    { SDL_GAMEPAD_BUTTON_START, BTN_START, UI_PAUSE },
    { SDL_GAMEPAD_BUTTON_DPAD_UP, BTN_UP, UI_UP },
    { SDL_GAMEPAD_BUTTON_DPAD_DOWN, BTN_DOWN, UI_DOWN },
    { SDL_GAMEPAD_BUTTON_DPAD_LEFT, BTN_LEFT, UI_LEFT },
    { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, BTN_RIGHT, UI_RIGHT },
};

// platform.DeviceFamily
enum { FAMILY_NONE, FAMILY_KEYBOARD, FAMILY_XBOX, FAMILY_PLAYSTATION, FAMILY_NINTENDO, FAMILY_STEAM_DECK, FAMILY_GENERIC, FAMILIES };

// What a virtual pad of a family says it is, for SDL to recognize like any other.
static const struct { uint16_t vendor, product; } MODELS[FAMILIES] = {
    [FAMILY_XBOX] = { 0x045e, 0x0b12 }, [FAMILY_PLAYSTATION] = { 0x054c, 0x0ce6 },
    [FAMILY_NINTENDO] = { 0x057e, 0x2009 }, [FAMILY_STEAM_DECK] = { 0x28de, 0x1205 },
};

static uint32_t family_of(SDL_Gamepad *pad) {
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return FAMILY_XBOX;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return FAMILY_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    case SDL_GAMEPAD_TYPE_GAMECUBE: return FAMILY_NINTENDO;
    case SDL_GAMEPAD_TYPE_STEAM: return FAMILY_STEAM_DECK; // the Steam Controller too: its buttons are named alike
    default: return FAMILY_GENERIC;
    }
}

static uint64_t fnv1a(uint64_t hash, const void *data, size_t len) {
    for (size_t i = 0; i < len; ++i) hash = (hash ^ ((const uint8_t *)data)[i]) * 0x100000001b3u;
    return hash;
}

// The same for the same pad, plugged in the same way. Two of one model without serial numbers cannot be told apart.
static uint64_t fingerprint_of(SDL_Gamepad *pad) {
    const SDL_GUID guid = SDL_GetJoystickGUID(SDL_GetGamepadJoystick(pad));
    const char *serial = SDL_GetGamepadSerial(pad);
    const uint16_t vendor = SDL_GetGamepadVendor(pad), product = SDL_GetGamepadProduct(pad);
    const uint8_t model[4] = { (uint8_t)vendor, (uint8_t)(vendor >> 8), (uint8_t)product, (uint8_t)(product >> 8) };
    uint64_t hash = fnv1a(0xcbf29ce484222325u, guid.data, sizeof(guid.data));
    if (serial) hash = fnv1a(hash, serial, strlen(serial));
    hash = fnv1a(hash, model, sizeof(model));
    return hash ? hash : 1; // 0 means unknown
}

SgPad *sg_pad_with_id(SgPads *p, uint32_t id) {
    for (int i = 0; i < SG_RAW_PADS; ++i)
        if (id && p->slots[i].gamepad && p->slots[i].id == id) return &p->slots[i];
    return NULL;
}

static void take_in(SgPads *p, SDL_JoystickID id) {
    SgPad *slot = NULL;
    for (int i = SG_RAW_PADS - 1; i >= 0; --i)
        if (!p->slots[i].gamepad) slot = &p->slots[i];
    if (!slot || sg_pad_with_id(p, id)) return;
    SDL_Gamepad *pad = SDL_OpenGamepad(id);
    if (!pad) return; // unplugged already
    *slot = (SgPad){ .gamepad = pad, .id = id, .family = family_of(pad), .fingerprint = fingerprint_of(pad) };
    for (int i = 0; i < SG_MAX_VIRTUAL_PADS; ++i) {
        const SgVirtualPad *v = &p->virtual_pads[i];
        if (v->joystick && v->has_identity && SDL_GetJoystickID(v->joystick) == id) slot->fingerprint = v->fingerprint;
    }
}

void sg_pads_sync(SgPads *p) {
    for (int i = 0; i < SG_RAW_PADS; ++i) {
        SgPad *pad = &p->slots[i];
        if (!pad->gamepad || SDL_GamepadConnected(pad->gamepad)) continue;
        SDL_CloseGamepad(pad->gamepad);
        *pad = (SgPad){ 0 };
    }
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i)
        // Headless runs must not depend on what is plugged into the machine.
        if (p->real || SDL_IsJoystickVirtual(ids[i])) take_in(p, ids[i]);
    SDL_free(ids);

    for (int seat = 0; seat < SG_SEATS; ++seat)
        if (p->no_seats || !sg_pad_with_id(p, p->seats[seat])) p->seats[seat] = 0;
    if (p->no_seats) return;
    for (int seat = 0; seat < SG_SEATS; ++seat) {
        if (p->seats[seat]) continue;
        // The one that has waited longest.
        for (int i = 0; i < SG_RAW_PADS; ++i) {
            const uint32_t id = p->slots[i].id;
            bool seated = id == 0;
            for (int k = 0; k < SG_SEATS; ++k) seated = seated || p->seats[k] == id;
            if (!seated && (!p->seats[seat] || id < p->seats[seat])) p->seats[seat] = id;
        }
        if (seat == 0) p->pad_plays = false;
    }
}

void sg_pads_close(SgPads *p) {
    for (int i = 0; i < SG_RAW_PADS; ++i)
        if (p->slots[i].gamepad) SDL_CloseGamepad(p->slots[i].gamepad);
    memset(p->slots, 0, sizeof(p->slots));
}

// --- what is held ---

static void read_stick(SDL_Gamepad *pad, SDL_GamepadAxis x_axis, float *x, float *y) {
    float sx = SDL_GetGamepadAxis(pad, x_axis) / 32767.0f;
    float sy = SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)(x_axis + 1)) / 32767.0f;
    if (sx * sx + sy * sy < 0.15f * 0.15f) return; // at rest: leave what the keyboard said
    *x = sx;
    *y = sy;
}

void sg_pad_read(SDL_Gamepad *pad, SgSeatInput *in) {
    float x = 0.0f, y = 0.0f;
    read_stick(pad, SDL_GAMEPAD_AXIS_LEFTX, &x, &y);
    in->ui_buttons |= (y < -0.5f ? UI_UP : 0) | (y > 0.5f ? UI_DOWN : 0) | (x < -0.5f ? UI_LEFT : 0) | (x > 0.5f ? UI_RIGHT : 0);
    if (x != 0.0f || y != 0.0f) {
        in->move_x = x;
        in->move_y = y;
    }
    read_stick(pad, SDL_GAMEPAD_AXIS_RIGHTX, &in->look_x, &in->look_y);
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000) in->buttons |= BTN_L2;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000) in->buttons |= BTN_R2;
    for (size_t i = 0; i < SDL_arraysize(PAD_BUTTONS); ++i) {
        if (!SDL_GetGamepadButton(pad, PAD_BUTTONS[i].pad)) continue;
        in->buttons |= PAD_BUTTONS[i].button;
        in->ui_buttons |= PAD_BUTTONS[i].ui;
    }
}

// Not when a worn stick only drifts.
bool sg_pad_used(const SgSeatInput *in) {
    return in->buttons || in->ui_buttons || fabsf(in->move_x) > 0.3f || fabsf(in->move_y) > 0.3f || fabsf(in->look_x) > 0.3f || fabsf(in->look_y) > 0.3f;
}

void sg_clamp_to_unit(float *x, float *y) {
    float len = sqrtf(*x * *x + *y * *y);
    if (len > 1.0f) {
        *x /= len;
        *y /= len;
    }
}

void sausage_sdl_seat_pads(uint64_t ctx, uint32_t on) {
    SgPads *p = sg_pads_of(ctx);
    p->no_seats = !on;
    sg_pads_sync(p);
}

uint32_t sausage_sdl_raw_pads(uint64_t ctx, SgRawPad *out, size_t out_len) {
    SgPads *p = sg_pads_of(ctx);
    SDL_UpdateGamepads();
    // The events stay for sausage_sdl_poll_input. Either call may be the first to hear of a pad.
    if (SDL_HasEvents(SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_REMOVED)) sg_pads_sync(p);
    uint32_t connected = 0;
    for (size_t i = 0; i < out_len; ++i) {
        out[i] = (SgRawPad){ 0 };
        const SgPad *pad = i < SG_RAW_PADS ? &p->slots[i] : NULL;
        if (!pad || !pad->gamepad) {
            if (pad) p->raw_ends[i] = (SgEnds){ 0 };
            continue;
        }
        SgSeatInput in = { 0 };
        sg_pad_read(pad->gamepad, &in);
        sg_clamp_to_unit(&in.move_x, &in.move_y);
        sg_clamp_to_unit(&in.look_x, &in.look_y);
        sg_hold_ends(p, &p->raw_ends[i], &in.ui_buttons);
        out[i] = (SgRawPad){
            .device_id = pad->id, .fingerprint = pad->fingerprint, .family = pad->family, .connected = 1,
            .move_x = in.move_x, .move_y = in.move_y, .look_x = in.look_x, .look_y = in.look_y, .buttons = in.buttons, .ui_buttons = in.ui_buttons,
        };
        ++connected;
    }
    return connected;
}

// --- virtual pads ---

static SgVirtualPad *virtual_pad(uint64_t ctx, uint32_t slot) {
    SgVirtualPad *v = slot - 1 < SG_MAX_VIRTUAL_PADS ? &sg_pads_of(ctx)->virtual_pads[slot - 1] : NULL;
    return v && v->joystick ? v : NULL;
}

static bool SDLCALL feel(void *userdata, Uint16 low, Uint16 high) {
    SgVirtualPad *v = userdata;
    v->felt.low = low / 65535.0f;
    v->felt.high = high / 65535.0f;
    return true;
}

static bool SDLCALL feel_triggers(void *userdata, Uint16 left, Uint16 right) {
    SgVirtualPad *v = userdata;
    v->felt.trig_l = left / 65535.0f;
    v->felt.trig_r = right / 65535.0f;
    return true;
}

static uint32_t attach(uint64_t ctx, uint32_t family, bool has_identity, uint64_t fingerprint) {
    SgPads *p = sg_pads_of(ctx);
    for (uint32_t i = 0; i < SG_MAX_VIRTUAL_PADS; ++i) {
        SgVirtualPad *v = &p->virtual_pads[i];
        if (v->joystick) continue;
        *v = (SgVirtualPad){ .has_identity = has_identity, .fingerprint = fingerprint };
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.vendor_id = MODELS[family].vendor;
        desc.product_id = MODELS[family].product;
        desc.name = "Sausage virtual pad";
        desc.userdata = v;
        desc.Rumble = feel;
        desc.RumbleTriggers = feel_triggers;
        v->joystick = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&desc));
        if (!v->joystick) return sg_fail("input.no_virtual_pad", "%s", SDL_GetError());
        const SgSeatInput rest = { 0 };
        sausage_sdl_pad_set(ctx, i + 1, &rest, 1);
        sg_pads_sync(p); // now, not at the next poll: opening a pad makes SDL forget triggers already held
        return i + 1;
    }
    return sg_fail("input.no_virtual_pad", "every virtual pad is attached already");
}

uint32_t sausage_sdl_pad_attach(uint64_t ctx) { return attach(ctx, FAMILY_GENERIC, false, 0); }

uint32_t sausage_sdl_pad_attach_as(uint64_t ctx, uint64_t fingerprint, uint32_t family) {
    if (family < FAMILY_XBOX || family >= FAMILIES) return sg_fail("input.bad_family", "a gamepad cannot be of this family");
    return attach(ctx, family, true, fingerprint);
}

void sausage_sdl_pad_set(uint64_t ctx, uint32_t slot, const SgSeatInput *state, size_t count) {
    const SgVirtualPad *v = virtual_pad(ctx, slot);
    if (!v || count == 0) return;
    const float sticks[] = { state->move_x, state->move_y, state->look_x, state->look_y };
    for (int i = 0; i < 4; ++i) SDL_SetJoystickVirtualAxis(v->joystick, i, (Sint16)(SDL_clamp(sticks[i], -1.0f, 1.0f) * 32767.0f));
    SDL_SetJoystickVirtualAxis(v->joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, state->buttons & BTN_L2 ? 32767 : -32768);
    SDL_SetJoystickVirtualAxis(v->joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, state->buttons & BTN_R2 ? 32767 : -32768);
    for (size_t i = 0; i < SDL_arraysize(PAD_BUTTONS); ++i)
        SDL_SetJoystickVirtualButton(v->joystick, PAD_BUTTONS[i].pad, (state->buttons & PAD_BUTTONS[i].button) != 0);
}

void sausage_sdl_pad_felt(uint64_t ctx, uint32_t slot, SgRumble *out, size_t out_len) {
    const SgVirtualPad *v = virtual_pad(ctx, slot);
    if (v && out_len) *out = v->felt;
}

void sausage_sdl_pad_detach(uint64_t ctx, uint32_t slot) {
    SgVirtualPad *v = virtual_pad(ctx, slot);
    if (!v) return;
    const SDL_JoystickID id = SDL_GetJoystickID(v->joystick);
    SDL_CloseJoystick(v->joystick);
    SDL_DetachVirtualJoystick(id);
    v->joystick = NULL;
}

void sg_hold_ends(const SgPads *p, SgEnds *e, uint32_t *ui) {
    const uint32_t ends = UI_CONFIRM | UI_CANCEL, raw = *ui & ends;
    if (p->hold_ends) {
        // As it was shown last, and what went down meanwhile for later.
        e->latched |= raw & ~e->was;
        *ui = (*ui & ~ends) | e->shown;
    } else {
        // A press that waited goes down now, if it is not shown as down already.
        *ui |= e->latched & ~e->shown;
        e->latched = 0;
        e->shown = *ui & ends;
    }
    e->was = raw;
}
