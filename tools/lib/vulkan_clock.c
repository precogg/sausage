// Built in the SDL target so no private SDL types or Vulkan headers cross into the shim.
#include "SDL_gpu_vulkan.c"

typedef struct {
    VkDevice device;
    VkQueryPool pool;
    PFN_vkCmdResetQueryPool reset;
    PFN_vkCmdWriteTimestamp stamp;
    PFN_vkGetQueryPoolResults read;
    PFN_vkDestroyQueryPool destroy;
    Uint64 mask;
    double period;
} SgClock;

void *sg_clock_open(SDL_GPUCommandBuffer *cmd, Uint32 capacity)
{
    VulkanRenderer *r = ((VulkanCommandBuffer *)cmd)->renderer;
    Uint32 n = 0;
    r->vkGetPhysicalDeviceQueueFamilyProperties(r->physicalDevice, &n, NULL);
    VkQueueFamilyProperties *props = SDL_calloc(n, sizeof(*props));
    if (!props) return NULL;
    r->vkGetPhysicalDeviceQueueFamilyProperties(r->physicalDevice, &n, props);
    Uint32 bits = r->queueFamilyIndex < n ? props[r->queueFamilyIndex].timestampValidBits : 0;
    SDL_free(props);
    if (!bits || bits > 64) return NULL;
    SgClock *c = SDL_calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->device = r->logicalDevice;
    c->mask = SDL_MAX_UINT64 >> (64 - bits);
    c->period = r->physicalDeviceProperties.properties.limits.timestampPeriod;
#define SG_PROC(name) (PFN_##name)r->vkGetDeviceProcAddr(c->device, #name)
    PFN_vkCreateQueryPool create = SG_PROC(vkCreateQueryPool);
    c->reset = SG_PROC(vkCmdResetQueryPool);
    c->stamp = SG_PROC(vkCmdWriteTimestamp);
    c->read = SG_PROC(vkGetQueryPoolResults);
    c->destroy = SG_PROC(vkDestroyQueryPool);
#undef SG_PROC
    VkQueryPoolCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = capacity;
    if (!create || !c->reset || !c->stamp || !c->read || !c->destroy ||
        create(c->device, &info, NULL, &c->pool) != VK_SUCCESS) {
        SDL_free(c);
        return NULL;
    }
    return c;
}

void sg_clock_close(void *clock)
{
    SgClock *c = clock;
    c->destroy(c->device, c->pool, NULL);
    SDL_free(c);
}

void sg_clock_mark(void *clock, SDL_GPUCommandBuffer *cmd, Uint32 index, Uint32 reset)
{
    SgClock *c = clock;
    VkCommandBuffer buf = ((VulkanCommandBuffer *)cmd)->commandBuffer;
    if (reset) c->reset(buf, c->pool, index, reset);
    c->stamp(buf, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, c->pool, index);
}

// Only after the submission fence signals. Subtract before converting, including on narrow clocks.
bool sg_clock_read(void *clock, Uint32 first, Uint32 count, Uint64 *ns)
{
    SgClock *c = clock;
    if (c->read(c->device, c->pool, first, count, count * sizeof(*ns), ns, sizeof(*ns), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return false;
    for (Uint32 i = 0; i + 1 < count; ++i)
        ns[i] = (Uint64)(((ns[i + 1] - ns[i]) & c->mask) * c->period);
    return true;
}
