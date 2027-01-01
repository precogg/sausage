// An OpenXR API layer for tools/openxr.test.ts, between packages/openxr and a real runtime. It writes each call down, one line of JSON each,
// to the file that CALLS_OUT names, and does what Monado's simulated devices never do, as CALLS_PLAY says:
//
//     CALLS_PLAY="30:visible 40:focused 50:stopping 60:loss 70:lost=xrEndFrame"
//
// The number is the frame, as xrWaitFrame counts them over all sessions, and 0 is before the first. What is played:
//     visible, focused, synchronized   the state of the session, as the system's menu or another game changes it
//     stopping         the headset is taken off: after xrEndSession it is idle for 3 polls, and then ready again
//     loss             the session is about to be lost; away=N too: then the headset is gone for N calls of xrGetSystem
//     lost=CALL        CALL says that the session is lost, once; fails=CALL says XR_ERROR_RUNTIME_FAILURE, once. panel:CALL is one of a
//                      swapchain with one layer, which is a panel's
//     ended            the instance is about to be lost
//     hidden, shown    from here on shouldRender is false, and no longer
//     blind, seeing    from here on nobody knows where the head is, and no longer
//     broken, whole    from here on the head is at NaN although it is said to be valid, and no longer
//     late             xrWaitSwapchainImage has no image in time, once
//     recenter         the play space lies elsewhere from the next frame but one on
//     dropped          events were lost
//     late_panel       the same of a swapchain with one layer, which is a panel's
//     layers=N         the runtime composes N layers and no more
//     unorm            the runtime has only formats of 8 bits that do not take linear light
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>

static PFN_xrGetInstanceProcAddr next;
static XrInstance the_instance;
static XrSession the_session;
static XrSpace head;
static XrActionSet set;
static FILE *out;
static long frame;
static int unfocused, hidden, blind, broken, late, late_panel, unorm, away, most_layers;
static int resting; /* ours: the runtime thinks that the session goes on */
static char lost[64], fails[64];
static XrEventDataBuffer waiting[32];
static int first, count;
static XrTime shown_at, recenter_at;
static XrDuration period;

#define SAY(...) do { if (!out && getenv("CALLS_OUT")) out = fopen(getenv("CALLS_OUT"), "a"); if (out) { fprintf(out, __VA_ARGS__); fflush(out); } } while (0)
#define TOLD(name, r) SAY("{\"call\":\"" name "\",\"frame\":%ld,\"result\":%d}\n", frame, (int)(r))

static PFN_xrVoidFunction find(const char *name) {
    PFN_xrVoidFunction f = NULL;
    next(the_instance, name, &f);
    if (!f) abort();
    return f;
}
#define NEXT(name) ((PFN_##name)find(#name))

static void tell(const void *event, size_t size) {
    XrEventDataBuffer *e = &waiting[(first + count++) % 32];
    memset(e, 0, sizeof *e);
    memcpy(e, event, size);
}
static void tell_state(XrSessionState state) {
    const XrEventDataSessionStateChanged e = {XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED, NULL, the_session, state, shown_at};
    tell(&e, sizeof e);
}

// What is due at this frame.
static void play(void) {
    static long done = -1;
    if (done >= frame) return;
    done = frame;
    const char *all = getenv("CALLS_PLAY");
    for (const char *p = all ? all : ""; *p;) {
        char what[64] = "";
        long at = 0;
        int used = 0;
        if (sscanf(p, " %ld:%63s%n", &at, what, &used) < 2) break;
        p += used;
        if (at != frame) continue;
        SAY("{\"played\":\"%s\",\"frame\":%ld}\n", what, frame);
        if (!strcmp(what, "visible")) unfocused = 1, tell_state(XR_SESSION_STATE_VISIBLE);
        else if (!strcmp(what, "focused")) unfocused = 0, tell_state(XR_SESSION_STATE_FOCUSED);
        else if (!strcmp(what, "synchronized")) unfocused = 1, tell_state(XR_SESSION_STATE_SYNCHRONIZED);
        else if (!strcmp(what, "stopping")) resting = 1, unfocused = 1, tell_state(XR_SESSION_STATE_VISIBLE), tell_state(XR_SESSION_STATE_SYNCHRONIZED), tell_state(XR_SESSION_STATE_STOPPING);
        else if (!strcmp(what, "loss")) tell_state(XR_SESSION_STATE_LOSS_PENDING);
        else if (!strncmp(what, "away=", 5)) away = atoi(what + 5);
        else if (!strncmp(what, "lost=", 5)) strcpy(lost, what + 5);
        else if (!strncmp(what, "fails=", 6)) strcpy(fails, what + 6);
        else if (!strcmp(what, "ended")) { const XrEventDataInstanceLossPending e = {XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING, NULL, shown_at}; tell(&e, sizeof e); }
        else if (!strcmp(what, "dropped")) { const XrEventDataEventsLost e = {XR_TYPE_EVENT_DATA_EVENTS_LOST, NULL, 7}; tell(&e, sizeof e); }
        else if (!strcmp(what, "recenter")) {
            XrEventDataReferenceSpaceChangePending e = {XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING, NULL, the_session, XR_REFERENCE_SPACE_TYPE_STAGE, shown_at + 2 * period, XR_FALSE, {{0, 0, 0, 1}, {0, 0, 0}}};
            recenter_at = e.changeTime;
            SAY("{\"recenter\":%lld}\n", (long long)recenter_at);
            tell(&e, sizeof e);
        }
        else if (!strcmp(what, "hidden")) hidden = 1;
        else if (!strcmp(what, "shown")) hidden = 0;
        else if (!strcmp(what, "blind")) blind = 1;
        else if (!strcmp(what, "seeing")) blind = 0;
        else if (!strcmp(what, "broken")) broken = 1;
        else if (!strcmp(what, "whole")) broken = 0;
        else if (!strcmp(what, "late")) late = 1;
        else if (!strcmp(what, "late_panel")) late_panel = 1;
        else if (!strncmp(what, "layers=", 7)) most_layers = atoi(what + 7);
        else if (!strcmp(what, "unorm")) unorm = 1;
        else { fprintf(stderr, "openxr_calls: nobody knows how to play %s\n", what); abort(); }
    }
}

// The answer of a call that is to go wrong now, which then never reaches the runtime.
static XrResult wrong(const char *call) {
    if (!strcmp(lost, call)) return lost[0] = 0, XR_ERROR_SESSION_LOST;
    if (!strcmp(fails, call)) return fails[0] = 0, XR_ERROR_RUNTIME_FAILURE;
    return XR_SUCCESS;
}
#define GO(name, ...)                                     \
    XrResult r = wrong(#name);                            \
    if (r == XR_SUCCESS) r = NEXT(name)(__VA_ARGS__)

static XrResult XRAPI_CALL calls_xrDestroyInstance(XrInstance i) { TOLD("xrDestroyInstance", 0); return NEXT(xrDestroyInstance)(i); }
static XrResult XRAPI_CALL calls_xrGetSystem(XrInstance i, const XrSystemGetInfo *info, XrSystemId *id) {
    play();
    XrResult r = XR_ERROR_FORM_FACTOR_UNAVAILABLE;
    if (away > 0) --away; else r = NEXT(xrGetSystem)(i, info, id);
    TOLD("xrGetSystem", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrGetSystemProperties(XrInstance i, XrSystemId id, XrSystemProperties *p) {
    play();
    GO(xrGetSystemProperties, i, id, p);
    if (most_layers) p->graphicsProperties.maxLayerCount = (uint32_t)most_layers;
    TOLD("xrGetSystemProperties", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrCreateSession(XrInstance i, const XrSessionCreateInfo *info, XrSession *s) {
    GO(xrCreateSession, i, info, s);
    the_session = *s;
    first = count = unfocused = resting = 0;
    TOLD("xrCreateSession", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrDestroySession(XrSession s) { const XrResult r = NEXT(xrDestroySession)(s); TOLD("xrDestroySession", r); the_session = XR_NULL_HANDLE; return r; }
static XrResult XRAPI_CALL calls_xrBeginSession(XrSession s, const XrSessionBeginInfo *info) {
    XrResult r = XR_SUCCESS;
    if (resting) {
        resting = unfocused = 0;
        tell_state(XR_SESSION_STATE_SYNCHRONIZED), tell_state(XR_SESSION_STATE_VISIBLE), tell_state(XR_SESSION_STATE_FOCUSED);
    } else r = NEXT(xrBeginSession)(s, info);
    TOLD("xrBeginSession", r);
    return r;
}
static int idle_for;
static XrResult XRAPI_CALL calls_xrEndSession(XrSession s) {
    XrResult r = XR_SUCCESS;
    if (resting) tell_state(XR_SESSION_STATE_IDLE), idle_for = 3; else r = NEXT(xrEndSession)(s);
    TOLD("xrEndSession", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrRequestExitSession(XrSession s) { GO(xrRequestExitSession, s); TOLD("xrRequestExitSession", r); return r; }

static XrResult XRAPI_CALL calls_xrPollEvent(XrInstance i, XrEventDataBuffer *e) {
    play();
    XrResult r = XR_SUCCESS;
    if (count) { *e = waiting[first]; first = (first + 1) % 32; --count; }
    else if (idle_for > 0 && --idle_for == 0) { tell_state(XR_SESSION_STATE_READY); r = XR_EVENT_UNAVAILABLE; }
    else r = NEXT(xrPollEvent)(i, e);
    if (r == XR_SUCCESS && e->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) SAY("{\"state\":%d,\"frame\":%ld}\n", (int)((XrEventDataSessionStateChanged *)e)->state, frame);
    return r;
}

static XrResult XRAPI_CALL calls_xrEnumerateSwapchainFormats(XrSession s, uint32_t room, uint32_t *n, int64_t *formats) {
    if (!unorm) return NEXT(xrEnumerateSwapchainFormats)(s, room, n, formats);
    *n = 2;
    if (room >= 2) formats[0] = 37, formats[1] = 44; /* R8G8B8A8_UNORM, B8G8R8A8_UNORM */
    return XR_SUCCESS;
}
// Each swapchain has a number, and those with one layer are panels'.
static struct { XrSwapchain it; int id, panel; } chains[64];
static int chain_count;
static int chain(XrSwapchain c) { for (int i = 63; i >= 0; --i) if (chains[i].it == c) return i; return 0; }
#define TOLD_CHAIN(name, r, c, index) SAY("{\"call\":\"" name "\",\"frame\":%ld,\"result\":%d,\"chain\":%d,\"panel\":%d,\"index\":%d}\n", frame, (int)(r), chains[chain(c)].id, chains[chain(c)].panel, (int)(index))
// What goes wrong with a panel alone.
#define GO_CHAIN(name, c, ...)                                                          \
    XrResult r = chains[chain(c)].panel ? wrong("panel:" #name) : XR_SUCCESS;            \
    if (r == XR_SUCCESS) r = wrong(#name);                                              \
    if (r == XR_SUCCESS) r = NEXT(name)(__VA_ARGS__)
static XrResult XRAPI_CALL calls_xrCreateSwapchain(XrSession s, const XrSwapchainCreateInfo *c, XrSwapchain *to) {
    XrResult r = c->arraySize == 1 ? wrong("panel:xrCreateSwapchain") : XR_SUCCESS;
    if (r == XR_SUCCESS) r = wrong("xrCreateSwapchain");
    if (r == XR_SUCCESS) r = NEXT(xrCreateSwapchain)(s, c, to);
    if (r == XR_SUCCESS) {
        int i = 0;
        while (i < 63 && chains[i].it) ++i;
        chains[i].it = *to, chains[i].id = ++chain_count, chains[i].panel = c->arraySize == 1;
    }
    SAY("{\"call\":\"xrCreateSwapchain\",\"frame\":%ld,\"result\":%d,\"chain\":%d,\"format\":%lld,\"layers\":%u,\"samples\":%u,\"width\":%u,\"height\":%u}\n", frame, (int)r, r == XR_SUCCESS ? chain_count : 0, (long long)c->format, c->arraySize, c->sampleCount, c->width, c->height);
    return r;
}
static XrResult XRAPI_CALL calls_xrDestroySwapchain(XrSwapchain c) { const XrResult r = NEXT(xrDestroySwapchain)(c); TOLD_CHAIN("xrDestroySwapchain", r, c, 0); chains[chain(c)].it = XR_NULL_HANDLE; return r; }
static XrResult XRAPI_CALL calls_xrCreateReferenceSpace(XrSession s, const XrReferenceSpaceCreateInfo *c, XrSpace *to) {
    GO(xrCreateReferenceSpace, s, c, to);
    if (c->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW) head = *to;
    TOLD("xrCreateReferenceSpace", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrCreateActionSpace(XrSession s, const XrActionSpaceCreateInfo *c, XrSpace *to) { GO(xrCreateActionSpace, s, c, to); TOLD("xrCreateActionSpace", r); return r; }
static XrResult XRAPI_CALL calls_xrDestroySpace(XrSpace s) { const XrResult r = NEXT(xrDestroySpace)(s); TOLD("xrDestroySpace", r); return r; }
static XrResult XRAPI_CALL calls_xrCreateActionSet(XrInstance i, const XrActionSetCreateInfo *c, XrActionSet *to) { GO(xrCreateActionSet, i, c, to); set = *to; TOLD("xrCreateActionSet", r); return r; }
static XrResult XRAPI_CALL calls_xrDestroyActionSet(XrActionSet s) { const XrResult r = NEXT(xrDestroyActionSet)(s); TOLD("xrDestroyActionSet", r); return r; }

static XrResult XRAPI_CALL calls_xrSyncActions(XrSession s, const XrActionsSyncInfo *info) {
    XrResult r = wrong("xrSyncActions");
    if (r == XR_SUCCESS) r = unfocused ? XR_SESSION_NOT_FOCUSED : NEXT(xrSyncActions)(s, info);
    TOLD("xrSyncActions", r);
    return r;
}
static XrResult XRAPI_CALL calls_xrApplyHapticFeedback(XrSession s, const XrHapticActionInfo *info, const XrHapticBaseHeader *h) {
    GO(xrApplyHapticFeedback, s, info, h);
    const XrHapticVibration *v = (const XrHapticVibration *)h;
    SAY("{\"call\":\"xrApplyHapticFeedback\",\"frame\":%ld,\"result\":%d,\"ms\":%lld,\"hz\":%g,\"strength\":%g}\n", frame, (int)r, (long long)(v->duration / 1000000), v->frequency, v->amplitude);
    return r;
}

static XrResult XRAPI_CALL calls_xrWaitFrame(XrSession s, const XrFrameWaitInfo *info, XrFrameState *f) {
    ++frame;
    play();
    GO(xrWaitFrame, s, info, f);
    if (hidden) f->shouldRender = XR_FALSE;
    if (XR_SUCCEEDED(r)) shown_at = f->predictedDisplayTime, period = f->predictedDisplayPeriod;
    SAY("{\"call\":\"xrWaitFrame\",\"frame\":%ld,\"result\":%d,\"time\":%lld,\"render\":%d}\n", frame, (int)r, (long long)f->predictedDisplayTime, (int)f->shouldRender);
    return r;
}
static XrResult XRAPI_CALL calls_xrBeginFrame(XrSession s, const XrFrameBeginInfo *info) { GO(xrBeginFrame, s, info); TOLD("xrBeginFrame", r); return r; }

static XrResult XRAPI_CALL calls_xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation *to) {
    GO(xrLocateSpace, space, base, time, to);
    if (space != head) return r;
    if (blind) to->locationFlags = 0;
    if (broken) to->pose.position.x = NAN;
    SAY("{\"call\":\"xrLocateSpace\",\"frame\":%ld,\"result\":%d,\"time\":%lld,\"flags\":%d}\n", frame, (int)r, (long long)time, (int)to->locationFlags);
    return r;
}

// As many digits as a float has, so that the same eye is the same text.
static void say_eye(const char *before, XrPosef p, XrFovf f) {
    SAY("%s[%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g]", before, p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w, f.angleLeft, f.angleRight, f.angleUp, f.angleDown);
}
static XrResult XRAPI_CALL calls_xrLocateViews(XrSession s, const XrViewLocateInfo *info, XrViewState *state, uint32_t room, uint32_t *n, XrView *views) {
    GO(xrLocateViews, s, info, state, room, n, views);
    if (blind) state->viewStateFlags = 0;
    SAY("{\"call\":\"xrLocateViews\",\"frame\":%ld,\"result\":%d,\"time\":%lld,\"flags\":%d,\"eyes\":", frame, (int)r, (long long)info->displayTime, (int)state->viewStateFlags);
    if (XR_SUCCEEDED(r) && room >= 2 && !broken) { say_eye("[", views[0].pose, views[0].fov); say_eye(",", views[1].pose, views[1].fov); SAY("]}\n"); } else SAY("[]}\n");
    if (broken && room) views[0].pose.position.x = NAN;
    return r;
}

static XrResult XRAPI_CALL calls_xrAcquireSwapchainImage(XrSwapchain c, const XrSwapchainImageAcquireInfo *info, uint32_t *index) { GO_CHAIN(xrAcquireSwapchainImage, c, c, info, index); TOLD_CHAIN("xrAcquireSwapchainImage", r, c, XR_SUCCEEDED(r) ? *index : 0); return r; }
static XrResult XRAPI_CALL calls_xrWaitSwapchainImage(XrSwapchain c, const XrSwapchainImageWaitInfo *info) {
    int *const is_late = chains[chain(c)].panel ? &late_panel : &late;
    XrResult r = *is_late ? XR_TIMEOUT_EXPIRED : XR_SUCCESS;
    if (r == XR_SUCCESS && chains[chain(c)].panel) r = wrong("panel:xrWaitSwapchainImage");
    if (r == XR_SUCCESS) r = wrong("xrWaitSwapchainImage");
    if (r == XR_SUCCESS) r = NEXT(xrWaitSwapchainImage)(c, info);
    *is_late = 0;
    TOLD_CHAIN("xrWaitSwapchainImage", r, c, 0);
    return r;
}
static XrResult XRAPI_CALL calls_xrReleaseSwapchainImage(XrSwapchain c, const XrSwapchainImageReleaseInfo *info) { GO_CHAIN(xrReleaseSwapchainImage, c, c, info); TOLD_CHAIN("xrReleaseSwapchainImage", r, c, 0); return r; }

static XrResult XRAPI_CALL calls_xrEndFrame(XrSession s, const XrFrameEndInfo *e) {
    GO(xrEndFrame, s, e);
    SAY("{\"call\":\"xrEndFrame\",\"frame\":%ld,\"result\":%d,\"time\":%lld,\"layers\":%u,\"eyes\":[", frame, (int)r, (long long)e->displayTime, e->layerCount);
    for (uint32_t i = 0; i < e->layerCount; ++i) {
        const XrCompositionLayerProjection *l = (const XrCompositionLayerProjection *)e->layers[i];
        for (uint32_t k = 0; l->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && k < l->viewCount; ++k) say_eye(k ? "," : "", l->views[k].pose, l->views[k].fov);
    }
    SAY("],\"slices\":[");
    for (uint32_t i = 0; i < e->layerCount; ++i) {
        const XrCompositionLayerProjection *l = (const XrCompositionLayerProjection *)e->layers[i];
        for (uint32_t k = 0; l->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION && k < l->viewCount; ++k) SAY("%s%u", k ? "," : "", l->views[k].subImage.imageArrayIndex);
    }
    SAY("],\"quads\":[");
    for (uint32_t i = 0, n = 0; i < e->layerCount; ++i) {
        const XrCompositionLayerQuad *q = (const XrCompositionLayerQuad *)e->layers[i];
        if (q->type != XR_TYPE_COMPOSITION_LAYER_QUAD) continue;
        const XrPosef p = q->pose;
        SAY("%s{\"at\":%u,\"chain\":%d,\"of_head\":%d,\"flags\":%d,\"both\":%d,\"slice\":%u,\"pose\":[%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g],\"size\":[%.9g,%.9g],\"px\":[%d,%d,%d,%d]}", n++ ? "," : "", i, chains[chain(q->subImage.swapchain)].id,
            q->space == head, (int)q->layerFlags, q->eyeVisibility == XR_EYE_VISIBILITY_BOTH, q->subImage.imageArrayIndex, p.position.x, p.position.y, p.position.z, p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w,
            q->size.width, q->size.height, q->subImage.imageRect.offset.x, q->subImage.imageRect.offset.y, q->subImage.imageRect.extent.width, q->subImage.imageRect.extent.height);
    }
    SAY("]}\n");
    return r;
}

static XrResult XRAPI_CALL proc(XrInstance i, const char *name, PFN_xrVoidFunction *f) {
#define OURS(n) if (!strcmp(name, #n)) return *f = (PFN_xrVoidFunction)calls_##n, XR_SUCCESS
    OURS(xrDestroyInstance); OURS(xrGetSystem); OURS(xrGetSystemProperties); OURS(xrCreateSession); OURS(xrDestroySession); OURS(xrBeginSession); OURS(xrEndSession); OURS(xrRequestExitSession);
    OURS(xrPollEvent); OURS(xrEnumerateSwapchainFormats); OURS(xrCreateSwapchain); OURS(xrDestroySwapchain); OURS(xrCreateReferenceSpace); OURS(xrCreateActionSpace); OURS(xrDestroySpace);
    OURS(xrCreateActionSet); OURS(xrDestroyActionSet); OURS(xrSyncActions); OURS(xrApplyHapticFeedback); OURS(xrWaitFrame); OURS(xrBeginFrame); OURS(xrLocateSpace);
    OURS(xrLocateViews); OURS(xrAcquireSwapchainImage); OURS(xrWaitSwapchainImage); OURS(xrReleaseSwapchainImage); OURS(xrEndFrame);
    return next(i, name, f);
}

static XrResult XRAPI_CALL create(const XrInstanceCreateInfo *c, const XrApiLayerCreateInfo *l, XrInstance *i) {
    XrApiLayerCreateInfo rest = *l;
    rest.nextInfo = l->nextInfo->next;
    next = l->nextInfo->nextGetInstanceProcAddr;
    const XrResult r = l->nextInfo->nextCreateApiLayerInstance(c, &rest, i);
    if (XR_SUCCEEDED(r)) the_instance = *i;
    TOLD("xrCreateInstance", r);
    return r;
}

__attribute__((visibility("default"))) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo *loader, const char *name, XrNegotiateApiLayerRequest *to) {
    (void)loader, (void)name;
    to->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    to->layerApiVersion = XR_MAKE_VERSION(1, 0, 34);
    to->getInstanceProcAddr = proc;
    to->createApiLayerInstance = create;
    return XR_SUCCESS;
}
