/*
 * A headset over the Khronos loader of OpenXR, for packages/openxr (ADR 0121).
 *
 * A handle is what `sausage_openxr_open` gave; 0 is none, and every call answers it with SX_FAILED. Call all of it from one thread, which is
 * the one that submits to the GPU: OpenXR uses the queue inside of `sausage_openxr_start`, `_frame_begin`, `_frame_end`, `_image_take`,
 * `_image_give`, `_panel_make`, `_panel_drop`, `_panels_take`, `_panels_give` and `_stop`.
 *
 * Nothing here decides anything: the states, the order of a frame and what is valid are the Blood side's. Lengths are in metres, angles in
 * radians, times in nanoseconds of the runtime's clock.
 */
#ifndef SAUSAGE_OPENXR_SHIM_H
#define SAUSAGE_OPENXR_SHIM_H

#include <stddef.h>
#include <stdint.h>

enum {
    SX_FINE = 0,
    SX_FAILED = 1,        /* `sausage_openxr_fault` has the call and its answer */
    SX_SESSION_LOST = 2,  /* make a new one */
    SX_INSTANCE_LOST = 3, /* and with it all else */
    SX_TIMEOUT = 4,
    SX_NO_HEADSET = 5,    /* there is a runtime, but no headset is there now */
    SX_NO_RUNTIME = 6
};
enum { SX_MOST_IMAGES = 16, SX_MOST_TICKS = 16, SX_MOST_RATES = 8, SX_MOST_EVENTS = 32 };

/* The size of each struct below, in this order, to compare with Blood's. */
void sausage_openxr_layout(uint32_t *out, size_t out_len);

typedef struct SxRuntime {
    uint32_t status;
    uint32_t version_major, version_minor, version_patch;
    uint32_t has_rates; /* the runtime can change its refresh rate */
    uint32_t name_len, system_len;
    uint8_t name[128];   /* of the runtime */
    uint8_t system[256]; /* of the headset */
} SxRuntime;

/* Connects to the runtime, and finds the headset. The handle is there also when this fails, to ask why; close it all the same. */
uint64_t sausage_openxr_open(const uint8_t *name, size_t name_len, SxRuntime *out, size_t out_len);
/* Everything that is left, the Vulkan device and instance last. */
void sausage_openxr_close(uint64_t h);
/* The last call that failed and its answer, as text. How long it is; copies what fits. */
uint32_t sausage_openxr_fault(uint64_t h, uint8_t *out, size_t out_len);

/* --- the GPU. `info` is the address of a VkInstanceCreateInfo or a VkDeviceCreateInfo, and `get_proc` that of vkGetInstanceProcAddr --- */
uint32_t sausage_openxr_vk_instance(uint64_t h, uint64_t get_proc, uint64_t info, uint64_t *out, size_t out_len);
uint32_t sausage_openxr_vk_physical(uint64_t h, uint64_t instance, uint64_t *out, size_t out_len);
uint32_t sausage_openxr_vk_device(uint64_t h, uint64_t get_proc, uint64_t physical, uint64_t info, uint64_t *out, size_t out_len);

/* --- a session with its spaces, images and actions, of which there is one at most --- */
enum { SX_SPACE_STAGE = 1, SX_SPACE_LOCAL_FLOOR = 2, SX_SPACE_LOCAL = 3 };
typedef struct SxMade {
    uint32_t width, height, image_count;
    uint32_t format; /* which of `formats` */
    uint32_t space;  /* SX_SPACE_* */
    uint32_t offered_count;
    uint32_t most_layers;             /* of a frame, the eyes among them; 0 when the runtime does not say */
    uint32_t most_width, most_height; /* of an image; 0 when the runtime does not say */
    int64_t offered[16]; /* the formats that the runtime has, for when none fits */
    uint64_t images[SX_MOST_IMAGES];
} SxMade;
/* `formats` are VkFormat, the best one first. SX_FAILED with `offered_count` above 0 and an empty fault when the runtime has none of them. */
uint32_t sausage_openxr_start(uint64_t h, uint32_t queue_family, const int64_t *formats, size_t formats_len, SxMade *out, size_t out_len);
/* Destroys all that `_start` made, whatever state it is in. No work on the images may be left. */
void sausage_openxr_stop(uint64_t h);

typedef struct SxFacts {
    float rate; /* 0 when the runtime does not say */
    uint32_t rate_count;
    float rates[SX_MOST_RATES];
    float bounds_x, bounds_z; /* 0 without a boundary */
} SxFacts;
uint32_t sausage_openxr_facts(uint64_t h, SxFacts *out, size_t out_len);
uint32_t sausage_openxr_set_rate(uint64_t h, float hz);

/* --- what happens --- */
enum { SX_EVENT_STATE = 1, SX_EVENT_INSTANCE_LOSS = 2, SX_EVENT_RECENTER = 3, SX_EVENT_RATE = 4, SX_EVENT_BINDINGS = 5, SX_EVENT_LOST = 6 };
typedef struct SxEvent {
    uint32_t kind;
    uint32_t state; /* XrSessionState, or for SX_EVENT_LOST how many events were lost */
    int64_t time;   /* of SX_EVENT_RECENTER, from when on */
} SxEvent;
/* How many there were, at most `out_len`; call it again while it is full. `status` has one number. */
uint32_t sausage_openxr_events(uint64_t h, SxEvent *out, size_t out_len, uint32_t *status, size_t status_len);
uint32_t sausage_openxr_begin_session(uint64_t h);
uint32_t sausage_openxr_end_session(uint64_t h);
/* Asks the runtime to end the session: it answers with its states. */
uint32_t sausage_openxr_request_exit(uint64_t h);

/* --- a frame --- */
typedef struct SxFrame {
    int64_t time;   /* when it will be seen */
    int64_t period; /* from one frame to the next */
    uint32_t should_render;
    uint32_t reserved;
} SxFrame;
uint32_t sausage_openxr_frame_wait(uint64_t h, SxFrame *out, size_t out_len);
uint32_t sausage_openxr_frame_begin(uint64_t h);

typedef struct SxPose {
    float px, py, pz, qx, qy, qz, qw;
} SxPose;
enum { SX_VALID = 1, SX_TRACKED = 2, SX_MOVES = 4, SX_MOVES_TRACKED = 8 };
typedef struct SxHandAt {
    uint32_t grip_flags, aim_flags;
    SxPose grip, aim;
    float vx, vy, vz, wx, wy, wz; /* with SX_MOVES of the grip */
} SxHandAt;
/* Where everything is at one moment. */
typedef struct SxAt {
    uint32_t head_flags;
    uint32_t reserved;
    SxPose head;
    SxHandAt hands[2];
} SxAt;
/* What is pressed. All 0 unless the session has the focus. */
typedef struct SxControls {
    uint32_t focused;
    uint32_t buttons; /* SX_BUTTON_* of the left hand, and shifted by 16 of the right one */
    uint32_t touches;
    float trigger[2], squeeze[2], stick_x[2], stick_y[2]; /* +y is up, as OpenXR has it */
} SxControls;
enum { SX_BUTTON_FIRST = 1, SX_BUTTON_SECOND = 2, SX_BUTTON_MENU = 4, SX_BUTTON_STICK = 8, SX_BUTTON_TRIGGER = 16, SX_BUTTON_REST = 32 };
/* Reads the controls once, and where everything is at each of `times`. */
uint32_t sausage_openxr_sample(uint64_t h, const int64_t *times, size_t times_len, SxAt *out, size_t out_len, SxControls *controls, size_t controls_len);

typedef struct SxEye {
    SxPose pose;
    float left, right, up, down;
} SxEye;
/* Both eyes at the time of the frame, and SX_VALID | SX_TRACKED of them in `flags`. They are kept as they are for `_frame_end`. */
uint32_t sausage_openxr_eyes(uint64_t h, SxEye *out, size_t out_len, uint32_t *flags, size_t flags_len);

/* The next image, once the runtime has let go of it. SX_TIMEOUT when that takes too long: the same one is waited for again by the next call. */
uint32_t sausage_openxr_image_take(uint64_t h, uint32_t *index, size_t index_len);
/* Gives it back, drawn to or not. Without one that was waited for it does nothing. */
uint32_t sausage_openxr_image_give(uint64_t h);
/* --- panels, which the compositor lays over the eyes ---
 *
 * Each has a chain of images of its own in a slot, 0 to SX_MOST_PANELS - 1, which `_stop` destroys too. */
enum { SX_MOST_PANELS = 15 };
typedef struct SxPanelMade {
    uint32_t image_count;
    uint32_t reserved;
    uint64_t images[SX_MOST_IMAGES];
} SxPanelMade;
/* Images with one layer, in an empty slot. `format` is one that `_start` chose. After a failure the slot is empty. */
uint32_t sausage_openxr_panel_make(uint64_t h, uint32_t slot, uint32_t width, uint32_t height, int64_t format, SxPanelMade *out, size_t out_len);
/* Destroys them. No work on them may be left, except the runtime's own, which is waited for. */
void sausage_openxr_panel_drop(uint64_t h, uint32_t slot);
/* The next image of each slot of `slots`, as `_image_take`. `status` has SX_* of each, and `index` which image it is. All of them together
 * wait no longer than one does. Gives the worst that happened to the session: SX_FINE also when a slot failed by itself. */
uint32_t sausage_openxr_panels_take(uint64_t h, const uint32_t *slots, size_t slots_len, uint32_t *status, size_t status_len, uint32_t *index, size_t index_len);
/* Gives back all that were waited for, drawn to or not. `status` is of each. */
uint32_t sausage_openxr_panels_give(uint64_t h, const uint32_t *slots, size_t slots_len, uint32_t *status, size_t status_len);

typedef struct SxQuad {
    uint32_t slot;
    uint32_t of_head;     /* the pose is told from the head, and not from the play space */
    uint32_t see_through; /* the image has colors that are multiplied with its alpha */
    SxPose pose;
    float width, height;
} SxQuad;
/* Ends the frame that began, with the last image that was given back and the eyes of `_eyes`, or with nothing. `quads` lie over the eyes, the
 * last one on top, each with the last image that its slot gave back; without eyes there are none. */
uint32_t sausage_openxr_frame_end(uint64_t h, uint32_t with_eyes, const SxQuad *quads, size_t quads_len);

/* `strength` 0 stops. `seconds` 0 is the shortest pulse. */
uint32_t sausage_openxr_pulse(uint64_t h, uint32_t hand, float strength, float hz, float seconds);

#endif
