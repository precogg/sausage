#include "openxr_shim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What openxr_platform.h needs of Vulkan, so that no headers of Vulkan have to be installed. Only addresses and numbers go through here. */
typedef struct VkInstance_T *VkInstance;
typedef struct VkPhysicalDevice_T *VkPhysicalDevice;
typedef struct VkDevice_T *VkDevice;
#if UINTPTR_MAX > 0xffffffffu
typedef struct VkImage_T *VkImage;
#else
typedef uint64_t VkImage;
#endif
typedef struct VkInstanceCreateInfo VkInstanceCreateInfo;
typedef struct VkDeviceCreateInfo VkDeviceCreateInfo;
typedef struct VkAllocationCallbacks VkAllocationCallbacks;
typedef int32_t VkResult; /* an enum with negative values, which is an int for each compiler here */
typedef uint32_t VkFormat, VkImageCreateFlags, VkImageUsageFlags, VkFilter, VkSamplerMipmapMode, VkSamplerAddressMode, VkComponentSwizzle;
#if defined(_WIN32)
#define SX_VKAPI __stdcall
#else
#define SX_VKAPI
#endif
typedef void(SX_VKAPI *PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction(SX_VKAPI *PFN_vkGetInstanceProcAddr)(VkInstance instance, const char *name);

#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

/* How long to wait for an image. A frame is about 11 ms, so after this something is wrong, and the game has to go on. */
#define IMAGE_TIMEOUT_NS 200000000ll

enum { GRIP, AIM, TRIGGER, SQUEEZE, STICK, FIRST, SECOND, MENU, STICK_CLICK, FIRST_TOUCH, SECOND_TOUCH, STICK_TOUCH, TRIGGER_TOUCH, REST_TOUCH, HAPTIC, ACTIONS };

/* The images of a panel, and whether one of them is ours now, as for the eyes. */
typedef struct Panel {
    XrSwapchain chain;
    uint32_t width, height;
    uint32_t taken, waited, index;
    uint32_t given; /* one was given back since they were made, so there is something to show */
} Panel;

typedef struct Made {
    XrSession session;
    XrSpace play, head, grip[2], aim[2];
    XrReferenceSpaceType space;
    XrSwapchain chain;
    XrActionSet set;
    XrAction actions[ACTIONS];
    uint32_t width, height;
    uint32_t taken;  /* an image is acquired */
    uint32_t waited; /* and it is ours to draw to */
    uint32_t index;
    uint32_t running, begun;
    uint32_t given; /* one was given back in this frame */
    uint32_t has_eyes;
    XrFrameState frame;
    XrView eyes[2]; /* as the runtime gave them: `_frame_end` hands them back */
    Panel panels[SX_MOST_PANELS];
} Made;

typedef struct Headset {
    XrInstance instance;
    XrSystemId system;
    VkInstance vk_instance;
    VkPhysicalDevice vk_physical;
    VkDevice vk_device;
    PFN_vkGetInstanceProcAddr get_proc;
    uint32_t has_rates, has_local_floor;
    PFN_xrEnumerateDisplayRefreshRatesFB enumerate_rates;
    PFN_xrGetDisplayRefreshRateFB get_rate;
    PFN_xrRequestDisplayRefreshRateFB request_rate;
    XrPath hands[2];
    char fault[256];
    Made m;
} Headset;

void sausage_openxr_layout(uint32_t *out, size_t out_len) {
    const uint32_t sizes[] = {sizeof(SxRuntime), sizeof(SxMade), sizeof(SxFacts), sizeof(SxEvent), sizeof(SxFrame), sizeof(SxAt), sizeof(SxControls), sizeof(SxEye), sizeof(SxPanelMade), sizeof(SxQuad)};
    for (size_t i = 0; i < out_len && i < sizeof sizes / sizeof *sizes; ++i) out[i] = sizes[i];
}

static uint32_t length(const char *text, size_t most) {
    size_t n = 0;
    while (n < most && text[n]) ++n;
    return (uint32_t)n;
}

static Headset *of(uint64_t h) { return (Headset *)(uintptr_t)h; }

/* Notes the call, and says what its answer means. */
static uint32_t told(Headset *x, const char *call, XrResult r) {
    if (XR_SUCCEEDED(r)) return SX_FINE;
    char name[XR_MAX_RESULT_STRING_SIZE] = "";
    if (!x->instance || XR_FAILED(xrResultToString(x->instance, r, name))) {
        switch (r) { /* those that come before there is an instance to ask */
            case XR_ERROR_RUNTIME_UNAVAILABLE: strcpy(name, "XR_ERROR_RUNTIME_UNAVAILABLE"); break;
            case XR_ERROR_RUNTIME_FAILURE: strcpy(name, "XR_ERROR_RUNTIME_FAILURE"); break;
            case XR_ERROR_INITIALIZATION_FAILED: strcpy(name, "XR_ERROR_INITIALIZATION_FAILED"); break;
            case XR_ERROR_EXTENSION_NOT_PRESENT: strcpy(name, "XR_ERROR_EXTENSION_NOT_PRESENT"); break;
            case XR_ERROR_API_VERSION_UNSUPPORTED: strcpy(name, "XR_ERROR_API_VERSION_UNSUPPORTED"); break;
            case XR_ERROR_API_LAYER_NOT_PRESENT: strcpy(name, "XR_ERROR_API_LAYER_NOT_PRESENT"); break;
            case XR_ERROR_INSTANCE_LOST: strcpy(name, "XR_ERROR_INSTANCE_LOST"); break;
            default: snprintf(name, sizeof name, "XrResult %d", (int)r);
        }
    }
    snprintf(x->fault, sizeof x->fault, "%s: %s", call, name);
    switch (r) {
        case XR_ERROR_SESSION_LOST: return SX_SESSION_LOST;
        case XR_ERROR_INSTANCE_LOST: return SX_INSTANCE_LOST;
        case XR_ERROR_FORM_FACTOR_UNAVAILABLE: return SX_NO_HEADSET;
        case XR_ERROR_RUNTIME_UNAVAILABLE: return SX_NO_RUNTIME;
        default: return SX_FAILED;
    }
}
static uint32_t say(Headset *x, const char *what) {
    snprintf(x->fault, sizeof x->fault, "%s", what);
    return SX_FAILED;
}
#define TRY(call, ...)                                                                                                                       \
    do {                                                                                                                                     \
        const uint32_t status_ = told(x, #call, call(__VA_ARGS__));                                                                          \
        if (status_ != SX_FINE) return status_;                                                                                              \
    } while (0)

uint32_t sausage_openxr_fault(uint64_t h, uint8_t *out, size_t out_len) {
    if (!h) return 0;
    const size_t n = strlen(of(h)->fault);
    memcpy(out, of(h)->fault, n < out_len ? n : out_len);
    return (uint32_t)n;
}

/* --- the runtime --- */

static int has(const XrExtensionProperties *all, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; ++i)
        if (!strcmp(all[i].extensionName, name)) return 1;
    return 0;
}

static uint32_t connect(Headset *x, const uint8_t *name, size_t name_len, SxRuntime *out) {
    uint32_t n = 0;
    TRY(xrEnumerateInstanceExtensionProperties, NULL, 0, &n, NULL);
    XrExtensionProperties *all = calloc(n ? n : 1, sizeof *all);
    if (!all) return say(x, "no memory");
    for (uint32_t i = 0; i < n; ++i) all[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    const XrResult listed = xrEnumerateInstanceExtensionProperties(NULL, n, &n, all);
    const char *wanted[3];
    uint32_t count = 0;
    const int vulkan = has(all, n, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME);
    wanted[count++] = XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME;
    if ((x->has_rates = (uint32_t)has(all, n, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME))) wanted[count++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME;
    if ((x->has_local_floor = (uint32_t)has(all, n, XR_EXT_LOCAL_FLOOR_EXTENSION_NAME))) wanted[count++] = XR_EXT_LOCAL_FLOOR_EXTENSION_NAME;
    free(all);
    if (XR_FAILED(listed)) return told(x, "xrEnumerateInstanceExtensionProperties", listed);
    if (!vulkan) return say(x, "the runtime has no XR_KHR_vulkan_enable2");

    XrInstanceCreateInfo info = {XR_TYPE_INSTANCE_CREATE_INFO};
    /* All of 1.0 is in every runtime, and nothing later is needed. */
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 34);
    info.applicationInfo.applicationVersion = info.applicationInfo.engineVersion = 1;
    const size_t most = XR_MAX_APPLICATION_NAME_SIZE - 1;
    memcpy(info.applicationInfo.applicationName, name, name_len < most ? name_len : most);
    if (!name_len) strcpy(info.applicationInfo.applicationName, "game");
    strcpy(info.applicationInfo.engineName, "sausage");
    info.enabledExtensionCount = count;
    info.enabledExtensionNames = wanted;
    TRY(xrCreateInstance, &info, &x->instance);

    XrInstanceProperties p = {XR_TYPE_INSTANCE_PROPERTIES};
    TRY(xrGetInstanceProperties, x->instance, &p);
    out->version_major = XR_VERSION_MAJOR(p.runtimeVersion);
    out->version_minor = XR_VERSION_MINOR(p.runtimeVersion);
    out->version_patch = XR_VERSION_PATCH(p.runtimeVersion);
    out->name_len = length(p.runtimeName, sizeof out->name);
    memcpy(out->name, p.runtimeName, out->name_len);
    out->has_rates = x->has_rates;
    if (x->has_rates) {
        TRY(xrGetInstanceProcAddr, x->instance, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction *)&x->enumerate_rates);
        TRY(xrGetInstanceProcAddr, x->instance, "xrGetDisplayRefreshRateFB", (PFN_xrVoidFunction *)&x->get_rate);
        TRY(xrGetInstanceProcAddr, x->instance, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction *)&x->request_rate);
    }
    TRY(xrStringToPath, x->instance, "/user/hand/left", &x->hands[0]);
    TRY(xrStringToPath, x->instance, "/user/hand/right", &x->hands[1]);
    return SX_FINE;
}

static uint32_t find_system(Headset *x) {
    const XrSystemGetInfo info = {XR_TYPE_SYSTEM_GET_INFO, NULL, XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY};
    TRY(xrGetSystem, x->instance, &info, &x->system);
    return SX_FINE;
}

uint64_t sausage_openxr_open(const uint8_t *name, size_t name_len, SxRuntime *out, size_t out_len) {
    if (!out_len) return 0;
    memset(out, 0, sizeof *out);
    out->status = SX_FAILED;
    Headset *x = calloc(1, sizeof *x);
    if (!x) return 0;
    out->status = connect(x, name, name_len, out);
    if (out->status == SX_FINE) out->status = find_system(x);
    if (out->status == SX_FINE) {
        XrSystemProperties p = {XR_TYPE_SYSTEM_PROPERTIES};
        out->status = told(x, "xrGetSystemProperties", xrGetSystemProperties(x->instance, x->system, &p));
        out->system_len = length(p.systemName, sizeof out->system);
        memcpy(out->system, p.systemName, out->system_len);
    }
    return (uint64_t)(uintptr_t)x;
}

/* A function of Vulkan's, past the loader's own table. */
static PFN_vkVoidFunction vk(const Headset *x, const char *name) { return x->get_proc ? x->get_proc(x->vk_instance, name) : NULL; }

void sausage_openxr_close(uint64_t h) {
    Headset *x = of(h);
    if (!x) return;
    sausage_openxr_stop(h);
    if (x->vk_device) {
        void(SX_VKAPI * destroy)(VkDevice, const VkAllocationCallbacks *) = (void(SX_VKAPI *)(VkDevice, const VkAllocationCallbacks *))vk(x, "vkDestroyDevice");
        if (destroy) destroy(x->vk_device, NULL);
    }
    if (x->vk_instance) {
        void(SX_VKAPI * destroy)(VkInstance, const VkAllocationCallbacks *) = (void(SX_VKAPI *)(VkInstance, const VkAllocationCallbacks *))vk(x, "vkDestroyInstance");
        if (destroy) destroy(x->vk_instance, NULL);
    }
    if (x->instance) xrDestroyInstance(x->instance);
    free(x);
}

/* --- the GPU --- */

#define LOAD(type, name)                                                                                                                     \
    PFN_##type name = NULL;                                                                                                                  \
    TRY(xrGetInstanceProcAddr, x->instance, #type, (PFN_xrVoidFunction *)&name)

uint32_t sausage_openxr_vk_instance(uint64_t h, uint64_t get_proc, uint64_t info, uint64_t *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->instance || !get_proc || !info || !out_len) return SX_FAILED;
    if (x->vk_instance) return say(x, "there is a Vulkan instance already");
    LOAD(xrGetVulkanGraphicsRequirements2KHR, requirements);
    LOAD(xrCreateVulkanInstanceKHR, create);
    XrGraphicsRequirementsVulkan2KHR needs = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    TRY(requirements, x->instance, x->system, &needs);
    if (needs.minApiVersionSupported > XR_MAKE_VERSION(1, 3, 0xfff)) return say(x, "the runtime needs a later Vulkan than 1.3");
    x->get_proc = (PFN_vkGetInstanceProcAddr)(uintptr_t)get_proc;
    XrVulkanInstanceCreateInfoKHR make = {XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    make.systemId = x->system;
    make.pfnGetInstanceProcAddr = x->get_proc;
    make.vulkanCreateInfo = (const VkInstanceCreateInfo *)(uintptr_t)info;
    VkResult result = 0;
    TRY(create, x->instance, &make, &x->vk_instance, &result);
    if (result || !x->vk_instance) {
        snprintf(x->fault, sizeof x->fault, "vkCreateInstance: VkResult %d", (int)result);
        return SX_FAILED;
    }
    *out = (uint64_t)(uintptr_t)x->vk_instance;
    return SX_FINE;
}

uint32_t sausage_openxr_vk_physical(uint64_t h, uint64_t instance, uint64_t *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->instance || !instance || !out_len) return SX_FAILED;
    LOAD(xrGetVulkanGraphicsDevice2KHR, get);
    XrVulkanGraphicsDeviceGetInfoKHR info = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    info.systemId = x->system;
    info.vulkanInstance = (VkInstance)(uintptr_t)instance;
    TRY(get, x->instance, &info, &x->vk_physical);
    *out = (uint64_t)(uintptr_t)x->vk_physical;
    return SX_FINE;
}

uint32_t sausage_openxr_vk_device(uint64_t h, uint64_t get_proc, uint64_t physical, uint64_t info, uint64_t *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->instance || !get_proc || !physical || !info || !out_len) return SX_FAILED;
    if (x->vk_device) return say(x, "there is a Vulkan device already");
    LOAD(xrCreateVulkanDeviceKHR, create);
    XrVulkanDeviceCreateInfoKHR make = {XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    make.systemId = x->system;
    make.pfnGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(uintptr_t)get_proc;
    make.vulkanPhysicalDevice = (VkPhysicalDevice)(uintptr_t)physical;
    make.vulkanCreateInfo = (const VkDeviceCreateInfo *)(uintptr_t)info;
    VkResult result = 0;
    TRY(create, x->instance, &make, &x->vk_device, &result);
    if (result || !x->vk_device) {
        snprintf(x->fault, sizeof x->fault, "vkCreateDevice: VkResult %d", (int)result);
        return SX_FAILED;
    }
    *out = (uint64_t)(uintptr_t)x->vk_device;
    return SX_FINE;
}

/* --- a session --- */

static uint32_t make_space(Headset *x, XrReferenceSpaceType type, float y, XrSpace *out) {
    XrReferenceSpaceCreateInfo info = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    info.referenceSpaceType = type;
    info.poseInReferenceSpace.orientation.w = 1.0f;
    info.poseInReferenceSpace.position.y = y;
    TRY(xrCreateReferenceSpace, x->m.session, &info, out);
    return SX_FINE;
}

static uint32_t make_spaces(Headset *x, SxMade *out) {
    XrReferenceSpaceType types[32];
    uint32_t n = 0;
    TRY(xrEnumerateReferenceSpaces, x->m.session, 0, &n, NULL);
    if (n > 32) n = 32;
    TRY(xrEnumerateReferenceSpaces, x->m.session, n, &n, types);
    int stage = 0, floor = 0;
    for (uint32_t i = 0; i < n; ++i) {
        stage |= types[i] == XR_REFERENCE_SPACE_TYPE_STAGE;
        floor |= types[i] == XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT;
    }
    /* Without a floor of the runtime's, one is 1.5 m below where the head began. */
    x->m.space = stage ? XR_REFERENCE_SPACE_TYPE_STAGE : floor && x->has_local_floor ? XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT : XR_REFERENCE_SPACE_TYPE_LOCAL;
    out->space = stage ? SX_SPACE_STAGE : x->m.space == XR_REFERENCE_SPACE_TYPE_LOCAL ? SX_SPACE_LOCAL : SX_SPACE_LOCAL_FLOOR;
    const uint32_t s = make_space(x, x->m.space, out->space == SX_SPACE_LOCAL ? -1.5f : 0.0f, &x->m.play);
    return s != SX_FINE ? s : make_space(x, XR_REFERENCE_SPACE_TYPE_VIEW, 0.0f, &x->m.head);
}

/* `images` has room for SX_MOST_IMAGES. */
static uint32_t make_images(Headset *x, int64_t format, uint32_t width, uint32_t height, uint32_t layers, XrSwapchain *chain, uint64_t *images, uint32_t *count) {
    XrSwapchainCreateInfo info = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    /* To be copied from as well, for a screenshot or a window that shows what the player sees. */
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
    info.format = format;
    info.sampleCount = info.faceCount = info.mipCount = 1;
    info.width = width;
    info.height = height;
    info.arraySize = layers;
    TRY(xrCreateSwapchain, x->m.session, &info, chain);
    uint32_t n = 0;
    TRY(xrEnumerateSwapchainImages, *chain, 0, &n, NULL);
    if (!n || n > SX_MOST_IMAGES) return say(x, "the runtime has no or too many images for a picture");
    XrSwapchainImageVulkan2KHR all[SX_MOST_IMAGES];
    memset(all, 0, sizeof all);
    for (uint32_t i = 0; i < n; ++i) all[i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR;
    TRY(xrEnumerateSwapchainImages, *chain, n, &n, (XrSwapchainImageBaseHeader *)all);
    for (uint32_t i = 0; i < n; ++i) images[i] = (uint64_t)(uintptr_t)all[i].image;
    *count = n;
    return SX_FINE;
}

static uint32_t make_chain(Headset *x, const int64_t *formats, size_t formats_len, SxMade *out) {
    const XrViewConfigurationType stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    XrViewConfigurationView views[2] = {{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    uint32_t n = 0;
    TRY(xrEnumerateViewConfigurationViews, x->instance, x->system, stereo, 2, &n, views);
    if (n != 2) return say(x, "the headset has no two eyes");
    /* One image for both, so both are as large as the larger one. */
    XrSystemProperties p = {XR_TYPE_SYSTEM_PROPERTIES};
    TRY(xrGetSystemProperties, x->instance, x->system, &p);
    out->most_layers = p.graphicsProperties.maxLayerCount;
    out->most_width = p.graphicsProperties.maxSwapchainImageWidth;
    out->most_height = p.graphicsProperties.maxSwapchainImageHeight;
    uint32_t w = views[0].recommendedImageRectWidth, high = views[0].recommendedImageRectHeight;
    if (views[1].recommendedImageRectWidth > w) w = views[1].recommendedImageRectWidth;
    if (views[1].recommendedImageRectHeight > high) high = views[1].recommendedImageRectHeight;
    if (p.graphicsProperties.maxSwapchainImageWidth && w > p.graphicsProperties.maxSwapchainImageWidth) w = p.graphicsProperties.maxSwapchainImageWidth;
    if (p.graphicsProperties.maxSwapchainImageHeight && high > p.graphicsProperties.maxSwapchainImageHeight) high = p.graphicsProperties.maxSwapchainImageHeight;

    TRY(xrEnumerateSwapchainFormats, x->m.session, 0, &n, NULL);
    int64_t *offered = calloc(n ? n : 1, sizeof *offered);
    if (!offered) return say(x, "no memory");
    const XrResult listed = xrEnumerateSwapchainFormats(x->m.session, n, &n, offered);
    size_t pick = formats_len;
    for (size_t k = formats_len; k-- > 0;)
        for (uint32_t i = 0; i < n; ++i)
            if (offered[i] == formats[k]) pick = k;
    out->offered_count = n < 16 ? n : 16;
    memcpy(out->offered, offered, out->offered_count * sizeof *offered);
    free(offered);
    if (XR_FAILED(listed)) return told(x, "xrEnumerateSwapchainFormats", listed);
    if (pick == formats_len) {
        x->fault[0] = 0;
        return SX_FAILED;
    }
    out->format = (uint32_t)pick;

    const uint32_t made = make_images(x, formats[pick], w, high, 2, &x->m.chain, out->images, &out->image_count);
    if (made != SX_FINE) return made;
    out->width = x->m.width = w;
    out->height = x->m.height = high;
    return SX_FINE;
}

typedef struct Known {
    const char *name, *title;
    XrActionType type;
} Known;
static const Known KNOWN[ACTIONS] = {
    [GRIP] = {"grip", "Hand", XR_ACTION_TYPE_POSE_INPUT},
    [AIM] = {"aim", "Aim", XR_ACTION_TYPE_POSE_INPUT},
    [TRIGGER] = {"trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT},
    [SQUEEZE] = {"squeeze", "Grip button", XR_ACTION_TYPE_FLOAT_INPUT},
    [STICK] = {"stick", "Stick", XR_ACTION_TYPE_VECTOR2F_INPUT},
    [FIRST] = {"first", "A or X", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [SECOND] = {"second", "B or Y", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [MENU] = {"menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [STICK_CLICK] = {"stick_click", "Press the stick", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [FIRST_TOUCH] = {"first_touch", "Touch A or X", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [SECOND_TOUCH] = {"second_touch", "Touch B or Y", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [STICK_TOUCH] = {"stick_touch", "Touch the stick", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [TRIGGER_TOUCH] = {"trigger_touch", "Touch the trigger", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [REST_TOUCH] = {"rest_touch", "Touch the thumb rest", XR_ACTION_TYPE_BOOLEAN_INPUT},
    [HAPTIC] = {"haptic", "Shake", XR_ACTION_TYPE_VIBRATION_OUTPUT},
};

typedef struct Bound {
    int action;
    const char *path;
} Bound;
#define L "/user/hand/left/"
#define R "/user/hand/right/"
static const Bound TOUCH[] = {
    {GRIP, L "input/grip/pose"},            {GRIP, R "input/grip/pose"},            {AIM, L "input/aim/pose"},
    {AIM, R "input/aim/pose"},              {TRIGGER, L "input/trigger/value"},     {TRIGGER, R "input/trigger/value"},
    {SQUEEZE, L "input/squeeze/value"},     {SQUEEZE, R "input/squeeze/value"},     {STICK, L "input/thumbstick"},
    {STICK, R "input/thumbstick"},          {FIRST, L "input/x/click"},             {FIRST, R "input/a/click"},
    {SECOND, L "input/y/click"},            {SECOND, R "input/b/click"},            {MENU, L "input/menu/click"},
    {STICK_CLICK, L "input/thumbstick/click"}, {STICK_CLICK, R "input/thumbstick/click"}, {FIRST_TOUCH, L "input/x/touch"},
    {FIRST_TOUCH, R "input/a/touch"},       {SECOND_TOUCH, L "input/y/touch"},      {SECOND_TOUCH, R "input/b/touch"},
    {STICK_TOUCH, L "input/thumbstick/touch"}, {STICK_TOUCH, R "input/thumbstick/touch"}, {TRIGGER_TOUCH, L "input/trigger/touch"},
    {TRIGGER_TOUCH, R "input/trigger/touch"}, {REST_TOUCH, L "input/thumbrest/touch"}, {REST_TOUCH, R "input/thumbrest/touch"},
    {HAPTIC, L "output/haptic"},            {HAPTIC, R "output/haptic"},
};
static const Bound SIMPLE[] = {
    {GRIP, L "input/grip/pose"},       {GRIP, R "input/grip/pose"},       {AIM, L "input/aim/pose"},   {AIM, R "input/aim/pose"},   {TRIGGER, L "input/select/click"},
    {TRIGGER, R "input/select/click"}, {MENU, L "input/menu/click"},      {MENU, R "input/menu/click"}, {HAPTIC, L "output/haptic"}, {HAPTIC, R "output/haptic"},
};

static uint32_t suggest(Headset *x, const char *profile, const Bound *all, uint32_t n) {
    XrActionSuggestedBinding bindings[40];
    for (uint32_t i = 0; i < n; ++i) {
        bindings[i].action = x->m.actions[all[i].action];
        TRY(xrStringToPath, x->instance, all[i].path, &bindings[i].binding);
    }
    XrInteractionProfileSuggestedBinding info = {XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    TRY(xrStringToPath, x->instance, profile, &info.interactionProfile);
    info.countSuggestedBindings = n;
    info.suggestedBindings = bindings;
    TRY(xrSuggestInteractionProfileBindings, x->instance, &info);
    return SX_FINE;
}

static uint32_t make_actions(Headset *x) {
    XrActionSetCreateInfo set = {XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(set.actionSetName, "play");
    strcpy(set.localizedActionSetName, "Play");
    TRY(xrCreateActionSet, x->instance, &set, &x->m.set);
    for (int i = 0; i < ACTIONS; ++i) {
        XrActionCreateInfo info = {XR_TYPE_ACTION_CREATE_INFO};
        strcpy(info.actionName, KNOWN[i].name);
        strcpy(info.localizedActionName, KNOWN[i].title);
        info.actionType = KNOWN[i].type;
        info.countSubactionPaths = 2;
        info.subactionPaths = x->hands;
        TRY(xrCreateAction, x->m.set, &info, &x->m.actions[i]);
    }
    uint32_t s = suggest(x, "/interaction_profiles/oculus/touch_controller", TOUCH, sizeof TOUCH / sizeof *TOUCH);
    if (s == SX_FINE) s = suggest(x, "/interaction_profiles/khr/simple_controller", SIMPLE, sizeof SIMPLE / sizeof *SIMPLE);
    if (s != SX_FINE) return s;
    for (int hand = 0; hand < 2; ++hand) {
        XrActionSpaceCreateInfo info = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
        info.subactionPath = x->hands[hand];
        info.poseInActionSpace.orientation.w = 1.0f;
        info.action = x->m.actions[GRIP];
        TRY(xrCreateActionSpace, x->m.session, &info, &x->m.grip[hand]);
        info.action = x->m.actions[AIM];
        TRY(xrCreateActionSpace, x->m.session, &info, &x->m.aim[hand]);
    }
    XrSessionActionSetsAttachInfo attach = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &x->m.set;
    TRY(xrAttachSessionActionSets, x->m.session, &attach);
    return SX_FINE;
}

static uint32_t start(Headset *x, uint32_t queue_family, const int64_t *formats, size_t formats_len, SxMade *out) {
    /* After a loss the headset may be another one, or not be there yet. The Vulkan device stays, so it has to be the one that fits. */
    uint32_t s = find_system(x);
    if (s != SX_FINE) return s;
    LOAD(xrGetVulkanGraphicsRequirements2KHR, requirements);
    LOAD(xrGetVulkanGraphicsDevice2KHR, get);
    XrGraphicsRequirementsVulkan2KHR needs = {XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    TRY(requirements, x->instance, x->system, &needs);
    XrVulkanGraphicsDeviceGetInfoKHR which = {XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    which.systemId = x->system;
    which.vulkanInstance = x->vk_instance;
    VkPhysicalDevice physical = NULL;
    TRY(get, x->instance, &which, &physical);
    if (physical != x->vk_physical) return say(x, "the headset is on another GPU now: start the game again");

    XrGraphicsBindingVulkan2KHR gpu = {XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    gpu.instance = x->vk_instance;
    gpu.physicalDevice = x->vk_physical;
    gpu.device = x->vk_device;
    gpu.queueFamilyIndex = queue_family;
    XrSessionCreateInfo info = {XR_TYPE_SESSION_CREATE_INFO};
    info.next = &gpu;
    info.systemId = x->system;
    TRY(xrCreateSession, x->instance, &info, &x->m.session);
    s = make_spaces(x, out);
    if (s == SX_FINE) s = make_actions(x);
    return s == SX_FINE ? make_chain(x, formats, formats_len, out) : s;
}

uint32_t sausage_openxr_start(uint64_t h, uint32_t queue_family, const int64_t *formats, size_t formats_len, SxMade *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->vk_device || !out_len) return SX_FAILED;
    if (x->m.session) return say(x, "there is a session already");
    memset(out, 0, sizeof *out);
    const uint32_t s = start(x, queue_family, formats, formats_len, out);
    if (s != SX_FINE) sausage_openxr_stop(h);
    return s;
}

/* A runtime gives work of its own to the queue when it takes an image, which nobody else can wait for. */
static void wait_for_queue(Headset *x) {
    if (!x->m.session || !x->vk_device) return;
    VkResult(SX_VKAPI * wait)(VkDevice) = (VkResult(SX_VKAPI *)(VkDevice))vk(x, "vkDeviceWaitIdle");
    if (wait) (void)wait(x->vk_device);
}

void sausage_openxr_stop(uint64_t h) {
    Headset *x = of(h);
    if (!x) return;
    Made *m = &x->m;
    wait_for_queue(x);
    for (int i = 0; i < SX_MOST_PANELS; ++i)
        if (m->panels[i].chain) xrDestroySwapchain(m->panels[i].chain);
    if (m->chain) xrDestroySwapchain(m->chain);
    for (int i = 0; i < 2; ++i) {
        if (m->grip[i]) xrDestroySpace(m->grip[i]);
        if (m->aim[i]) xrDestroySpace(m->aim[i]);
    }
    if (m->head) xrDestroySpace(m->head);
    if (m->play) xrDestroySpace(m->play);
    if (m->session) xrDestroySession(m->session);
    /* Its actions would go with the set, but the validation layer does not know that, and takes the next ones for these. */
    for (int i = 0; i < ACTIONS; ++i)
        if (m->actions[i]) xrDestroyAction(m->actions[i]);
    if (m->set) xrDestroyActionSet(m->set);
    memset(m, 0, sizeof *m);
}

uint32_t sausage_openxr_facts(uint64_t h, SxFacts *out, size_t out_len) {
    Headset *x = of(h);
    if (!out_len) return SX_FAILED;
    memset(out, 0, sizeof *out);
    if (!x || !x->m.session) return SX_FAILED;
    if (x->has_rates) {
        float all[64];
        uint32_t n = 0;
        if (XR_SUCCEEDED(x->enumerate_rates(x->m.session, 64, &n, all))) {
            out->rate_count = n < SX_MOST_RATES ? n : SX_MOST_RATES;
            memcpy(out->rates, all + (n - out->rate_count), out->rate_count * sizeof *all); /* they rise, and the fast ones matter */
        }
        if (XR_FAILED(x->get_rate(x->m.session, &out->rate))) out->rate = 0.0f;
    }
    XrExtent2Df bounds = {0};
    if (x->m.space == XR_REFERENCE_SPACE_TYPE_STAGE && xrGetReferenceSpaceBoundsRect(x->m.session, x->m.space, &bounds) == XR_SUCCESS) {
        out->bounds_x = bounds.width;
        out->bounds_z = bounds.height;
    }
    return SX_FINE;
}

uint32_t sausage_openxr_set_rate(uint64_t h, float hz) {
    Headset *x = of(h);
    if (!x || !x->m.session) return SX_FAILED;
    if (!x->has_rates) return say(x, "the runtime has no XR_FB_display_refresh_rate");
    TRY(x->request_rate, x->m.session, hz);
    return SX_FINE;
}

/* --- what happens --- */

uint32_t sausage_openxr_events(uint64_t h, SxEvent *out, size_t out_len, uint32_t *status, size_t status_len) {
    Headset *x = of(h);
    if (!x || !status_len || !x->instance) return 0;
    *status = SX_FINE;
    uint32_t n = 0;
    while (n < out_len) {
        XrEventDataBuffer e = {XR_TYPE_EVENT_DATA_BUFFER};
        const XrResult r = xrPollEvent(x->instance, &e);
        if (r == XR_EVENT_UNAVAILABLE) break;
        if (XR_FAILED(r)) {
            *status = told(x, "xrPollEvent", r);
            break;
        }
        SxEvent *to = &out[n];
        memset(to, 0, sizeof *to);
        switch (e.type) {
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
                const XrEventDataSessionStateChanged *s = (const XrEventDataSessionStateChanged *)&e;
                if (s->session != x->m.session) continue; /* of one that is gone */
                to->kind = SX_EVENT_STATE;
                to->state = (uint32_t)s->state;
                break;
            }
            case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING: to->kind = SX_EVENT_INSTANCE_LOSS; break;
            case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
                const XrEventDataReferenceSpaceChangePending *s = (const XrEventDataReferenceSpaceChangePending *)&e;
                if (s->session != x->m.session || s->referenceSpaceType != x->m.space) continue;
                to->kind = SX_EVENT_RECENTER;
                to->time = s->changeTime;
                break;
            }
            case XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB: to->kind = SX_EVENT_RATE; break;
            case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED: to->kind = SX_EVENT_BINDINGS; break;
            case XR_TYPE_EVENT_DATA_EVENTS_LOST:
                to->kind = SX_EVENT_LOST;
                to->state = ((const XrEventDataEventsLost *)&e)->lostEventCount;
                break;
            default: continue;
        }
        ++n;
    }
    return n;
}

uint32_t sausage_openxr_begin_session(uint64_t h) {
    Headset *x = of(h);
    if (!x || !x->m.session) return SX_FAILED;
    const XrSessionBeginInfo info = {XR_TYPE_SESSION_BEGIN_INFO, NULL, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO};
    TRY(xrBeginSession, x->m.session, &info);
    x->m.running = 1;
    return SX_FINE;
}

uint32_t sausage_openxr_end_session(uint64_t h) {
    Headset *x = of(h);
    if (!x || !x->m.session) return SX_FAILED;
    if (!x->m.running) return SX_FINE;
    x->m.running = x->m.begun = 0;
    TRY(xrEndSession, x->m.session);
    return SX_FINE;
}

uint32_t sausage_openxr_request_exit(uint64_t h) {
    Headset *x = of(h);
    if (!x || !x->m.session) return SX_FAILED;
    TRY(xrRequestExitSession, x->m.session);
    return SX_FINE;
}

/* --- a frame --- */

uint32_t sausage_openxr_frame_wait(uint64_t h, SxFrame *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || !x->m.running || !out_len) return SX_FAILED;
    x->m.frame = (XrFrameState){XR_TYPE_FRAME_STATE};
    TRY(xrWaitFrame, x->m.session, NULL, &x->m.frame);
    *out = (SxFrame){x->m.frame.predictedDisplayTime, x->m.frame.predictedDisplayPeriod, x->m.frame.shouldRender == XR_TRUE, 0};
    return SX_FINE;
}

uint32_t sausage_openxr_frame_begin(uint64_t h) {
    Headset *x = of(h);
    if (!x || !x->m.session || !x->m.running) return SX_FAILED;
    x->m.has_eyes = x->m.given = 0;
    TRY(xrBeginFrame, x->m.session, NULL);
    x->m.begun = 1;
    return SX_FINE;
}

static SxPose pose_of(XrPosef p) { return (SxPose){p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w}; }

static uint32_t flags_of(XrSpaceLocationFlags f) {
    const XrSpaceLocationFlags valid = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    const XrSpaceLocationFlags tracked = XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    return (f & valid) != valid ? 0u : (f & tracked) == tracked ? SX_VALID | SX_TRACKED : SX_VALID;
}

static uint32_t at(Headset *x, XrTime time, SxAt *out) {
    XrSpaceLocation where = {XR_TYPE_SPACE_LOCATION};
    TRY(xrLocateSpace, x->m.head, x->m.play, time, &where);
    out->head_flags = flags_of(where.locationFlags);
    out->head = pose_of(where.pose);
    for (int i = 0; i < 2; ++i) {
        SxHandAt *to = &out->hands[i];
        XrSpaceVelocity moves = {XR_TYPE_SPACE_VELOCITY};
        where = (XrSpaceLocation){XR_TYPE_SPACE_LOCATION, &moves};
        TRY(xrLocateSpace, x->m.grip[i], x->m.play, time, &where);
        to->grip_flags = flags_of(where.locationFlags);
        to->grip = pose_of(where.pose);
        const XrSpaceVelocityFlags both = XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
        if ((moves.velocityFlags & both) == both) {
            to->grip_flags |= SX_MOVES | (to->grip_flags & SX_TRACKED ? SX_MOVES_TRACKED : 0u);
            to->vx = moves.linearVelocity.x, to->vy = moves.linearVelocity.y, to->vz = moves.linearVelocity.z;
            to->wx = moves.angularVelocity.x, to->wy = moves.angularVelocity.y, to->wz = moves.angularVelocity.z;
        }
        where = (XrSpaceLocation){XR_TYPE_SPACE_LOCATION};
        TRY(xrLocateSpace, x->m.aim[i], x->m.play, time, &where);
        to->aim_flags = flags_of(where.locationFlags);
        to->aim = pose_of(where.pose);
    }
    return SX_FINE;
}

static uint32_t is_down(Headset *x, int action, int hand, uint32_t *bits, uint32_t bit) {
    const XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO, NULL, x->m.actions[action], x->hands[hand]};
    XrActionStateBoolean s = {XR_TYPE_ACTION_STATE_BOOLEAN};
    TRY(xrGetActionStateBoolean, x->m.session, &info, &s);
    if (s.isActive && s.currentState) *bits |= bit << (16 * hand);
    return SX_FINE;
}
static uint32_t how_far(Headset *x, int action, int hand, float *out) {
    const XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO, NULL, x->m.actions[action], x->hands[hand]};
    XrActionStateFloat s = {XR_TYPE_ACTION_STATE_FLOAT};
    TRY(xrGetActionStateFloat, x->m.session, &info, &s);
    *out = s.isActive ? s.currentState : 0.0f;
    return SX_FINE;
}

static uint32_t read_controls(Headset *x, SxControls *out) {
    const XrActiveActionSet active = {x->m.set, XR_NULL_PATH};
    XrActionsSyncInfo sync = {XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    const XrResult r = xrSyncActions(x->m.session, &sync);
    if (r == XR_SESSION_NOT_FOCUSED) return SX_FINE;
    if (XR_FAILED(r)) return told(x, "xrSyncActions", r);
    out->focused = 1;
    static const struct { int action; uint32_t bit, touch; } BUTTONS[] = {
        {FIRST, SX_BUTTON_FIRST, 0}, {SECOND, SX_BUTTON_SECOND, 0}, {MENU, SX_BUTTON_MENU, 0}, {STICK_CLICK, SX_BUTTON_STICK, 0},
        {FIRST_TOUCH, SX_BUTTON_FIRST, 1}, {SECOND_TOUCH, SX_BUTTON_SECOND, 1}, {STICK_TOUCH, SX_BUTTON_STICK, 1}, {TRIGGER_TOUCH, SX_BUTTON_TRIGGER, 1}, {REST_TOUCH, SX_BUTTON_REST, 1},
    };
    uint32_t s = SX_FINE;
    for (int hand = 0; hand < 2; ++hand) {
        for (size_t i = 0; i < sizeof BUTTONS / sizeof *BUTTONS && s == SX_FINE; ++i) s = is_down(x, BUTTONS[i].action, hand, BUTTONS[i].touch ? &out->touches : &out->buttons, BUTTONS[i].bit);
        if (s == SX_FINE) s = how_far(x, TRIGGER, hand, &out->trigger[hand]);
        if (s == SX_FINE) s = how_far(x, SQUEEZE, hand, &out->squeeze[hand]);
        if (s != SX_FINE) return s;
        const XrActionStateGetInfo info = {XR_TYPE_ACTION_STATE_GET_INFO, NULL, x->m.actions[STICK], x->hands[hand]};
        XrActionStateVector2f v = {XR_TYPE_ACTION_STATE_VECTOR2F};
        TRY(xrGetActionStateVector2f, x->m.session, &info, &v);
        if (v.isActive) out->stick_x[hand] = v.currentState.x, out->stick_y[hand] = v.currentState.y;
    }
    return SX_FINE;
}

uint32_t sausage_openxr_sample(uint64_t h, const int64_t *times, size_t times_len, SxAt *out, size_t out_len, SxControls *controls, size_t controls_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || !controls_len || out_len < times_len) return SX_FAILED;
    memset(out, 0, out_len * sizeof *out);
    memset(controls, 0, sizeof *controls);
    uint32_t s = read_controls(x, controls);
    for (size_t i = 0; i < times_len && s == SX_FINE; ++i) s = at(x, times[i], &out[i]);
    return s;
}

uint32_t sausage_openxr_eyes(uint64_t h, SxEye *out, size_t out_len, uint32_t *flags, size_t flags_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || !x->m.begun || out_len < 2 || !flags_len) return SX_FAILED;
    *flags = 0;
    XrViewLocateInfo info = {XR_TYPE_VIEW_LOCATE_INFO};
    info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    info.displayTime = x->m.frame.predictedDisplayTime;
    info.space = x->m.play;
    XrViewState state = {XR_TYPE_VIEW_STATE};
    for (int i = 0; i < 2; ++i) x->m.eyes[i] = (XrView){XR_TYPE_VIEW};
    uint32_t n = 0;
    x->m.has_eyes = 0;
    TRY(xrLocateViews, x->m.session, &info, &state, 2, &n, x->m.eyes);
    const XrViewStateFlags valid = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    const XrViewStateFlags tracked = XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
    for (int i = 0; i < 2; ++i) {
        const XrView *v = &x->m.eyes[i];
        out[i] = (SxEye){pose_of(v->pose), v->fov.angleLeft, v->fov.angleRight, v->fov.angleUp, v->fov.angleDown};
    }
    if (n != 2 || (state.viewStateFlags & valid) != valid) return SX_FINE;
    *flags = (state.viewStateFlags & tracked) == tracked ? SX_VALID | SX_TRACKED : SX_VALID;
    x->m.has_eyes = 1;
    return SX_FINE;
}

uint32_t sausage_openxr_image_take(uint64_t h, uint32_t *index, size_t index_len) {
    Headset *x = of(h);
    if (!x || !x->m.chain || !index_len) return SX_FAILED;
    Made *m = &x->m;
    if (!m->taken) {
        TRY(xrAcquireSwapchainImage, m->chain, NULL, &m->index);
        m->taken = 1;
    }
    if (!m->waited) {
        const XrSwapchainImageWaitInfo info = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, NULL, IMAGE_TIMEOUT_NS};
        const XrResult r = xrWaitSwapchainImage(m->chain, &info);
        if (r == XR_TIMEOUT_EXPIRED) return SX_TIMEOUT;
        if (XR_FAILED(r)) return told(x, "xrWaitSwapchainImage", r);
        m->waited = 1;
    }
    *index = m->index;
    return SX_FINE;
}

uint32_t sausage_openxr_image_give(uint64_t h) {
    Headset *x = of(h);
    if (!x || !x->m.chain) return SX_FAILED;
    if (!x->m.waited) return SX_FINE;
    x->m.taken = x->m.waited = 0;
    TRY(xrReleaseSwapchainImage, x->m.chain, NULL);
    x->m.given = 1;
    return SX_FINE;
}

uint32_t sausage_openxr_panel_make(uint64_t h, uint32_t slot, uint32_t width, uint32_t height, int64_t format, SxPanelMade *out, size_t out_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || slot >= SX_MOST_PANELS || !out_len) return SX_FAILED;
    Panel *p = &x->m.panels[slot];
    if (p->chain) return say(x, "the panel has images already");
    memset(out, 0, sizeof *out);
    const uint32_t s = make_images(x, format, width, height, 1, &p->chain, out->images, &out->image_count);
    p->width = width;
    p->height = height;
    if (s != SX_FINE) {
        if (p->chain) xrDestroySwapchain(p->chain);
        memset(p, 0, sizeof *p);
    }
    return s;
}

void sausage_openxr_panel_drop(uint64_t h, uint32_t slot) {
    Headset *x = of(h);
    if (!x || slot >= SX_MOST_PANELS || !x->m.panels[slot].chain) return;
    wait_for_queue(x);
    xrDestroySwapchain(x->m.panels[slot].chain);
    memset(&x->m.panels[slot], 0, sizeof x->m.panels[slot]);
}

static uint32_t panel_take(Headset *x, Panel *p, XrDuration timeout) {
    if (!p->chain) return SX_FAILED;
    if (!p->taken) {
        TRY(xrAcquireSwapchainImage, p->chain, NULL, &p->index);
        p->taken = 1;
    }
    if (p->waited) return SX_FINE;
    const XrSwapchainImageWaitInfo info = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, NULL, timeout};
    const XrResult r = xrWaitSwapchainImage(p->chain, &info);
    if (r == XR_TIMEOUT_EXPIRED) return SX_TIMEOUT;
    if (XR_FAILED(r)) return told(x, "xrWaitSwapchainImage", r);
    p->waited = 1;
    return SX_FINE;
}

static uint32_t panel_give(Headset *x, Panel *p) {
    if (!p->waited) return SX_FINE;
    p->taken = p->waited = 0;
    TRY(xrReleaseSwapchainImage, p->chain, NULL);
    p->given = 1;
    return SX_FINE;
}

static int is_lost(uint32_t status) { return status == SX_SESSION_LOST || status == SX_INSTANCE_LOST; }

uint32_t sausage_openxr_panels_take(uint64_t h, const uint32_t *slots, size_t slots_len, uint32_t *status, size_t status_len, uint32_t *index, size_t index_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || status_len < slots_len || index_len < slots_len) return SX_FAILED;
    XrDuration left = IMAGE_TIMEOUT_NS;
    uint32_t worst = SX_FINE;
    for (size_t i = 0; i < slots_len; ++i) {
        status[i] = slots[i] < SX_MOST_PANELS ? panel_take(x, &x->m.panels[slots[i]], left) : (uint32_t)SX_FAILED;
        index[i] = status[i] == SX_FINE ? x->m.panels[slots[i]].index : 0;
        if (status[i] == SX_TIMEOUT) left = 0;
        if (is_lost(status[i])) worst = status[i];
    }
    return worst;
}

uint32_t sausage_openxr_panels_give(uint64_t h, const uint32_t *slots, size_t slots_len, uint32_t *status, size_t status_len) {
    Headset *x = of(h);
    if (!x || !x->m.session || status_len < slots_len) return SX_FAILED;
    uint32_t worst = SX_FINE;
    for (size_t i = 0; i < slots_len; ++i) {
        status[i] = slots[i] < SX_MOST_PANELS ? panel_give(x, &x->m.panels[slots[i]]) : (uint32_t)SX_FAILED;
        if (is_lost(status[i])) worst = status[i];
    }
    return worst;
}

static XrPosef to_pose(SxPose p) { return (XrPosef){{p.qx, p.qy, p.qz, p.qw}, {p.px, p.py, p.pz}}; }

uint32_t sausage_openxr_frame_end(uint64_t h, uint32_t with_eyes, const SxQuad *quads, size_t quads_len) {
    Headset *x = of(h);
    if (!x || !x->m.session) return SX_FAILED;
    Made *m = &x->m;
    if (!m->begun) return SX_FINE;
    m->begun = 0;
    XrCompositionLayerProjectionView views[2];
    memset(views, 0, sizeof views);
    for (uint32_t i = 0; i < 2; ++i) {
        views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        views[i].pose = m->eyes[i].pose;
        views[i].fov = m->eyes[i].fov;
        views[i].subImage.swapchain = m->chain;
        views[i].subImage.imageRect.extent.width = (int32_t)m->width;
        views[i].subImage.imageRect.extent.height = (int32_t)m->height;
        views[i].subImage.imageArrayIndex = i;
    }
    XrCompositionLayerProjection eyes = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    eyes.space = m->play;
    eyes.viewCount = 2;
    eyes.views = views;
    const XrCompositionLayerBaseHeader *layers[1 + SX_MOST_PANELS] = {(const XrCompositionLayerBaseHeader *)&eyes};
    uint32_t n = 1;
    XrCompositionLayerQuad panels[SX_MOST_PANELS];
    memset(panels, 0, sizeof panels);
    for (size_t i = 0; i < quads_len && n <= SX_MOST_PANELS; ++i) {
        const SxQuad *q = &quads[i];
        if (q->slot >= SX_MOST_PANELS || !m->panels[q->slot].given) continue;
        const Panel *p = &m->panels[q->slot];
        XrCompositionLayerQuad *l = &panels[n - 1];
        l->type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        /* Without the flag for straight alpha, as the colors are multiplied already. */
        l->layerFlags = q->see_through ? XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT : 0;
        l->space = q->of_head ? m->head : m->play;
        l->eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        l->subImage.swapchain = p->chain;
        l->subImage.imageRect.extent.width = (int32_t)p->width;
        l->subImage.imageRect.extent.height = (int32_t)p->height;
        l->pose = to_pose(q->pose);
        l->size.width = q->width;
        l->size.height = q->height;
        layers[n++] = (const XrCompositionLayerBaseHeader *)l;
    }
    XrFrameEndInfo info = {XR_TYPE_FRAME_END_INFO};
    info.displayTime = m->frame.predictedDisplayTime;
    info.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if (with_eyes && m->has_eyes && m->given) {
        info.layerCount = n;
        info.layers = layers;
    }
    TRY(xrEndFrame, m->session, &info);
    return SX_FINE;
}

uint32_t sausage_openxr_pulse(uint64_t h, uint32_t hand, float strength, float hz, float seconds) {
    Headset *x = of(h);
    if (!x || !x->m.session || hand > 1) return SX_FAILED;
    const XrHapticActionInfo which = {XR_TYPE_HAPTIC_ACTION_INFO, NULL, x->m.actions[HAPTIC], x->hands[hand]};
    if (strength <= 0.0f) {
        TRY(xrStopHapticFeedback, x->m.session, &which);
        return SX_FINE;
    }
    XrHapticVibration v = {XR_TYPE_HAPTIC_VIBRATION};
    v.amplitude = strength;
    v.frequency = hz; /* 0 is XR_FREQUENCY_UNSPECIFIED */
    v.duration = seconds > 0.0f ? (XrDuration)((double)seconds * 1e9) : XR_MIN_HAPTIC_DURATION;
    TRY(xrApplyHapticFeedback, x->m.session, &which, (const XrHapticBaseHeader *)&v);
    return SX_FINE;
}
