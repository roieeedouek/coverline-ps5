#include "render.h"
#include "platform.h"
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <pthread.h>
#include <time.h>
#ifdef HOST_TEST
#include <dlfcn.h>
#endif

// ================================================================ Vulkan entry points

#define VK_GLOBAL(X) X(vkCreateInstance) X(vkEnumerateInstanceExtensionProperties)
#define VK_INSTANCE(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr) X(vkEnumerateDeviceExtensionProperties)
#define VK_DISPLAY(X) X(vkGetPhysicalDeviceDisplayPropertiesKHR) X(vkGetDisplayModePropertiesKHR) X(vkCreateDisplayPlaneSurfaceKHR) \
    X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(vkCreateSwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)
#define VK_DEVICE(X) X(vkGetDeviceQueue) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkBindBufferMemory) X(vkMapMemory) \
    X(vkGetBufferDeviceAddress) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkFreeMemory) X(vkCreateImageView) \
    X(vkDestroyImageView) X(vkCreateSampler) X(vkCreateDescriptorSetLayout) X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) \
    X(vkCreatePipelineLayout) X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateGraphicsPipelines) X(vkCreateComputePipelines) X(vkCreateCommandPool) \
    X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCreateFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateSemaphore) \
    X(vkQueueSubmit2) X(vkQueueWaitIdle) X(vkCreateQueryPool) X(vkGetQueryPoolResults) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp2) X(vkCmdPipelineBarrier2) \
    X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) \
    X(vkCmdBindVertexBuffers) X(vkCmdBindIndexBuffer) X(vkCmdDrawIndexedIndirect) X(vkCmdDraw) X(vkCmdDispatch) X(vkCmdCopyBufferToImage) X(vkCmdCopyBuffer) \
    X(vkCmdCopyImageToBuffer) X(vkCmdSetDepthBias)
#define X(f) static PFN_##f f;
VK_GLOBAL(X) VK_INSTANCE(X) VK_DISPLAY(X) VK_DEVICE(X)
#undef X
#ifndef HOST_TEST
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance, const char *);
#endif

static bool failed(VkResult r, const char *what) {
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) return false;
    log_line("FAILED vulkan %d: %s", (int)r, what);
    return true;
}
#define VK(call) failed(call, #call)

// ================================================================ asset file, written by art/pack.py

struct PakHead {
    u64 size;
    char magic[8];
    u32 meshes, subs, mats, texs, bones, clips, sounds, verts, indices, sky_w, sky_h, env_levels, font_h, pad;
    u64 verts_at, indices_at, sky_at, env_at, font_at;
    float sh[27];
} __attribute__((packed));
struct Glyph { u16 x, y, w, h; int16_t left, top; u16 advance, pad; };
struct PakMesh { char name[24]; u32 sub, subs; int skeleton; Bounds box; } __attribute__((packed)); // "x~1" and "x~2", if any, follow "x"
struct PakSub { u32 first, count, base, mat; };
struct PakMat { char name[24]; int albedo, normal, arm; float colour[4], rough, metal, emissive; u32 flags; } __attribute__((packed));
struct PakTex { char name[32]; u32 kind, w, h, mips; u64 at, size; } __attribute__((packed));
struct PakClip { char name[16]; u32 count; u64 at; } __attribute__((packed));
static struct {
    FILE *file;
    u8 *head; // everything before the blobs
    PakHead *h;
    Glyph *glyph;
    PakMesh *mesh;
    PakSub *sub;
    PakMat *mat;
    PakTex *tex;
    Bone *bone;
    PakClip *clip, *sound;
    const float *clip_data[16];
    const int16_t *sound_data[96];
    u16 *env; // roughness chain, 128x64 RGBA16F each
} P;

static bool blob(void *to, u64 at, size_t n) {
    return fseeko(P.file, (off_t)(P.h->size + at), SEEK_SET) == 0 && fread(to, 1, n, P.file) == n;
}
bool assets_open(const char *path) {
    P.file = fopen(path, "rb");
    if (!P.file) { log_line("FAILED: no %s", path); return false; }
    u64 size = 0;
    if (fread(&size, 8, 1, P.file) != 1 || size > 1 << 24) return false;
    P.head = (u8 *)malloc(size);
    rewind(P.file);
    if (fread(P.head, 1, size, P.file) != size) return false;
    P.h = (PakHead *)P.head;
    if (memcmp(P.h->magic, "CVLPAK03", 8)) { log_line("FAILED: %s is from another version", path); return false; }
    u8 *at = P.head + sizeof(PakHead);
    auto table = [&](auto *&p, size_t n) { p = (decltype(+p))at; at += n * sizeof *p; };
    table(P.glyph, FONT_COUNT * 95);
    table(P.mesh, P.h->meshes);
    table(P.sub, P.h->subs);
    table(P.mat, P.h->mats);
    table(P.tex, P.h->texs);
    table(P.bone, P.h->bones * 3);
    table(P.clip, P.h->clips);
    table(P.sound, P.h->sounds);
    for (u32 i = 0; i < P.h->clips && i < 16; i++) {
        size_t n = P.clip[i].count * (3 + BONES * 4) * sizeof(float);
        void *d = malloc(n);
        if (!blob(d, P.clip[i].at, n)) return false;
        P.clip_data[i] = (float *)d;
    }
    for (u32 i = 0; i < P.h->sounds && i < 96; i++) {
        void *d = malloc(P.sound[i].count * 2);
        if (!blob(d, P.sound[i].at, P.sound[i].count * 2)) return false;
        P.sound_data[i] = (int16_t *)d;
    }
    size_t n = P.h->env_levels * 128 * 64 * 8;
    P.env = (u16 *)malloc(n);
    return blob(P.env, P.h->env_at, n) && P.h->bones == BONES;
}
template <class T> static int find(const T *t, u32 n, const char *name) {
    for (u32 i = 0; i < n; i++) if (!strncmp(t[i].name, name, sizeof t[i].name)) return (int)i;
    log_line("FAILED: no asset called %s", name);
    return 0;
}
int mesh(const char *name) { return find(P.mesh, P.h->meshes, name); }
int material(const char *name) { return find(P.mat, P.h->mats, name); }
const Bounds &mesh_bounds(int m) { static Bounds b; b = P.mesh[m].box; return b; }
const Bone *skeleton(int i) { return P.bone + i * BONES; }
Clip clip(const char *name) { int i = find(P.clip, P.h->clips, name); return {(int)P.clip[i].count, P.clip_data[i]}; }
Sound sound(const char *name) { int i = find(P.sound, P.h->sounds, name); return {(int)P.sound[i].count, P.sound_data[i]}; }

static float half(u16 h) {
    u32 e = h >> 10 & 31, m = h & 1023;
    float v = e ? ldexpf(1024 + m, (int)e - 25) : ldexpf(m, -24);
    return h >> 15 ? -v : v;
}
static float sun_azimuth() { return atan2f(g_env.sun_dir.x, g_env.sun_dir.z); }
v3 sky_radiance(v3 d) {
    float s = sinf(sun_azimuth()), c = cosf(sun_azimuth());
    v3 q = {d.x * c - d.z * s, d.y, d.x * s + d.z * c};
    int x = (int)((atan2f(q.x, q.z) / (2 * PI) + 0.5f) * 128) & 127, y = clamp((int)(acosf(clamp(q.y, -1.f, 1.f)) / PI * 64), 0, 63);
    const u16 *t = P.env + (y * 128 + x) * 4;
    return {half(t[0]), half(t[1]), half(t[2])};
}

// ================================================================ GPU structures, mirrored in shaders/common.glsl

struct Vertex { v3 p; int16_t n[4], t[4]; float uv[2]; u8 j[4], w[4]; };
struct GpuDraw { float m[3][4], prev[3][4]; v3 tint; float glow; u32 mat, bones, prev_bones; float tile; };
struct GpuMat { int albedo, normal, arm; float colour[4], rough, metal, emissive; u32 flags; };
struct GpuLight { v3 p; float range; v3 c; float pad; };
struct GpuUi { float box[4], uv[4]; float p; u32 colour, kind, pad; };
struct GpuDecal { v3 p; float size; v3 n; float seed; };
struct m4 { float c[4][4]; };
struct GpuFrame {
    u64 draws, mats, bones, sprites, uis, decals, exposure, pad;
    m4 vp, vp_still, prev_vp, inv_vp, shadow[3];
    float sh[9][4];
    v3 eye; float time;
    v3 fwd; float dt;
    v3 sun_dir; float sun_azimuth;
    v3 sun; float wet;
    v3 fog; float fog_density;
    v3 vol_lo; float vignette;
    v3 vol_size; float hurt;
    float size[2], out_size[2], jitter[2], sky_rows, lod_bias;
    float split[3]; u32 frame;
    int history, light_count, cut, debug;
    GpuLight lights[24];
};
static_assert(sizeof(GpuDraw) == 128 && sizeof(Sprite) == 64 && sizeof(Vertex) == 44, "shader layouts");
enum { M_CUT = 1, M_WET = 32, M_WATER = 64, M_CONTAINER = 128 };
enum { T_ALBEDO, T_NORMAL, T_PARAM, T_GLOW, T_MOTION, T_DEPTH, T_AO, T_FOG, T_HDR, T_OUT, T_BLOOM = 11, T_SKY = 18, T_NOISE, T_FONT, T_AO_RAW, TARGETS, T_FIRST = 32 };
constexpr float NEAR_Z = 0.08f, SPLIT[3] = {14, 42, 110};
constexpr int SHADOW = 2048, BLOOMS = 7, FLIGHT = 2;
constexpr int MAX_STATIC = 24000, MAX_DYNAMIC = 4096, MAX_BONES = 48 * BONES * 2, MAX_SPRITES = 4096, MAX_UI = 4096, MAX_DECALS = 160;

struct Buffer { VkBuffer b; VkDeviceMemory mem; u8 *map; u64 address, size; };
struct Image { VkImage image; VkDeviceMemory mem; VkImageView view; VkFormat format; int w, h; VkImageLayout layout; bool depth; int layers; };
struct Item { int sub, lod[2]; float x, y, z, r; bool cutout, shadow; };
struct Recorder {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    Buffer ring;
    VkQueryPool queries;
    bool used;
};
static struct {
    VkInstance instance;
    VkPhysicalDevice gpu;
    VkPhysicalDeviceMemoryProperties memory;
    VkDevice device;
    VkQueue queue;
    u32 family;
    float tick; // ns per timestamp
    VkSurfaceKHR surface;
    VkSwapchainKHR chain;
    VkImage chain_image[8];
    VkImageView chain_view[8];
    VkSemaphore rendered[8];
    u32 chain_count;
    VkFormat out_format;
    int ow, oh, w, h; // output and 3D size
    float scale, want_scale;
    VkDescriptorSetLayout set_layout;
    VkDescriptorSet set;
    VkPipelineLayout layout;
    VkSampler sampler[4], compare;
    VkPipeline shadow[2], mesh[2], decal, sprite, post, ui, ao, light, taa, bloom;
    Image target[TARGETS], shadows, env, vol[3], final;
    VkImageView shadow_layer[3];
    Buffer verts, indices, mats, draws, exposure, readback;
    Recorder rec[FLIGHT];
    u32 frame;
    int history; // slot that holds the last output, or -1
    // scene
    Item *item;
    int statics, dynamics;
    v3 vol_lo, vol_size;
    // this frame
    Camera cam;
    GpuFrame f;
    m4 last_vp;
    float (*bones)[4];
    int bone_rows;
    Sprite *sprites;
    int sprite_count;
    GpuUi *ui_list;
    int ui_count;
    GpuDecal decals[MAX_DECALS];
    int decal_i;
    struct { xf m; xf bones[BONES]; u32 frame; } *past;
} R;
Environment g_env;
RenderStats g_stats;

double clock_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }

// ================================================================ memory, images

static u32 memory_type(u32 bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags nice = 0) {
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < R.memory.memoryTypeCount; i++) {
            VkMemoryPropertyFlags f = R.memory.memoryTypes[i].propertyFlags, need = pass ? want : want | nice;
            if ((bits >> i & 1) && (f & need) == need) return i;
        }
    return 0;
}
static Buffer buffer(u64 size, VkBufferUsageFlags usage, bool host, bool read = false) {
    Buffer b = {};
    b.size = size;
    VkBufferCreateInfo c = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    c.size = size;
    c.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VK(vkCreateBuffer(R.device, &c, nullptr, &b.b));
    VkMemoryRequirements q;
    vkGetBufferMemoryRequirements(R.device, b.b, &q);
    VkMemoryAllocateFlagsInfo flags = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags, q.size, 0};
    constexpr VkMemoryPropertyFlags H = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    a.memoryTypeIndex = host ? memory_type(q.memoryTypeBits, H, read ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) : memory_type(q.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK(vkAllocateMemory(R.device, &a, nullptr, &b.mem));
    VK(vkBindBufferMemory(R.device, b.b, b.mem, 0));
    if (host) VK(vkMapMemory(R.device, b.mem, 0, VK_WHOLE_SIZE, 0, (void **)&b.map));
    VkBufferDeviceAddressInfo i = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, b.b};
    b.address = vkGetBufferDeviceAddress(R.device, &i);
    return b;
}
static VkImageView view_of(VkImage image, VkFormat f, VkImageViewType type, bool depth, int mips, int layer, int layers) {
    VkImageViewCreateInfo v = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = image;
    v.viewType = type;
    v.format = f;
    v.subresourceRange = {(VkImageAspectFlags)(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, (u32)mips, (u32)layer, (u32)layers};
    VkImageView out = VK_NULL_HANDLE;
    VK(vkCreateImageView(R.device, &v, nullptr, &out));
    return out;
}
static Image image(int w, int h, VkFormat f, VkImageUsageFlags usage, int mips = 1, int layers = 1, int d = 1) {
    Image i = {};
    i.w = w; i.h = h; i.format = f; i.layers = layers;
    i.depth = f == VK_FORMAT_D32_SFLOAT;
    VkImageCreateInfo c = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    c.imageType = d > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    c.format = f;
    c.extent = {(u32)w, (u32)h, (u32)d};
    c.mipLevels = mips;
    c.arrayLayers = layers;
    c.samples = VK_SAMPLE_COUNT_1_BIT;
    c.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
    VK(vkCreateImage(R.device, &c, nullptr, &i.image));
    VkMemoryRequirements q;
    vkGetImageMemoryRequirements(R.device, i.image, &q);
    VkMemoryAllocateInfo a = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, q.size, memory_type(q.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    VK(vkAllocateMemory(R.device, &a, nullptr, &i.mem));
    VK(vkBindImageMemory(R.device, i.image, i.mem, 0));
    i.view = view_of(i.image, f, d > 1 ? VK_IMAGE_VIEW_TYPE_3D : layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D, i.depth, mips, 0, layers);
    return i;
}
static void bind_image(int binding, int slot, VkImageView v, VkDescriptorType type) {
    VkDescriptorImageInfo i = {VK_NULL_HANDLE, v, type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, R.set, (u32)binding, (u32)slot, 1, type, &i, nullptr, nullptr};
    vkUpdateDescriptorSets(R.device, 1, &w, 0, nullptr);
}
static void barrier(VkCommandBuffer c, Image &i, VkImageLayout to, bool discard = false) {
    VkImageMemoryBarrier2 b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : i.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = i.image;
    b.subresourceRange = {(VkImageAspectFlags)(i.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    VkDependencyInfo d = {VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(c, &d);
    i.layout = to;
}
constexpr VkImageLayout READ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, WRITE = VK_IMAGE_LAYOUT_GENERAL, COLOUR = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, DEPTH = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

static void begin_commands(VkCommandBuffer c) {
    VkCommandBufferBeginInfo b = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK(vkBeginCommandBuffer(c, &b));
}
/** Runs the first recorder's commands and waits; for loading. */
static void run_commands(VkCommandBuffer c) {
    VK(vkEndCommandBuffer(c));
    VkCommandBufferSubmitInfo i = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, c, 0};
    VkSubmitInfo2 s = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    s.commandBufferInfoCount = 1;
    s.pCommandBufferInfos = &i;
    VK(vkQueueSubmit2(R.queue, 1, &s, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(R.queue));
}

/** Streams the big blobs from the file to the GPU through one buffer. */
static struct { Buffer b; u64 used; VkCommandBuffer c; bool open; } S;
static void stage_flush() {
    if (S.open) run_commands(S.c);
    S.open = false;
    S.used = 0;
}
static u8 *stage_room(u64 n, u64 &at) {
    if (S.used + n > S.b.size) stage_flush();
    if (!S.open) { begin_commands(S.c); S.open = true; }
    at = S.used;
    S.used = (S.used + n + 255) & ~255ull;
    return S.b.map + at;
}
static bool upload_buffer(Buffer &b, u64 from, u64 size) {
    for (u64 done = 0; done < size;) {
        u64 n = min(size - done, S.b.size), at;
        if (!blob(stage_room(n, at), from + done, n)) return false;
        VkBufferCopy c = {at, done, n};
        vkCmdCopyBuffer(S.c, S.b.b, b.b, 1, &c);
        done += n;
    }
    return true;
}
/** `data`, or the blob at `from` when null; block = bytes per 4x4 block, 0 for plain texels of `texel` bytes. */
static bool upload_image(Image &i, const void *data, u64 from, int mips, int layers, int depth, int block, int texel) {
    u64 size = 0, at;
    VkBufferImageCopy c[16];
    int n = 0;
    for (int m = 0; m < mips; m++) {
        u32 w = max(1, i.w >> m), h = max(1, i.h >> m);
        c[n++] = {size, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, (u32)m, 0, (u32)layers}, {0, 0, 0}, {w, h, (u32)depth}};
        size += (block ? (u64)((w + 3) / 4) * ((h + 3) / 4) * block : (u64)w * h * texel) * layers * depth;
    }
    u8 *to = stage_room(size, at);
    if (data) memcpy(to, data, size);
    else if (!blob(to, from, size)) return false;
    for (int m = 0; m < n; m++) c[m].bufferOffset += at;
    barrier(S.c, i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, true);
    vkCmdCopyBufferToImage(S.c, S.b.b, i.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, c);
    barrier(S.c, i, READ);
    return true;
}

// ================================================================ pipelines

#define SHADER(name) extern "C" const u32 spv_##name[]; extern "C" const u32 spv_##name##_end[];
SHADER(mesh_vert) SHADER(mesh_frag) SHADER(shadow_frag) SHADER(full_vert) SHADER(ao_comp) SHADER(light_comp) SHADER(sprite_vert) SHADER(sprite_frag)
SHADER(decal_vert) SHADER(decal_frag) SHADER(taa_comp) SHADER(bloom_comp) SHADER(post_frag) SHADER(ui_vert) SHADER(ui_frag)
#define CODE(name) spv_##name, (size_t)((const u8 *)spv_##name##_end - (const u8 *)spv_##name)

static VkShaderModule module(const u32 *code, size_t size) {
    VkShaderModuleCreateInfo m = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, size, code};
    VkShaderModule out = VK_NULL_HANDLE;
    VK(vkCreateShaderModule(R.device, &m, nullptr, &out));
    return out;
}
static VkPipeline compute(const u32 *code, size_t size) {
    VkComputePipelineCreateInfo c = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    c.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module(code, size), "main", nullptr};
    c.layout = R.layout;
    VkPipeline p = VK_NULL_HANDLE;
    VK(vkCreateComputePipelines(R.device, VK_NULL_HANDLE, 1, &c, nullptr, &p));
    vkDestroyShaderModule(R.device, c.stage.module, nullptr);
    return p;
}
enum Blend { OPAQUE, OVER, PREMULTIPLIED };
struct Raster {
    const u32 *vs; size_t vs_size;
    const u32 *fs; size_t fs_size;
    int colours;
    VkFormat format[5];
    bool vertices, depth_test, depth_write, strip, shadow, cutout;
    Blend blend;
};
static VkPipeline graphics(const Raster &r) {
    struct { VkBool32 shadow, cutout; } constant = {r.shadow, r.cutout};
    const VkSpecializationMapEntry entry[2] = {{0, 0, 4}, {1, 4, 4}};
    VkSpecializationInfo special = {2, entry, 8, &constant};
    VkPipelineShaderStageCreateInfo stage[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, module(r.vs, r.vs_size), "main", r.vertices ? &special : nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, r.fs ? module(r.fs, r.fs_size) : VK_NULL_HANDLE, "main", r.vertices ? &special : nullptr}};
    const VkVertexInputBindingDescription binding = {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attribute[6] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 0, VK_FORMAT_R16G16B16A16_SNORM, 12}, {2, 0, VK_FORMAT_R16G16B16A16_SNORM, 20},
                                                            {3, 0, VK_FORMAT_R32G32_SFLOAT, 28}, {4, 0, VK_FORMAT_R8G8B8A8_UINT, 36}, {5, 0, VK_FORMAT_R8G8B8A8_UNORM, 40}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    if (r.vertices) { vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &binding; vi.vertexAttributeDescriptionCount = 6; vi.pVertexAttributeDescriptions = attribute; }
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = r.strip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.cullMode = r.vertices && !r.cutout && !r.shadow ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1;
    rs.depthClampEnable = r.shadow;
    rs.depthBiasEnable = r.shadow;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = r.depth_test;
    ds.depthWriteEnable = r.depth_write;
    ds.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
    VkPipelineColorBlendAttachmentState at[5] = {};
    for (auto &a : at) {
        a.colorWriteMask = 15;
        a.blendEnable = r.blend != OPAQUE;
        a.srcColorBlendFactor = r.blend == OVER ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
        a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    }
    if (r.colours == 5 && r.blend != OPAQUE) at[1] = at[3] = at[4] = {}; // decals: colour and roughness only
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = r.colours;
    cb.pAttachments = at;
    const VkDynamicState dynamic[3] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
    VkPipelineDynamicStateCreateInfo dy = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, r.shadow ? 3u : 2u, dynamic};
    VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = r.colours;
    rendering.pColorAttachmentFormats = r.format;
    rendering.depthAttachmentFormat = r.depth_test ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo g = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rendering};
    g.stageCount = r.fs ? 2 : 1;
    g.pStages = stage;
    g.pVertexInputState = &vi;
    g.pInputAssemblyState = &ia;
    g.pViewportState = &vp;
    g.pRasterizationState = &rs;
    g.pMultisampleState = &ms;
    g.pDepthStencilState = &ds;
    g.pColorBlendState = &cb;
    g.pDynamicState = &dy;
    g.layout = R.layout;
    VkPipeline p = VK_NULL_HANDLE;
    VK(vkCreateGraphicsPipelines(R.device, VK_NULL_HANDLE, 1, &g, nullptr, &p));
    for (int i = 0; i < 2; i++) if (stage[i].module) vkDestroyShaderModule(R.device, stage[i].module, nullptr);
    return p;
}

constexpr VkFormat HDR = VK_FORMAT_R16G16B16A16_SFLOAT;
static const VkFormat G_FORMAT[5] = {VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_FORMAT_R16G16_SFLOAT};

struct Build { int which; };
static void *build_pipelines(void *arg) {
    int k = (int)(intptr_t)arg;
    auto g = [](const u32 *vs, size_t vn, const u32 *fs, size_t fn) { Raster r = {}; r.vs = vs; r.vs_size = vn; r.fs = fs; r.fs_size = fn; return r; };
    if (k == 0) {
        for (int i = 0; i < 2; i++) {
            Raster r = g(CODE(mesh_vert), CODE(shadow_frag));
            r.vertices = r.depth_test = r.depth_write = r.shadow = true;
            r.cutout = i;
            if (!i) r.fs = nullptr;
            R.shadow[i] = graphics(r);
        }
        Raster r = g(CODE(full_vert), CODE(post_frag));
        r.colours = 1;
        r.format[0] = R.out_format;
        R.post = graphics(r);
        r = g(CODE(ui_vert), CODE(ui_frag));
        r.colours = 1;
        r.format[0] = R.out_format;
        r.strip = true;
        r.blend = OVER;
        R.ui = graphics(r);
    } else if (k == 1) {
        for (int i = 0; i < 2; i++) {
            Raster r = g(CODE(mesh_vert), CODE(mesh_frag));
            r.vertices = r.depth_test = r.depth_write = true;
            r.cutout = i;
            r.colours = 5;
            memcpy(r.format, G_FORMAT, sizeof G_FORMAT);
            R.mesh[i] = graphics(r);
        }
        Raster r = g(CODE(decal_vert), CODE(decal_frag));
        r.depth_test = r.strip = true;
        r.blend = OVER;
        r.colours = 5;
        memcpy(r.format, G_FORMAT, sizeof G_FORMAT);
        R.decal = graphics(r);
        r = g(CODE(sprite_vert), CODE(sprite_frag));
        r.depth_test = r.strip = true;
        r.blend = PREMULTIPLIED;
        r.colours = 1;
        r.format[0] = HDR;
        R.sprite = graphics(r);
    } else if (k == 2) R.light = compute(CODE(light_comp));
    else { R.ao = compute(CODE(ao_comp)); R.taa = compute(CODE(taa_comp)); R.bloom = compute(CODE(bloom_comp)); }
    return nullptr;
}

// ================================================================ start-up

static void make_target(int slot, int w, int h, VkFormat f, VkImageUsageFlags usage) {
    Image &t = R.target[slot];
    if (t.image) { vkDestroyImageView(R.device, t.view, nullptr); vkDestroyImage(R.device, t.image, nullptr); vkFreeMemory(R.device, t.mem, nullptr); }
    t = image(max(1, w), max(1, h), f, usage);
    bind_image(0, slot, t.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    if (usage & VK_IMAGE_USAGE_STORAGE_BIT) bind_image(5, slot, t.view, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
}
static void make_targets() { // everything that depends on the 3D resolution
    R.scale = R.want_scale;
    R.w = (int)(R.ow * R.scale / 2 + 0.5f) * 2;
    R.h = (int)(R.oh * R.scale / 2 + 0.5f) * 2;
    for (int i = 0; i < 5; i++) make_target(T_ALBEDO + i, R.w, R.h, G_FORMAT[i], VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    make_target(T_DEPTH, R.w, R.h, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    make_target(T_AO, R.w / 2, R.h / 2, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT);
    make_target(T_AO_RAW, R.w / 2, R.h / 2, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_STORAGE_BIT);
    make_target(T_FOG, R.w / 2, R.h / 2, HDR, VK_IMAGE_USAGE_STORAGE_BIT);
    make_target(T_HDR, R.w, R.h, HDR, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    log_line("3D at %dx%d for %dx%d", R.w, R.h, R.ow, R.oh);
}

static bool open_display(int &w, int &h) {
#ifdef HOST_TEST
    (void)w; (void)h;
    R.out_format = VK_FORMAT_R8G8B8A8_UNORM;
    return true;
#else
    u32 n = 1;
    VkDisplayPropertiesKHR display;
    VkResult r = vkGetPhysicalDeviceDisplayPropertiesKHR(R.gpu, &n, &display);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !n) { log_line("FAILED: no display"); return false; }
    VkDisplayModePropertiesKHR mode[16];
    n = 16;
    r = vkGetDisplayModePropertiesKHR(R.gpu, display.display, &n, mode);
    if (!n || (r != VK_SUCCESS && r != VK_INCOMPLETE)) return false;
    int pick = -1;
    for (u32 i = 0; i < n; i++) {
        const VkDisplayModeParametersKHR &p = mode[i].parameters;
        log_line("display mode %ux%u at %.2f Hz", p.visibleRegion.width, p.visibleRegion.height, p.refreshRate / 1000.f);
        if (pick < 0 && (int)p.visibleRegion.height <= h && p.refreshRate < 61000) pick = (int)i;
    }
    if (pick < 0) pick = 0;
    w = mode[pick].parameters.visibleRegion.width;
    h = mode[pick].parameters.visibleRegion.height;
    VkDisplaySurfaceCreateInfoKHR s = {VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR};
    s.displayMode = mode[pick].displayMode;
    s.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    s.globalAlpha = 1;
    s.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    s.imageExtent = {(u32)w, (u32)h};
    if (VK(vkCreateDisplayPlaneSurfaceKHR(R.instance, &s, nullptr, &R.surface))) return false;
    VkBool32 ok = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(R.gpu, R.family, R.surface, &ok);
    if (!ok) { log_line("FAILED: the queue can't present"); return false; }
    VkSurfaceFormatKHR format[16];
    n = 16;
    vkGetPhysicalDeviceSurfaceFormatsKHR(R.gpu, R.surface, &n, format);
    VkSurfaceFormatKHR use = format[0];
    for (u32 i = 0; i < n; i++) if (format[i].format == VK_FORMAT_B8G8R8A8_UNORM || format[i].format == VK_FORMAT_R8G8B8A8_UNORM) { use = format[i]; break; }
    R.out_format = use.format;
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(R.gpu, R.surface, &caps);
    VkSwapchainCreateInfoKHR c = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    c.surface = R.surface;
    c.minImageCount = max(3u, caps.minImageCount);
    c.imageFormat = use.format;
    c.imageColorSpace = use.colorSpace;
    c.imageExtent = {(u32)w, (u32)h};
    c.imageArrayLayers = 1;
    c.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    c.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    c.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    c.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    c.clipped = VK_TRUE;
    if (VK(vkCreateSwapchainKHR(R.device, &c, nullptr, &R.chain))) return false;
    R.chain_count = 8;
    vkGetSwapchainImagesKHR(R.device, R.chain, &R.chain_count, R.chain_image);
    for (u32 i = 0; i < R.chain_count; i++) {
        R.chain_view[i] = view_of(R.chain_image[i], use.format, VK_IMAGE_VIEW_TYPE_2D, false, 1, 0, 1);
        VkSemaphoreCreateInfo q = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(R.device, &q, nullptr, &R.rendered[i]));
    }
    log_line("swapchain %dx%d, format %d, %u images", w, h, (int)use.format, R.chain_count);
    return true;
#endif
}

static bool open_device() {
#ifdef HOST_TEST
    void *lib = dlopen("libvulkan.so.1", RTLD_NOW);
    if (!lib) { log_line("no libvulkan"); return false; }
    auto get = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
#else
    auto get = vk_icdGetInstanceProcAddr;
#endif
#define X(f) f = (PFN_##f)get(nullptr, #f);
    VK_GLOBAL(X)
#undef X
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "Coverline", 1, nullptr, 0, VK_API_VERSION_1_3};
    VkInstanceCreateInfo ic = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ic.pApplicationInfo = &app;
#ifdef HOST_TEST
    const char *layer = "VK_LAYER_KHRONOS_validation";
    if (getenv("VALIDATE")) { ic.enabledLayerCount = 1; ic.ppEnabledLayerNames = &layer; }
#else
    const char *ie[2] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME};
    ic.enabledExtensionCount = 2;
    ic.ppEnabledExtensionNames = ie;
#endif
    if (VK(vkCreateInstance(&ic, nullptr, &R.instance))) return false;
#define X(f) f = (PFN_##f)get(R.instance, #f);
    VK_INSTANCE(X) VK_DISPLAY(X)
#undef X
    u32 n = 1;
    VkResult r = vkEnumeratePhysicalDevices(R.instance, &n, &R.gpu);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !n) { log_line("FAILED: no GPU"); return false; }
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(R.gpu, &p);
    vkGetPhysicalDeviceMemoryProperties(R.gpu, &R.memory);
    R.tick = p.limits.timestampPeriod;
    log_line("GPU: %s, Vulkan %u.%u", p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion));
    VkQueueFamilyProperties family[8];
    n = 8;
    vkGetPhysicalDeviceQueueFamilyProperties(R.gpu, &n, family);
    for (R.family = 0; R.family < n && !(family[R.family].queueFlags & VK_QUEUE_GRAPHICS_BIT); R.family++) {}
    float priority = 1;
    VkDeviceQueueCreateInfo q = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, R.family, 1, &priority};
    VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
    f12.bufferDeviceAddress = f12.scalarBlockLayout = f12.runtimeDescriptorArray = f12.descriptorBindingPartiallyBound = f12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    f12.descriptorBindingSampledImageUpdateAfterBind = f12.descriptorBindingStorageImageUpdateAfterBind = f12.descriptorIndexing = VK_TRUE;
    VkPhysicalDeviceVulkan11Features f11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &f12};
    VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f11, {}};
    f.features.multiDrawIndirect = f.features.drawIndirectFirstInstance = f.features.samplerAnisotropy = f.features.depthClamp = f.features.textureCompressionBC = VK_TRUE;
    f.features.shaderStorageImageWriteWithoutFormat = f.features.shaderSampledImageArrayDynamicIndexing = f.features.shaderStorageImageArrayDynamicIndexing = f.features.independentBlend = f.features.shaderInt64 = VK_TRUE;
    VkDeviceCreateInfo d = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f};
    d.queueCreateInfoCount = 1;
    d.pQueueCreateInfos = &q;
#ifndef HOST_TEST
    const char *de = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    d.enabledExtensionCount = 1;
    d.ppEnabledExtensionNames = &de;
#endif
    if (VK(vkCreateDevice(R.gpu, &d, nullptr, &R.device))) return false;
#define X(f) f = (PFN_##f)vkGetDeviceProcAddr(R.device, #f);
    VK_DEVICE(X) X(vkCreateSwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)
#undef X
    vkGetDeviceQueue(R.device, R.family, 0, &R.queue);
    return true;
}

static void make_layout() {
    const VkDescriptorSetLayoutBinding b[7] = {
        {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 512, VK_SHADER_STAGE_ALL, nullptr}, {1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3, VK_SHADER_STAGE_ALL, nullptr},
        {2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL, nullptr}, {3, VK_DESCRIPTOR_TYPE_SAMPLER, 4, VK_SHADER_STAGE_ALL, nullptr},
        {4, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_ALL, nullptr}, {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32, VK_SHADER_STAGE_ALL, nullptr},
        {6, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL, nullptr}};
    constexpr VkDescriptorBindingFlags LOOSE = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    const VkDescriptorBindingFlags flags[7] = {LOOSE, LOOSE, LOOSE, 0, 0, LOOSE, LOOSE};
    VkDescriptorSetLayoutBindingFlagsCreateInfo bf = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, nullptr, 7, flags};
    VkDescriptorSetLayoutCreateInfo l = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &bf, VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, 7, b};
    VK(vkCreateDescriptorSetLayout(R.device, &l, nullptr, &R.set_layout));
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 520}, {VK_DESCRIPTOR_TYPE_SAMPLER, 5}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32}};
    VkDescriptorPoolCreateInfo pc = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, 1, 3, sizes};
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VK(vkCreateDescriptorPool(R.device, &pc, nullptr, &pool));
    VkDescriptorSetAllocateInfo a = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &R.set_layout};
    VK(vkAllocateDescriptorSets(R.device, &a, &R.set));
    VkPushConstantRange push = {VK_SHADER_STAGE_ALL, 0, 40};
    VkPipelineLayoutCreateInfo pl = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &R.set_layout, 1, &push};
    VK(vkCreatePipelineLayout(R.device, &pl, nullptr, &R.layout));
    for (int i = 0; i < 5; i++) {
        VkSamplerCreateInfo s = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        bool nearest = i == 2;
        s.magFilter = s.minFilter = nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        s.mipmapMode = i == 0 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        s.addressModeU = i == 0 || i == 3 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        s.addressModeV = s.addressModeW = i == 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        s.anisotropyEnable = i == 0;
        s.maxAnisotropy = 8;
        s.maxLod = VK_LOD_CLAMP_NONE;
        s.compareEnable = i == 4;
        s.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
        VkSampler &out = i == 4 ? R.compare : R.sampler[i];
        VK(vkCreateSampler(R.device, &s, nullptr, &out));
        VkDescriptorImageInfo info = {out, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, R.set, i == 4 ? 4u : 3u, i == 4 ? 0u : (u32)i, 1, VK_DESCRIPTOR_TYPE_SAMPLER, &info, nullptr, nullptr};
        vkUpdateDescriptorSets(R.device, 1, &w, 0, nullptr);
    }
}

/** Tileable: broad clouds, finer clouds, and the slopes of a rippled surface. */
static void make_noise(u8 *out, int n) {
    static u8 grid[256][256];
    u32 seed = 7;
    for (auto &row : grid) for (u8 &g : row) { seed = seed * 1664525 + 1013904223; g = seed >> 24; }
    auto value = [&](float x, float y, int period, int salt) {
        int xi = (int)floorf(x), yi = (int)floorf(y);
        float fx = smooth(x - xi), fy = smooth(y - yi);
        auto at = [&](int a, int b) { return grid[((a % period + period) % period + salt * 37) & 255][((b % period + period) % period + salt * 91) & 255] / 255.f; };
        return lerp(lerp(at(xi, yi), at(xi + 1, yi), fx), lerp(at(xi, yi + 1), at(xi + 1, yi + 1), fx), fy);
    };
    auto cloud = [&](float u, float v, int first, int octaves, int salt) {
        float s = 0, a = 0.5f, w = 0;
        for (int o = 0, p = first; o < octaves; o++, p *= 2, a *= 0.55f) { s += value(u * p, v * p, p, salt + o) * a; w += a; }
        return clamp((s / w - 0.5f) * 1.7f + 0.5f, 0.f, 1.f);
    };
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float u = (float)x / n, v = (float)y / n, e = 1.f / n;
        u8 *p = out + (y * n + x) * 4;
        p[0] = (u8)(cloud(u, v, 4, 6, 1) * 255);
        p[1] = (u8)(cloud(u, v, 16, 4, 9) * 255);
        float h = cloud(u, v, 8, 5, 17);
        p[2] = (u8)(clamp(0.5f + (cloud(u + e, v, 8, 5, 17) - h) * 9, 0.f, 1.f) * 255);
        p[3] = (u8)(clamp(0.5f + (cloud(u, v + e, 8, 5, 17) - h) * 9, 0.f, 1.f) * 255);
    }
}

static bool load_scene_data() {
    S.b = buffer(96 << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    S.c = R.rec[0].cmd;
    R.verts = buffer((u64)P.h->verts * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, false);
    R.indices = buffer((u64)P.h->indices * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, false);
    if (!upload_buffer(R.verts, P.h->verts_at, R.verts.size) || !upload_buffer(R.indices, P.h->indices_at, R.indices.size)) return false;
    const VkFormat format[3] = {VK_FORMAT_BC7_SRGB_BLOCK, VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC5_UNORM_BLOCK};
    for (u32 i = 0; i < P.h->texs; i++) {
        const PakTex &t = P.tex[i];
        Image im = image(t.w, t.h, format[t.kind], VK_IMAGE_USAGE_TRANSFER_DST_BIT, t.mips);
        if (!upload_image(im, nullptr, t.at, t.mips, 1, 1, 16, 0)) return false;
        bind_image(0, T_FIRST + i, im.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    }
    auto fixed = [&](int slot, int w, int h, VkFormat f, const void *data, u64 at, int texel) {
        R.target[slot] = image(w, h, f, VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        bind_image(0, slot, R.target[slot].view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
        return upload_image(R.target[slot], data, at, 1, 1, 1, 0, texel);
    };
    constexpr int N = 512;
    u8 *noise = (u8 *)malloc(N * N * 4);
    make_noise(noise, N);
    bool ok = fixed(T_NOISE, N, N, VK_FORMAT_R8G8B8A8_UNORM, noise, 0, 4) && fixed(T_SKY, P.h->sky_w, P.h->sky_h, VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, nullptr, P.h->sky_at, 4) &&
              fixed(T_FONT, 4096, P.h->font_h, VK_FORMAT_R8_UNORM, nullptr, P.h->font_at, 1);
    free(noise);
    R.env = image(128, 64, HDR, VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1, P.h->env_levels);
    ok = ok && upload_image(R.env, P.env, 0, 1, P.h->env_levels, 1, 0, 8);
    bind_image(6, 0, R.env.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    stage_flush();

    R.mats = buffer(P.h->mats * sizeof(GpuMat), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    GpuMat *m = (GpuMat *)R.mats.map;
    for (u32 i = 0; i < P.h->mats; i++) {
        const PakMat &p = P.mat[i];
        auto slot = [](int t) { return t < 0 ? -1 : t + T_FIRST; };
        m[i] = {slot(p.albedo), slot(p.normal), slot(p.arm), {p.colour[0], p.colour[1], p.colour[2], p.colour[3]}, p.rough, p.metal, p.emissive, p.flags};
        if (!strcmp(p.name, "asphalt") || !strcmp(p.name, "worn")) m[i].flags |= M_WET;
        if (!strcmp(p.name, "glossblack")) { m[i].rough = 0.09f; }
    }
    return ok;
}
void render_volume(v3 lo, v3 size, int nx, int ny, int nz, const void *data) {
    if (!R.device) return;
    R.vol_lo = lo;
    R.vol_size = size;
    for (int i = 0; i < 3; i++) {
        R.vol[i] = image(nx, ny, HDR, VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1, 1, nz);
        upload_image(R.vol[i], (const u8 *)data + (size_t)nx * ny * nz * 8 * i, 0, 1, 1, nz, 0, 8);
        bind_image(1, i, R.vol[i].view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    }
    stage_flush();
}

bool render_init(int out_w, int out_h, float scale) {
    double t0 = clock_ms();
#ifdef HOST_TEST
    if (getenv("NORENDER")) { // game logic only
        R.draws.map = (u8 *)calloc(MAX_STATIC + MAX_DYNAMIC * FLIGHT, sizeof(GpuDraw));
        R.item = (Item *)calloc(MAX_STATIC + MAX_DYNAMIC, sizeof(Item));
        R.ui_list = (GpuUi *)calloc(MAX_UI, sizeof(GpuUi));
        return true;
    }
#endif
    if (!open_device()) return false;
    if (!open_display(out_w, out_h)) return false;
    R.ow = out_w;
    R.oh = out_h;
    R.want_scale = scale;
    R.history = -1;
    make_layout();
    for (Recorder &r : R.rec) {
        VkCommandPoolCreateInfo pc = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, R.family};
        VK(vkCreateCommandPool(R.device, &pc, nullptr, &r.pool));
        VkCommandBufferAllocateInfo a = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, r.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VK(vkAllocateCommandBuffers(R.device, &a, &r.cmd));
        VkFenceCreateInfo f = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK(vkCreateFence(R.device, &f, nullptr, &r.fence));
        VkSemaphoreCreateInfo s = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(R.device, &s, nullptr, &r.acquired));
        VkQueryPoolCreateInfo q = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, 16, 0};
        VK(vkCreateQueryPool(R.device, &q, nullptr, &r.queries));
        r.ring = buffer(12 << 20, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, true);
    }
    pthread_t worker[4];
    bool threaded[4];
    for (int i = 0; i < 4; i++) threaded[i] = pthread_create(&worker[i], nullptr, build_pipelines, (void *)(intptr_t)i) == 0;
    R.draws = buffer((MAX_STATIC + MAX_DYNAMIC * FLIGHT) * sizeof(GpuDraw), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
    R.exposure = buffer(64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
    R.item = (Item *)calloc(MAX_STATIC + MAX_DYNAMIC, sizeof(Item));
    R.bones = (float(*)[4])calloc(MAX_BONES * 3, 16);
    R.sprites = (Sprite *)calloc(MAX_SPRITES, sizeof(Sprite));
    R.ui_list = (GpuUi *)calloc(MAX_UI, sizeof(GpuUi));
    R.past = (decltype(R.past))calloc(1024, sizeof *R.past);
    if (!load_scene_data()) { log_line("FAILED: coverline.pak is damaged"); return false; }
    const u16 nothing[2 * 2 * 2 * 4 * 3] = {};
    render_volume({0, -9000, 0}, {1, 1, 1}, 2, 2, 2, nothing); // until the stage brings its own
    double t1 = clock_ms();
    make_targets();
    for (int i = 0; i < 2; i++) make_target(T_OUT + i, R.ow, R.oh, HDR, VK_IMAGE_USAGE_STORAGE_BIT);
    for (int i = 0; i < BLOOMS; i++) make_target(T_BLOOM + i, R.ow >> (i + 1), R.oh >> (i + 1), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT);
    R.shadows = image(SHADOW, SHADOW, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 1, 3);
    bind_image(2, 0, R.shadows.view, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
    for (int i = 0; i < 3; i++) R.shadow_layer[i] = view_of(R.shadows.image, VK_FORMAT_D32_SFLOAT, VK_IMAGE_VIEW_TYPE_2D, true, 1, i, 1);
#ifdef HOST_TEST
    R.final = image(R.ow, R.oh, R.out_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    R.readback = buffer((u64)R.ow * R.oh * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, true);
#endif
    for (int i = 0; i < 4; i++) if (threaded[i]) pthread_join(worker[i], nullptr); else build_pipelines((void *)(intptr_t)i);
    log_line("renderer ready: assets %.0f ms, pipelines %.0f ms", t1 - t0, clock_ms() - t1);
    return R.light && R.mesh[0] && R.mesh[1] && R.shadow[0] && R.post && R.ui && R.taa && R.bloom && R.ao && R.sprite && R.decal;
}

// ================================================================ camera

xf Camera::basis() const { return roty(yaw) * rotx(pitch) * rotz(roll); }
v3 Camera::ray(float sx, float sy) const {
    float hh = window * tanf(fov / 2), hw = hh * OUT_W / OUT_H;
    return unit(basis().dir(v3{(sx * 2 - 1) * hw, (1 - sy * 2) * hh, -window} - eye));
}
bool Camera::project(v3 p, float &sx, float &sy) const {
    xf b = basis();
    v3 d = p - pos, q = v3{dot(d, b.x), dot(d, b.y), dot(d, b.z)} - eye;
    if (q.z > -0.05f) return false;
    float hh = window * tanf(fov / 2), hw = hh * OUT_W / OUT_H, k = (window + eye.z) / -q.z;
    sx = ((eye.x + q.x * k) / hw + 1) / 2;
    sy = (1 - (eye.y + q.y * k) / hh) / 2;
    return true;
}
static m4 operator*(const m4 &a, const m4 &b) {
    m4 r;
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) r.c[c][i] = a.c[0][i] * b.c[c][0] + a.c[1][i] * b.c[c][1] + a.c[2][i] * b.c[c][2] + a.c[3][i] * b.c[c][3];
    return r;
}
static m4 inverse(const m4 &m) {
    double a[4][8];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { a[i][j] = m.c[j][i]; a[i][j + 4] = i == j; }
    for (int i = 0; i < 4; i++) {
        int p = i;
        for (int k = i + 1; k < 4; k++) if (fabs(a[k][i]) > fabs(a[p][i])) p = k;
        for (int j = 0; j < 8; j++) { double t = a[i][j]; a[i][j] = a[p][j]; a[p][j] = t; }
        double d = 1 / a[i][i];
        for (int j = 0; j < 8; j++) a[i][j] *= d;
        for (int k = 0; k < 4; k++) if (k != i) { double q = a[k][i]; for (int j = 0; j < 8; j++) a[k][j] -= q * a[i][j]; }
    }
    m4 r;
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) r.c[j][i] = (float)a[i][j + 4];
    return r;
}
static m4 view_matrix(const xf &b, v3 o) {
    return {{{b.x.x, b.y.x, b.z.x, 0}, {b.x.y, b.y.y, b.z.y, 0}, {b.x.z, b.y.z, b.z.z, 0}, {-dot(b.x, o), -dot(b.y, o), -dot(b.z, o), 1}}};
}
/** Reversed infinite depth, picture y down, eye off the window's axis; jitter in clip units. */
static m4 projection(const Camera &c, float jx, float jy) {
    float hh = c.window * tanf(c.fov / 2), hw = hh * OUT_W / OUT_H, d = max(0.3f, c.window + c.eye.z);
    float ax = d / hw, ay = d / hh, bx = -c.eye.x / hw, by = -c.eye.y / hh;
    return {{{ax, 0, 0, 0}, {0, -ay, 0, 0}, {bx - jx, -by - jy, 0, -1}, {0, 0, NEAR_Z, 0}}};
}

// ================================================================ queueing

static void put(float (*to)[4], const xf &t) {
    const float r[3][4] = {{t.x.x, t.y.x, t.z.x, t.p.x}, {t.x.y, t.y.y, t.z.y, t.p.y}, {t.x.z, t.y.z, t.z.z, t.p.z}};
    memcpy(to, r, sizeof r);
}
static void add(int mesh, const xf &t, const xf &was, const Look &l, u32 bones, u32 prev_bones, bool fixed) {
    const PakMesh &m = P.mesh[mesh];
    int base = fixed ? 0 : MAX_STATIC, &n = fixed ? R.statics : R.dynamics, cap = fixed ? MAX_STATIC : MAX_DYNAMIC;
    if (n + (int)m.subs > cap) { static bool said; if (!said) { said = true; log_line("FAILED: too many draws"); } return; }
    v3 c = (m.box.lo + m.box.hi) * 0.5f, h = (m.box.hi - m.box.lo) * 0.5f, at = t(c);
    v3 e = {fabsf(t.x.x) * h.x + fabsf(t.y.x) * h.y + fabsf(t.z.x) * h.z, fabsf(t.x.y) * h.x + fabsf(t.y.y) * h.y + fabsf(t.z.y) * h.z, fabsf(t.x.z) * h.x + fabsf(t.y.z) * h.y + fabsf(t.z.z) * h.z};
    float r = len(e);
    if (bones) { at = t.p; r = 1.6f; }
    GpuDraw *out = (GpuDraw *)R.draws.map + (fixed ? 0 : MAX_STATIC + MAX_DYNAMIC * (R.frame % FLIGHT));
    int step = !bones && mesh + 2 < (int)P.h->meshes && strstr(P.mesh[mesh + 1].name, "~1") ? (int)m.subs : 0;
    for (u32 i = 0; i < m.subs; i++) {
        const PakSub &s = P.sub[m.sub + i];
        u32 mat = l.mat >= 0 ? (u32)l.mat : s.mat;
        GpuDraw d;
        if (bones) { put(d.m, identity()); memcpy(d.prev, d.m, sizeof d.m); }
        else { put(d.m, t); put(d.prev, was); }
        d.tint = l.colour;
        d.glow = l.glow;
        d.mat = mat;
        d.bones = bones;
        d.prev_bones = prev_bones;
        d.tile = l.tile;
        out[n] = d;
        R.item[base + n] = {(int)(m.sub + i), {(int)(m.sub + i) + step, (int)(m.sub + i) + step * 2}, at.x, at.y, at.z, r, (P.mat[mat].flags & M_CUT) != 0, l.shadow};
        n++;
    }
}
void draw_static(int mesh, const xf &t, const Look &l) { add(mesh, t, t, l, 0, 0, true); }
void draw(int mesh, const xf &t, const Look &l, int key) {
    xf was = t;
    if (key > 0 && key < 1024) {
        if (R.past[key].frame + 1 == R.frame) was = R.past[key].m;
        R.past[key].m = t;
        R.past[key].frame = R.frame;
    }
    add(mesh, t, was, l, 0, 0, false);
}
void draw_skinned(int mesh, const xf *b, const Look &l, int key) {
    if (R.bone_rows + BONES * 6 > MAX_BONES * 3) return;
    auto &past = R.past[key & 1023];
    bool known = past.frame + 1 == R.frame;
    u32 at = R.bone_rows;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < BONES; i++) {
            const xf &t = pass && known ? past.bones[i] : b[i];
            const float r[3][4] = {{t.x.x, t.y.x, t.z.x, t.p.x}, {t.x.y, t.y.y, t.z.y, t.p.y}, {t.x.z, t.y.z, t.z.z, t.p.z}};
            memcpy(R.bones[R.bone_rows], r, sizeof r);
            R.bone_rows += 3;
        }
    memcpy(past.bones, b, sizeof past.bones);
    past.frame = R.frame;
    xf centre = move(b[0]({0, 0, 0}) + v3{0, 0, 0});
    // The pelvis in bind space sits about 1 m up; bounds are generous around it.
    centre.p = b[0]({0, 1, 0});
    add(mesh, centre, centre, l, at, at + BONES * 3, false);
}
void light(v3 p, v3 c, float range) {
    if (R.f.light_count < countof(R.f.lights)) R.f.lights[R.f.light_count++] = {p, range, c, 0};
}
void sprite(const Sprite &s) { if (R.sprite_count < MAX_SPRITES) R.sprites[R.sprite_count++] = s; }
void decal(v3 p, v3 n, float size) { R.decals[R.decal_i++ % MAX_DECALS] = {p, size, n, rnd()}; }
void decals_clear() { R.decal_i = 0; }

static const Glyph *glyphs(int f) { return P.glyph + f * 95; }
static void ui(const GpuUi &u) { if (R.ui_count < MAX_UI && u.colour >> 24) R.ui_list[R.ui_count++] = u; }
void ui_rect(float x, float y, float w, float h, u32 c, float skew) { ui({{x, y, w, h}, {}, skew, c, 0, 0}); }
void ui_ring(float x, float y, float r, float t, u32 c) { r += t / 2; ui({{x - r, y - r, r * 2, r * 2}, {}, t, c, 2, 0}); }
void ui_disc(float x, float y, float r, u32 c) { ui({{x - r, y - r, r * 2, r * 2}, {}, 0, c, 2, 0}); }
void ui_shade(u32 c, float reach) { ui({{0, 0, reach, OUT_H}, {}, 0, c, 3, 0}); }
float ui_width(Font f, const char *s) {
    int w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += glyphs(f)[*s - 32].advance;
    return w / 16.f;
}
float ui_text(Font f, float x, float y, const char *s, u32 c, Align a, bool shadow) {
    float w = ui_width(f, s), ah = (float)P.h->font_h;
    if (a == CENTRE) x -= w / 2;
    if (a == RIGHT) x -= w;
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        float off = pass ? 0 : f == FONT_S ? 2 : f == FONT_XL ? 7 : 4, at = x;
        u32 colour = pass ? c : (u32)((c >> 24) * 0.7f) << 24 | 0x1a1020;
        for (const char *p = s; *p; p++) {
            if (*p < 32 || *p >= 127) continue;
            const Glyph &g = glyphs(f)[*p - 32];
            if (g.w) ui({{at + g.left * 0.5f + off, y - g.top * 0.5f + off, g.w * 0.5f, g.h * 0.5f}, {g.x / 4096.f, g.y / ah, (g.x + g.w) / 4096.f, (g.y + g.h) / ah}, 0, colour, 1, 0});
            at += g.advance / 16.f;
        }
    }
    return w;
}

// ================================================================ frame

static float halton(int i, int b) { float f = 1, r = 0; for (; i; i /= b) { f /= b; r += f * (i % b); } return r; }

void frame_begin(const Camera &cam, float dt, bool cut) {
    R.frame++;
    R.cam = cam;
    if (R.want_scale != R.scale) { VK(vkQueueWaitIdle(R.queue)); make_targets(); }
    if (cut) R.history = -1;
    R.dynamics = R.sprite_count = R.ui_count = 0;
    R.bone_rows = 3; // row 0 means "not skinned"
    GpuFrame &f = R.f;
    f.light_count = 0;
    f.dt = dt;
    f.time = fmodf(f.time + dt, 3600);
    int phases = (int)(8 / (R.scale * R.scale) + 0.5f), i = R.frame % phases + 1;
    f.jitter[0] = halton(i, 2) - 0.5f;
    f.jitter[1] = halton(i, 3) - 0.5f;
    f.size[0] = R.w; f.size[1] = R.h; f.out_size[0] = R.ow; f.out_size[1] = R.oh;
    f.lod_bias = log2f(R.scale) - 0.4f;
    xf b = cam.basis();
    v3 o = cam.origin();
    m4 view = view_matrix(b, o);
    f.vp_still = projection(cam, 0, 0) * view;
    f.vp = projection(cam, 2 * f.jitter[0] / R.w, 2 * f.jitter[1] / R.h) * view;
    f.inv_vp = inverse(f.vp);
    f.prev_vp = R.history < 0 ? f.vp_still : R.last_vp;
    R.last_vp = f.vp_still;
    f.eye = o;
    f.fwd = -b.z;
    f.frame = R.frame;
    f.cut = cut;
    // Shadow cascades: fixed-size squares ahead of the camera, moved in whole texels so edges don't crawl.
    v3 s = g_env.sun_dir, sx = unit(cross({0, 1, 0}, s)), sy = cross(s, sx);
    const float extent[3] = {13.3f, 39, 112};
    for (int k = 0; k < 3; k++) {
        f.split[k] = SPLIT[k];
        v3 c = o + f.fwd * (SPLIT[k] * 0.83f);
        float texel = 2 * extent[k] / SHADOW, cx = floorf(dot(c, sx) / texel) * texel, cy = floorf(dot(c, sy) / texel) * texel, cz = dot(c, s), e = 1 / extent[k], d = 1 / 160.f;
        f.shadow[k] = {{{sx.x * e, sy.x * e, s.x * d, 0}, {sx.y * e, sy.y * e, s.y * d, 0}, {sx.z * e, sy.z * e, s.z * d, 0}, {-cx * e, -cy * e, 0.5f - cz * d, 1}}};
    }
}
void render_scale(float s) { R.want_scale = s; }
float render_scale() { return R.want_scale; }

struct Plane { v3 n; float d; };
static int planes_of(const m4 &m, Plane *p, bool perspective) {
    auto row = [&](int i) { return Plane{{m.c[0][i], m.c[1][i], m.c[2][i]}, m.c[3][i]}; };
    Plane x = row(0), y = row(1), w = perspective ? row(3) : Plane{{0, 0, 0}, 1};
    int n = 0;
    for (int s = -1; s <= 1; s += 2) for (int k = 0; k < 2; k++) {
        const Plane *a = k ? &y : &x;
        Plane q = {w.n + a->n * s, w.d + a->d * s};
        float l = 1 / len(q.n);
        p[n++] = {q.n * l, q.d * l};
    }
    return n;
}
struct Seen { float key; int item; };
static int nearer(const void *a, const void *b) { float d = ((const Seen *)a)->key - ((const Seen *)b)->key; return d < 0 ? -1 : d > 0; }

struct Batch { u64 at; u32 count; };
/** Writes indirect commands for what a view sees: [0] solid, [1] cut-out materials. */
static void collect(const m4 &m, int cascade, VkDrawIndexedIndirectCommand *&out, const VkDrawIndexedIndirectCommand *base, u64 base_at, Batch batch[2]) {
    static Seen seen[2][MAX_STATIC + MAX_DYNAMIC];
    int n[2] = {0, 0};
    Plane p[4];
    planes_of(m, p, cascade < 0);
    v3 eye = R.f.eye;
    auto visit = [&](int i) {
        const Item &t = R.item[i];
        if (cascade >= 0 && (!t.shadow || t.r < (cascade == 2 ? 0.8f : cascade == 1 ? 0.12f : 0))) return;
        v3 c = {t.x, t.y, t.z};
        for (const Plane &q : p) if (dot(q.n, c) + q.d < -t.r) return;
        float far = len(c - eye);
        if (cascade < 0 && t.r < far * 0.0011f) return;
        seen[t.cutout][n[t.cutout]++] = {far - t.r, i};
    };
    for (int i = 0; i < R.statics; i++) visit(i);
    for (int i = 0; i < R.dynamics; i++) visit(MAX_STATIC + i);
    int dynamic = MAX_DYNAMIC * (R.frame % FLIGHT);
    for (int k = 0; k < 2; k++) {
        if (cascade < 0) qsort(seen[k], n[k], sizeof(Seen), nearer);
        batch[k] = {base_at + (u64)(out - base) * sizeof *out, (u32)n[k]};
        for (int i = 0; i < n[k]; i++) {
            int id = seen[k][i].item;
            const Item &t = R.item[id];
            float far = max(seen[k][i].key, 0.1f) / t.r; // in radii
            int lod = cascade < 0 ? (far > 26 ? 2 : far > 9 ? 1 : 0) : cascade == 0 ? (far > 9 ? 2 : 1) : 2;
            const PakSub &s = P.sub[lod ? t.lod[lod - 1] : t.sub];
            *out++ = {s.count, 1, s.first, (int)s.base, (u32)(id < MAX_STATIC ? id : id + dynamic)};
            g_stats.tris += s.count / 3;
        }
        g_stats.draws += n[k];
    }
}

static VkCommandBuffer C;
static u64 g_push_frame;
static void push(int a0, int a1 = 0, int a2 = 0, int a3 = 0, int b0 = 0, int b1 = 0, int b2 = 0, int b3 = 0) {
    struct { u64 f; int v[8]; } p = {g_push_frame, {a0, a1, a2, a3, b0, b1, b2, b3}};
    vkCmdPushConstants(C, R.layout, VK_SHADER_STAGE_ALL, 0, sizeof p, &p);
}
static void area(int w, int h) {
    VkViewport v = {0, 0, (float)w, (float)h, 0, 1};
    VkRect2D s = {{0, 0}, {(u32)w, (u32)h}};
    vkCmdSetViewport(C, 0, 1, &v);
    vkCmdSetScissor(C, 0, 1, &s);
}
static void begin_pass(int w, int h, int n, const VkImageView *colour, bool clear, VkImageView depth, bool clear_depth, bool read_depth = false) {
    VkRenderingAttachmentInfo a[5], d = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    for (int i = 0; i < n; i++) {
        a[i] = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a[i].imageView = colour[i];
        a[i].imageLayout = COLOUR;
        a[i].loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        a[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    d.imageView = depth;
    d.imageLayout = read_depth ? READ : DEPTH;
    d.loadOp = clear_depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo r = {VK_STRUCTURE_TYPE_RENDERING_INFO};
    r.renderArea = {{0, 0}, {(u32)w, (u32)h}};
    r.layerCount = 1;
    r.colorAttachmentCount = n;
    r.pColorAttachments = a;
    if (depth) r.pDepthAttachment = &d;
    vkCmdBeginRendering(C, &r);
    area(w, h);
}
static void bind(VkPipeline p, bool gfx) { vkCmdBindPipeline(C, gfx ? VK_PIPELINE_BIND_POINT_GRAPHICS : VK_PIPELINE_BIND_POINT_COMPUTE, p); }
static void dispatch(int w, int h) { vkCmdDispatch(C, (w + 7) / 8, (h + 7) / 8, 1); }
static void draw_batches(VkPipeline *p, const Batch *b, VkBuffer from, int view) {
    for (int k = 0; k < 2; k++) if (b[k].count) { bind(p[k], true); push(view); vkCmdDrawIndexedIndirect(C, from, b[k].at, b[k].count, sizeof(VkDrawIndexedIndirectCommand)); }
}

void frame_end() {
    double t0 = clock_ms();
    Recorder &r = R.rec[R.frame % FLIGHT];
    if (r.used) {
        VK(vkWaitForFences(R.device, 1, &r.fence, VK_TRUE, ~0ull));
        VK(vkResetFences(R.device, 1, &r.fence));
        u64 t[10];
        if (vkGetQueryPoolResults(R.device, r.queries, 0, 9, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            for (int i = 0; i < 8; i++) g_stats.pass_ms[i] = (t[i + 1] - t[i]) * R.tick * 1e-6f;
            g_stats.gpu_ms = (t[8] - t[0]) * R.tick * 1e-6f;
        }
    }
    r.used = true;
    double t1 = clock_ms();
    g_stats.draws = g_stats.tris = 0;
    g_stats.width = R.w;
    g_stats.height = R.h;

    // Everything the GPU reads this frame goes into one mapped buffer.
    u64 used = 0;
    auto room = [&](u64 n) { u64 at = used; used = (used + n + 255) & ~255ull; if (used > r.ring.size) { log_line("FAILED: frame buffer full"); used = 0; at = 0; } return at; };
    GpuFrame &f = R.f;
    u64 frame_at = room(sizeof f);
    auto copy = [&](const void *p, u64 n) { u64 at = room(max<u64>(n, 16)); memcpy(r.ring.map + at, p, n); return r.ring.address + at; };
    f.draws = R.draws.address;
    f.mats = R.mats.address;
    f.exposure = R.exposure.address;
    f.bones = copy(R.bones, R.bone_rows * 16);
    f.sprites = copy(R.sprites, R.sprite_count * sizeof(Sprite));
    f.uis = copy(R.ui_list, R.ui_count * sizeof(GpuUi));
    int decals = min(R.decal_i, MAX_DECALS);
    f.decals = copy(R.decals, decals * sizeof(GpuDecal));
    f.sun_dir = g_env.sun_dir;
    f.sun_azimuth = sun_azimuth();
    f.sun = g_env.sun;
    f.fog = g_env.fog;
    f.fog_density = g_env.fog_density;
    f.wet = g_env.wet;
    f.vignette = g_env.vignette;
    f.hurt = g_env.hurt;
    f.vol_lo = R.vol_lo;
    f.vol_size = R.vol_size;
    f.sky_rows = (float)P.h->sky_w / 2 / P.h->sky_h;
    for (int i = 0; i < 9; i++) for (int k = 0; k < 3; k++) f.sh[i][k] = P.h->sh[i * 3 + k];
    f.history = R.history;
    int out = T_OUT + (R.frame & 1);
    memcpy(r.ring.map + frame_at, &f, sizeof f);
    u64 cmd_at = room((u64)(R.statics + R.dynamics) * 4 * sizeof(VkDrawIndexedIndirectCommand));
    auto *base = (VkDrawIndexedIndirectCommand *)(r.ring.map + cmd_at), *write = base;
    Batch view[2], shade[3][2];
    collect(f.vp_still, -1, write, base, cmd_at, view);
    for (int i = 0; i < 3; i++) collect(f.shadow[i], i, write, base, cmd_at, shade[i]);

#ifndef HOST_TEST
    u32 index = 0;
    VkResult got = vkAcquireNextImageKHR(R.device, R.chain, ~0ull, r.acquired, VK_NULL_HANDLE, &index);
    if (got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR) { failed(got, "acquire"); r.used = false; return; }
#endif
    C = r.cmd;
    begin_commands(C);
    vkCmdResetQueryPool(C, r.queries, 0, 16);
    int stamp = 0;
    auto mark = [&] { vkCmdWriteTimestamp2(C, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, r.queries, stamp++); };
    vkCmdBindDescriptorSets(C, VK_PIPELINE_BIND_POINT_GRAPHICS, R.layout, 0, 1, &R.set, 0, nullptr);
    vkCmdBindDescriptorSets(C, VK_PIPELINE_BIND_POINT_COMPUTE, R.layout, 0, 1, &R.set, 0, nullptr);
    g_push_frame = r.ring.address + frame_at;
    VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(C, 0, 1, &R.verts.b, &zero);
    vkCmdBindIndexBuffer(C, R.indices.b, 0, VK_INDEX_TYPE_UINT32);
    Image *t = R.target;
    mark();

    barrier(C, R.shadows, DEPTH, true);
    vkCmdSetDepthBias(C, -2, 0, -2.2f);
    for (int i = 0; i < 3; i++) {
        begin_pass(SHADOW, SHADOW, 0, nullptr, false, R.shadow_layer[i], true);
        draw_batches(R.shadow, shade[i], r.ring.b, i);
        vkCmdEndRendering(C);
    }
    barrier(C, R.shadows, READ);
    mark();

    push(0);
    VkImageView g[5];
    for (int i = 0; i < 5; i++) { barrier(C, t[i], COLOUR, true); g[i] = t[i].view; }
    barrier(C, t[T_DEPTH], DEPTH, true);
    begin_pass(R.w, R.h, 5, g, true, t[T_DEPTH].view, true);
    draw_batches(R.mesh, view, r.ring.b, 0);
    if (decals) { bind(R.decal, true); vkCmdDraw(C, 4, decals, 0, 0); }
    vkCmdEndRendering(C);
    for (int i = 0; i <= T_DEPTH; i++) barrier(C, t[i], READ);
    mark();

    barrier(C, t[T_AO_RAW], WRITE, true);
    barrier(C, t[T_FOG], WRITE, true);
    bind(R.ao, false);
    dispatch(R.w / 2, R.h / 2);
    barrier(C, t[T_AO_RAW], READ);
    barrier(C, t[T_FOG], READ);
    barrier(C, t[T_AO], WRITE, true);
    push(1);
    dispatch(R.w / 2, R.h / 2);
    barrier(C, t[T_AO], READ);
    mark();

    barrier(C, t[T_HDR], WRITE, true);
    bind(R.light, false);
    dispatch(R.w, R.h);
    mark();

    barrier(C, t[T_HDR], COLOUR);
    if (R.sprite_count) {
        begin_pass(R.w, R.h, 1, &t[T_HDR].view, false, t[T_DEPTH].view, false, true);
        bind(R.sprite, true);
        vkCmdDraw(C, 4, R.sprite_count, 0, 0);
        vkCmdEndRendering(C);
    }
    barrier(C, t[T_HDR], READ);
    mark();

    barrier(C, t[out], WRITE, true);
    bind(R.taa, false);
    push(out);
    dispatch(R.ow, R.oh);
    barrier(C, t[out], READ);
    mark();

    bind(R.bloom, false);
    for (int i = 0; i < BLOOMS; i++) {
        Image &to = t[T_BLOOM + i];
        barrier(C, to, WRITE, true);
        push(i ? T_BLOOM + i - 1 : out, T_BLOOM + i, i ? 1 : 0, 0, to.w, to.h);
        dispatch(to.w, to.h);
        barrier(C, to, READ);
    }
    push(T_BLOOM + 4, 0, 3);
    vkCmdDispatch(C, 1, 1, 1);
    for (int i = BLOOMS - 2; i >= 0; i--) { // reads and writes the same level, texel by texel
        Image &to = t[T_BLOOM + i];
        barrier(C, to, WRITE);
        push(T_BLOOM + i + 1, T_BLOOM + i, 2, 0, to.w, to.h, T_BLOOM + i);
        dispatch(to.w, to.h);
        barrier(C, to, READ);
    }
    mark();

    Image shown = R.final;
#ifndef HOST_TEST
    shown = {};
    shown.image = R.chain_image[index];
    shown.view = R.chain_view[index];
#endif
    barrier(C, shown, COLOUR, true);
    begin_pass(R.ow, R.oh, 1, &shown.view, true, VK_NULL_HANDLE, false);
    push(out);
    bind(R.post, true);
    vkCmdDraw(C, 3, 1, 0, 0);
    if (R.ui_count) { bind(R.ui, true); vkCmdDraw(C, 4, R.ui_count, 0, 0); }
    vkCmdEndRendering(C);
#ifdef HOST_TEST
    barrier(C, shown, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy cp = {0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {(u32)R.ow, (u32)R.oh, 1}};
    vkCmdCopyImageToBuffer(C, shown.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, R.readback.b, 1, &cp);
#else
    barrier(C, shown, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
#endif
    mark();
    VK(vkEndCommandBuffer(C));
    R.history = out;

    VkCommandBufferSubmitInfo ci = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, C, 0};
    VkSubmitInfo2 s = {VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    s.commandBufferInfoCount = 1;
    s.pCommandBufferInfos = &ci;
#ifndef HOST_TEST
    VkSemaphoreSubmitInfo wait = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, r.acquired, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0};
    VkSemaphoreSubmitInfo done = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, nullptr, R.rendered[index], 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0};
    s.waitSemaphoreInfoCount = s.signalSemaphoreInfoCount = 1;
    s.pWaitSemaphoreInfos = &wait;
    s.pSignalSemaphoreInfos = &done;
#endif
    VK(vkQueueSubmit2(R.queue, 1, &s, r.fence));
    g_stats.cpu_ms = (float)(clock_ms() - t1);
    (void)t0;
#ifndef HOST_TEST
    VkPresentInfoKHR p = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &R.rendered[index], 1, &R.chain, &index, nullptr};
    VK(vkQueuePresentKHR(R.queue, &p));
#endif
}
bool render_capture(u32 *rgba, int &w, int &h) {
    w = R.ow;
    h = R.oh;
    if (!R.readback.map) return false;
    VK(vkQueueWaitIdle(R.queue));
    memcpy(rgba, R.readback.map, (size_t)w * h * 4);
    return true;
}
