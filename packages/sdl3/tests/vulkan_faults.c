// A Vulkan library in front of the real one that fails on demand, as drivers do when a window or a device is lost.
// lost_windows.ts builds it and has SDL load it by SDL_VULKAN_LIBRARY; lost_windows.c says when to fail and how.
//
// The few parts of Vulkan it needs are written out here, so that it builds without Vulkan's headers.
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>

typedef int32_t Result;
typedef void (*Fn)(void);
typedef Fn (*GetProc)(void *of, const char *name);
enum { OUT_OF_HOST_MEMORY = -1, OUT_OF_DEVICE_MEMORY = -2, DEVICE_LOST = -4, SURFACE_LOST = -1000000000, OUT_OF_DATE = -1000001004 };
typedef struct Capabilities { uint32_t min_images, max_images, width, height; } Capabilities; // of a surface; more follows

static const char *g_fault = "";
static int g_lost; // the surface there is
static GetProc g_instance_proc, g_device_proc;

__attribute__((visibility("default"))) void vulkan_fault(const char *name) { g_fault = name; }
static int is(const char *name) { return strcmp(g_fault, name) == 0; }

typedef Result (*Acquire)(void *, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t *);
typedef Result (*Make)(void *, const void *, const void *, uint64_t *); // vkCreateSwapchainKHR, vkCreateHeadlessSurfaceEXT
typedef Result (*Submit)(void *, uint32_t, const void *, uint64_t);
typedef Result (*Present)(void *, const void *);
typedef Result (*Wait)(void *, uint32_t, const uint64_t *, uint32_t, uint64_t);
typedef Result (*Idle)(void *);
typedef Result (*Ask)(void *, uint64_t, Capabilities *);
static Acquire r_acquire;
static Make r_swapchain, r_surface;
static Submit r_submit;
static Present r_present;
static Wait r_wait;
static Idle r_idle;
static Ask r_ask;

static Result acquire(void *device, uint64_t swapchain, uint64_t timeout, uint64_t semaphore, uint64_t fence, uint32_t *image) {
    // A null one goes on to the driver, to crash as it does for a player.
    if (swapchain && (is("no_rebuild") || is("minimised"))) return OUT_OF_DATE;
    if (swapchain && (is("surface") || is("no_surface"))) return g_lost = 1, SURFACE_LOST;
    if (is("device")) return DEVICE_LOST;
    return r_acquire(device, swapchain, timeout, semaphore, fence, image);
}
static Result make_swapchain(void *device, const void *info, const void *alloc, uint64_t *out) {
    return is("no_rebuild") ? OUT_OF_DEVICE_MEMORY : r_swapchain(device, info, alloc, out);
}
static Result make_surface(void *instance, const void *info, const void *alloc, uint64_t *out) {
    if (is("no_surface")) return OUT_OF_HOST_MEMORY;
    g_lost = 0;
    return r_surface(instance, info, alloc, out);
}
static Result submit(void *queue, uint32_t count, const void *infos, uint64_t fence) { return is("submit") || is("device") ? DEVICE_LOST : r_submit(queue, count, infos, fence); }
static Result present(void *queue, const void *info) {
    const Result r = r_present(queue, info);
    return is("present") ? DEVICE_LOST : r;
}
static Result wait(void *device, uint32_t count, const uint64_t *fences, uint32_t all, uint64_t timeout) { return is("device") ? DEVICE_LOST : r_wait(device, count, fences, all, timeout); }
static Result idle(void *device) { return is("device") ? DEVICE_LOST : r_idle(device); }
static Result ask(void *gpu, uint64_t surface, Capabilities *out) {
    if (g_lost) return SURFACE_LOST;
    const Result r = r_ask(gpu, surface, out);
    if (is("minimised")) out->width = out->height = 0; // as on Windows
    return r;
}

static Fn device_proc(void *device, const char *name);

static Fn in_front_of(const char *name, Fn real) {
    if (!real) return NULL;
#define FRONT(vk, type, kept, ours) if (strcmp(name, vk) == 0) { kept = (type)real; return (Fn)ours; }
    FRONT("vkGetDeviceProcAddr", GetProc, g_device_proc, device_proc)
    FRONT("vkAcquireNextImageKHR", Acquire, r_acquire, acquire)
    FRONT("vkCreateSwapchainKHR", Make, r_swapchain, make_swapchain)
    FRONT("vkCreateHeadlessSurfaceEXT", Make, r_surface, make_surface)
    FRONT("vkQueueSubmit", Submit, r_submit, submit)
    FRONT("vkQueuePresentKHR", Present, r_present, present)
    FRONT("vkWaitForFences", Wait, r_wait, wait)
    FRONT("vkDeviceWaitIdle", Idle, r_idle, idle)
    FRONT("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", Ask, r_ask, ask)
#undef FRONT
    return real;
}

static Fn device_proc(void *device, const char *name) { return in_front_of(name, g_device_proc(device, name)); }

__attribute__((visibility("default"))) Fn vkGetInstanceProcAddr(void *instance, const char *name) {
    if (!g_instance_proc) {
        void *real = dlopen("libvulkan.so.1", RTLD_NOW);
        g_instance_proc = real ? (GetProc)dlsym(real, "vkGetInstanceProcAddr") : NULL;
        if (!g_instance_proc) return NULL;
    }
    return in_front_of(name, g_instance_proc(instance, name));
}
