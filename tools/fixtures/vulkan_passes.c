// A Vulkan layer for tools/stereo.test.ts and tools/openxr.test.ts. It writes down what render passes, pipelines, vertex shaders and images are made of and the order of the commands
// of each pass, and how many images and views there are after each change, one line each, to the file that PASSES_OUT names, and changes nothing. With PASSES_VENDOR, a hexadecimal number, the
// device says that it is of that maker, so that the refusal of a maker's driver is tested without that driver. With PASSES_SPOIL, a width and a
// height as 77x55, there is no memory for the first sampler after the second image of that size.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

static PFN_vkGetInstanceProcAddr next_instance;
static PFN_vkGetDeviceProcAddr next_device;
static VkInstance the_instance;
static FILE *out;

// The loader unloads the layer with each instance, so the file is only added to.
#define SAY(...) do { if (!out && getenv("PASSES_OUT")) out = fopen(getenv("PASSES_OUT"), "a"); if (out) { fprintf(out, __VA_ARGS__); fflush(out); } } while (0)
#define PASS_ON(name, device) ((PFN_##name)next_device(device, #name))

static VkDevice the_device;
static int images, views;
static int spoiled, spoils; /* images of that size, and whether the next sampler is refused */

static VKAPI_ATTR VkResult VKAPI_CALL create_image(VkDevice d, const VkImageCreateInfo *c, const VkAllocationCallbacks *a, VkImage *i) {
    SAY("image samples %d layers %u\n", c->samples, c->arrayLayers);
    const VkResult r = PASS_ON(vkCreateImage, d)(d, c, a, i);
    if (r == VK_SUCCESS) SAY("there are %d images %d views\n", ++images, views);
    unsigned w = 0, h = 0;
    if (getenv("PASSES_SPOIL") && sscanf(getenv("PASSES_SPOIL"), "%ux%u", &w, &h) == 2 && c->extent.width == w && c->extent.height == h && ++spoiled == 2) spoils = 1;
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL create_sampler(VkDevice d, const VkSamplerCreateInfo *c, const VkAllocationCallbacks *a, VkSampler *s) {
    if (!spoils) return PASS_ON(vkCreateSampler, d)(d, c, a, s);
    spoils = 0;
    SAY("spoiled\n");
    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}
static VKAPI_ATTR void VKAPI_CALL destroy_image(VkDevice d, VkImage i, const VkAllocationCallbacks *a) {
    PASS_ON(vkDestroyImage, d)(d, i, a);
    if (i) SAY("there are %d images %d views\n", --images, views);
}
static VKAPI_ATTR VkResult VKAPI_CALL create_view(VkDevice d, const VkImageViewCreateInfo *c, const VkAllocationCallbacks *a, VkImageView *v) {
    const VkResult r = PASS_ON(vkCreateImageView, d)(d, c, a, v);
    if (r == VK_SUCCESS) SAY("there are %d images %d views\n", images, ++views);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL destroy_view(VkDevice d, VkImageView v, const VkAllocationCallbacks *a) {
    PASS_ON(vkDestroyImageView, d)(d, v, a);
    if (v) SAY("there are %d images %d views\n", images, --views);
}

// Which of two builtins a vertex shader has, as its SPIR-V decorates them.
static VKAPI_ATTR VkResult VKAPI_CALL create_shader(VkDevice d, const VkShaderModuleCreateInfo *c, const VkAllocationCallbacks *a, VkShaderModule *m) {
    enum { OP_ENTRY_POINT = 15, OP_DECORATE = 71, OP_MEMBER_DECORATE = 72, BUILT_IN = 11, POINT_SIZE = 1, VIEW_INDEX = 4440 };
    int vertex = 0, view = 0, size = 0;
    const size_t count = c->codeSize / 4;
    for (size_t i = 5; i < count && c->pCode[i] >> 16; i += c->pCode[i] >> 16) {
        const uint32_t *w = c->pCode + i, op = w[0] & 0xFFFF, at = op == OP_MEMBER_DECORATE ? 3 : 2;
        if (op == OP_ENTRY_POINT && w[1] == 0) vertex = 1;
        if ((op != OP_DECORATE && op != OP_MEMBER_DECORATE) || w[0] >> 16 < at + 2 || w[at] != BUILT_IN) continue;
        view |= w[at + 1] == VIEW_INDEX;
        size |= w[at + 1] == POINT_SIZE;
    }
    if (vertex) SAY("vertex view_index %d point_size %d\n", view, size);
    return PASS_ON(vkCreateShaderModule, d)(d, c, a, m);
}

static VKAPI_ATTR VkResult VKAPI_CALL create_render_pass(VkDevice d, const VkRenderPassCreateInfo *c, const VkAllocationCallbacks *a, VkRenderPass *p) {
    uint32_t mask = 0;
    for (const VkBaseInStructure *n = c->pNext; n; n = n->pNext)
        if (n->sType == VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO) mask = ((const VkRenderPassMultiviewCreateInfo *)n)->pViewMasks[0];
    SAY("render_pass views %u samples", mask);
    for (uint32_t i = 0; i < c->attachmentCount; ++i) SAY(" %d", c->pAttachments[i].samples);
    SAY("\n");
    return PASS_ON(vkCreateRenderPass, d)(d, c, a, p);
}

static VKAPI_ATTR VkResult VKAPI_CALL create_pipelines(VkDevice d, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo *c, const VkAllocationCallbacks *a, VkPipeline *p) {
    for (uint32_t i = 0; i < n; ++i) SAY("pipeline samples %d\n", c[i].pMultisampleState ? c[i].pMultisampleState->rasterizationSamples : 1);
    return PASS_ON(vkCreateGraphicsPipelines, d)(d, cache, n, c, a, p);
}

static VKAPI_ATTR void VKAPI_CALL begin(VkCommandBuffer b, const VkRenderPassBeginInfo *i, VkSubpassContents c) { SAY("begin\n"); PASS_ON(vkCmdBeginRenderPass, the_device)(b, i, c); }
static VKAPI_ATTR void VKAPI_CALL end(VkCommandBuffer b) { SAY("end\n"); PASS_ON(vkCmdEndRenderPass, the_device)(b); }
static VKAPI_ATTR void VKAPI_CALL viewport(VkCommandBuffer b, uint32_t f, uint32_t n, const VkViewport *v) { SAY("viewport\n"); PASS_ON(vkCmdSetViewport, the_device)(b, f, n, v); }
static VKAPI_ATTR void VKAPI_CALL scissor(VkCommandBuffer b, uint32_t f, uint32_t n, const VkRect2D *r) { SAY("scissor\n"); PASS_ON(vkCmdSetScissor, the_device)(b, f, n, r); }
static VKAPI_ATTR void VKAPI_CALL draw(VkCommandBuffer b, uint32_t v, uint32_t n, uint32_t fv, uint32_t fi) { SAY("draw\n"); PASS_ON(vkCmdDraw, the_device)(b, v, n, fv, fi); }

static VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue q, uint32_t n, const VkSubmitInfo *s, VkFence f) { SAY("submit\n"); return PASS_ON(vkQueueSubmit, the_device)(q, n, s, f); }
static VKAPI_ATTR VkResult VKAPI_CALL submit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *s, VkFence f) { SAY("submit\n"); return PASS_ON(vkQueueSubmit2, the_device)(q, n, s, f); }

static void rename_vendor(VkPhysicalDeviceProperties *p) { if (getenv("PASSES_VENDOR")) p->vendorID = (uint32_t)strtoul(getenv("PASSES_VENDOR"), NULL, 16); }
static VKAPI_ATTR void VKAPI_CALL properties(VkPhysicalDevice g, VkPhysicalDeviceProperties *p) { ((PFN_vkGetPhysicalDeviceProperties)next_instance(the_instance, "vkGetPhysicalDeviceProperties"))(g, p); rename_vendor(p); }
static VKAPI_ATTR void VKAPI_CALL properties2(VkPhysicalDevice g, VkPhysicalDeviceProperties2 *p) { ((PFN_vkGetPhysicalDeviceProperties2)next_instance(the_instance, "vkGetPhysicalDeviceProperties2"))(g, p); rename_vendor(&p->properties); }

static VKAPI_ATTR VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *c, const VkAllocationCallbacks *a, VkInstance *i) {
    VkLayerInstanceCreateInfo *l = (void *)c->pNext;
    while (l->sType != VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO || l->function != VK_LAYER_LINK_INFO) l = (void *)l->pNext;
    next_instance = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    const VkResult r = ((PFN_vkCreateInstance)next_instance(NULL, "vkCreateInstance"))(c, a, i);
    the_instance = *i;
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL create_device(VkPhysicalDevice g, const VkDeviceCreateInfo *c, const VkAllocationCallbacks *a, VkDevice *d) {
    VkLayerDeviceCreateInfo *l = (void *)c->pNext;
    while (l->sType != VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO || l->function != VK_LAYER_LINK_INFO) l = (void *)l->pNext;
    PFN_vkGetInstanceProcAddr get = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    next_device = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    SAY("device\n");
    const VkResult r = ((PFN_vkCreateDevice)get(the_instance, "vkCreateDevice"))(g, c, a, d);
    the_device = *d;
    return r;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL device_proc(VkDevice d, const char *name) {
#define OURS(n, f) if (!strcmp(name, n)) return (PFN_vkVoidFunction)f
    OURS("vkGetDeviceProcAddr", device_proc);
    OURS("vkCreateImage", create_image);
    OURS("vkDestroyImage", destroy_image);
    OURS("vkCreateSampler", create_sampler);
    OURS("vkCreateImageView", create_view);
    OURS("vkDestroyImageView", destroy_view);
    OURS("vkCreateRenderPass", create_render_pass);
    OURS("vkCreateGraphicsPipelines", create_pipelines);
    OURS("vkCmdBeginRenderPass", begin);
    OURS("vkCmdEndRenderPass", end);
    OURS("vkCreateShaderModule", create_shader);
    OURS("vkCmdSetViewport", viewport);
    OURS("vkCmdSetScissor", scissor);
    OURS("vkCmdDraw", draw);
    OURS("vkQueueSubmit", submit);
    OURS("vkQueueSubmit2", submit2);
    return next_device(d, name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance i, const char *name) {
    OURS("vkGetInstanceProcAddr", instance_proc);
    OURS("vkGetDeviceProcAddr", device_proc);
    OURS("vkCreateInstance", create_instance);
    OURS("vkCreateDevice", create_device);
    OURS("vkGetPhysicalDeviceProperties", properties);
    OURS("vkGetPhysicalDeviceProperties2", properties2);
    OURS("vkGetPhysicalDeviceProperties2KHR", properties2);
    return next_instance ? next_instance(i, name) : NULL;
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = instance_proc;
    v->pfnGetDeviceProcAddr = device_proc;
    v->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
