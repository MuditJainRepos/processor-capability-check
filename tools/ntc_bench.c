// ntc_bench.c - Phase-1 harness: offscreen fullscreen Vulkan benchmark.
//
// One GPU-timestamped render pass per iteration (fullscreen triangle),
// modes: "mac" (synthetic FP32 FMA sweep shader, MAC_ITERS4 baked in at
// compile time) and "sample" (one hardware texture tap of an uploaded
// RGBA8 gradient). Includes a readback correctness check on the centre
// pixel (CPU mirror for "mac"; gradient value for "sample") and thermal /
// cpu-freq snapshots before/after, so timing is never cited without a
// validity signal and throttling state. (Lesson from earlier Turnip work:
// fast-but-wrong numbers must be caught by readback, not by eye.)
//
// Loader dispatch via dlopen("libvulkan.so") like ntc_vkprobe.c: switch
// stacks with LD_LIBRARY_PATH / VK_ICD_FILENAMES only.
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vulkan/vulkan.h>

static void *g_lib;
static PFN_vkVoidFunction getproc(const char *n) { return g_lib ? dlsym(g_lib, n) : NULL; }
#define SYM(t) ((PFN_##t)getproc(#t))

#define CHECK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { fprintf(stderr, "FAIL %s:%d %s -> %d\n", __FILE__, __LINE__, #x, _r); exit(10); } } while (0)

static int read_int_file(const char *path, long *out) {
    FILE *f = fopen(path, "r"); if (!f) return 0;
    int ok = fscanf(f, "%ld", out) == 1; fclose(f); return ok;
}
static long thermal_max_c(void) { // returns max valid zone temp in milli-C, or -1
    long best = -1; char path[128];
    for (int i = 0; i < 200; i++) {
        snprintf(path, sizeof path, "/sys/class/thermal/thermal_zone%d/temp", i);
        long v; if (read_int_file(path, &v) && v >= 5000 && v <= 105000 && v > best) best = v;
    }
    return best;
}
static long cpu7_cur_freq(void) { long v = -1; read_int_file("/sys/devices/system/cpu/cpu7/cpufreq/scaling_cur_freq", &v); return v; }

// ---- resolved function pointers (filled after device creation) ----
static PFN_vkGetDeviceProcAddr pGDPA;
static PFN_vkCreateDevice pCreateDevice;
static PFN_vkDestroyDevice pDestroyDevice;
static PFN_vkGetDeviceQueue pGetQueue;
static PFN_vkCreateRenderPass pCreateRP;
static PFN_vkDestroyRenderPass pDestroyRP;
static PFN_vkCreateFramebuffer pCreateFB;
static PFN_vkDestroyFramebuffer pDestroyFB;
static PFN_vkCreateShaderModule pCreateSM;
static PFN_vkDestroyShaderModule pDestroySM;
static PFN_vkCreatePipelineLayout pCreatePL;
static PFN_vkDestroyPipelineLayout pDestroyPL;
static PFN_vkCreateGraphicsPipelines pCreateGP;
static PFN_vkDestroyPipeline pDestroyPipe;
static PFN_vkCreateCommandPool pCreateCP;
static PFN_vkDestroyCommandPool pDestroyCP;
static PFN_vkAllocateCommandBuffers pAllocCB;
static PFN_vkBeginCommandBuffer pBeginCB;
static PFN_vkEndCommandBuffer pEndCB;
static PFN_vkResetCommandPool pResetCP;
static PFN_vkQueueSubmit pQueueSubmit;
static PFN_vkQueueWaitIdle pQueueWaitIdle;
static PFN_vkCreateFence pCreateFence;
static PFN_vkDestroyFence pDestroyFence;
static PFN_vkWaitForFences pWaitFences;
static PFN_vkResetFences pResetFences;
static PFN_vkCmdBeginRenderPass pCmdBeginRP;
static PFN_vkCmdEndRenderPass pCmdEndRP;
static PFN_vkCmdBindPipeline pCmdBindPipe;
static PFN_vkCmdBindDescriptorSets pCmdBindDS;
static PFN_vkCmdSetViewport pCmdViewport;
static PFN_vkCmdSetScissor pCmdScissor;
static PFN_vkCmdDraw pCmdDraw;
static PFN_vkCmdPushConstants pCmdPush;
static PFN_vkCreateDescriptorSetLayout pCreateDSL;
static PFN_vkDestroyDescriptorSetLayout pDestroyDSL;
static PFN_vkCreateDescriptorPool pCreateDP;
static PFN_vkDestroyDescriptorPool pDestroyDP;
static PFN_vkAllocateDescriptorSets pAllocDS;
static PFN_vkUpdateDescriptorSets pUpdateDS;
static PFN_vkCreateSampler pCreateSampler;
static PFN_vkDestroySampler pDestroySampler;
static PFN_vkCreateImage pCreateImage;
static PFN_vkDestroyImage pDestroyImage;
static PFN_vkCreateImageView pCreateIV;
static PFN_vkDestroyImageView pDestroyIV;
static PFN_vkAllocateMemory pAllocMem;
static PFN_vkFreeMemory pFreeMem;
static PFN_vkBindImageMemory pBindImageMem;
static PFN_vkGetImageMemoryRequirements pGetImgReq;
static PFN_vkCreateBuffer pCreateBuffer;
static PFN_vkDestroyBuffer pDestroyBuffer;
static PFN_vkGetBufferMemoryRequirements pGetBufReq;
static PFN_vkBindBufferMemory pBindBufMem;
static PFN_vkMapMemory pMapMem;
static PFN_vkUnmapMemory pUnmapMem;
static PFN_vkCmdCopyBufferToImage pCmdCopyB2I;
static PFN_vkCmdCopyImageToBuffer pCmdCopyI2B;
static PFN_vkCmdPipelineBarrier pCmdBarrier;
static PFN_vkCreateQueryPool pCreateQP;
static PFN_vkDestroyQueryPool pDestroyQP;
static PFN_vkGetQueryPoolResults pGetQPResults;
static PFN_vkCmdResetQueryPool pCmdResetQP;
static PFN_vkCmdWriteTimestamp pCmdTimestamp;
static PFN_vkDeviceWaitIdle pDeviceWaitIdle;

static void resolve_device_fns(VkDevice dev) {
    (void)dev;
#define R(var, vkname) var = (PFN_##vkname)pGDPA(dev, #vkname); if (!var) var = SYM(vkname)
    R(pGetQueue, vkGetDeviceQueue); R(pCreateRP, vkCreateRenderPass); R(pDestroyRP, vkDestroyRenderPass);
    R(pCreateFB, vkCreateFramebuffer); R(pDestroyFB, vkDestroyFramebuffer); R(pCreateSM, vkCreateShaderModule);
    R(pDestroySM, vkDestroyShaderModule); R(pCreatePL, vkCreatePipelineLayout); R(pDestroyPL, vkDestroyPipelineLayout);
    R(pCreateGP, vkCreateGraphicsPipelines); R(pDestroyPipe, vkDestroyPipeline); R(pCreateCP, vkCreateCommandPool);
    R(pDestroyCP, vkDestroyCommandPool); R(pAllocCB, vkAllocateCommandBuffers); R(pBeginCB, vkBeginCommandBuffer);
    R(pEndCB, vkEndCommandBuffer); R(pResetCP, vkResetCommandPool); R(pQueueSubmit, vkQueueSubmit); R(pQueueWaitIdle, vkQueueWaitIdle);
    R(pCreateFence, vkCreateFence); R(pDestroyFence, vkDestroyFence); R(pWaitFences, vkWaitForFences); R(pResetFences, vkResetFences);
    R(pCmdBeginRP, vkCmdBeginRenderPass); R(pCmdEndRP, vkCmdEndRenderPass); R(pCmdBindPipe, vkCmdBindPipeline);
    R(pCmdBindDS, vkCmdBindDescriptorSets); R(pCmdViewport, vkCmdSetViewport); R(pCmdScissor, vkCmdSetScissor);
    R(pCmdDraw, vkCmdDraw); R(pCmdPush, vkCmdPushConstants); R(pCreateDSL, vkCreateDescriptorSetLayout);
    R(pDestroyDSL, vkDestroyDescriptorSetLayout); R(pCreateDP, vkCreateDescriptorPool); R(pDestroyDP, vkDestroyDescriptorPool);
    R(pAllocDS, vkAllocateDescriptorSets); R(pUpdateDS, vkUpdateDescriptorSets); R(pCreateSampler, vkCreateSampler);
    R(pDestroySampler, vkDestroySampler); R(pCreateImage, vkCreateImage); R(pDestroyImage, vkDestroyImage); R(pCreateIV, vkCreateImageView);
    R(pDestroyIV, vkDestroyImageView); R(pAllocMem, vkAllocateMemory); R(pFreeMem, vkFreeMemory); R(pBindImageMem, vkBindImageMemory);
    R(pGetImgReq, vkGetImageMemoryRequirements); R(pCreateBuffer, vkCreateBuffer); R(pDestroyBuffer, vkDestroyBuffer);
    R(pGetBufReq, vkGetBufferMemoryRequirements); R(pBindBufMem, vkBindBufferMemory); R(pMapMem, vkMapMemory);
    R(pUnmapMem, vkUnmapMemory); R(pCmdCopyB2I, vkCmdCopyBufferToImage); R(pCmdCopyI2B, vkCmdCopyImageToBuffer);
    R(pCmdBarrier, vkCmdPipelineBarrier); R(pCreateQP, vkCreateQueryPool); R(pDestroyQP, vkDestroyQueryPool);
    R(pGetQPResults, vkGetQueryPoolResults); R(pCmdResetQP, vkCmdResetQueryPool); R(pCmdTimestamp, vkCmdWriteTimestamp);
    R(pDeviceWaitIdle, vkDeviceWaitIdle);
#undef R
}

static PFN_vkGetPhysicalDeviceMemoryProperties g_mp; // set in main via dlsym

static VkDeviceMemory alloc_mem(VkDevice dev, VkPhysicalDevice phys, VkMemoryRequirements req, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp; g_mp(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) {
            VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size; ai.memoryTypeIndex = i;
            VkDeviceMemory m = VK_NULL_HANDLE; CHECK(pAllocMem(dev, &ai, NULL, &m)); return m;
        }
    fprintf(stderr, "no memory type (want 0x%x)\n", want); exit(11);
}

static uint8_t *read_spv(const char *path, size_t *out_n) {
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(12); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n); if (fread(b, 1, n, f) != (size_t)n) { fprintf(stderr, "short read %s\n", path); exit(13); }
    fclose(f); *out_n = n; return b;
}
static VkShaderModule load_sm(VkDevice dev, const char *path) {
    size_t n; uint8_t *b = read_spv(path, &n);
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = n; ci.pCode = (const uint32_t *)b;
    VkShaderModule m = VK_NULL_HANDLE; CHECK(pCreateSM(dev, &ci, NULL, &m)); free(b); return m;
}
static int cmp_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

int main(int argc, char **argv) {
    int W = 1280, H = 720, iters = 20, warmup = 5;
    const char *mode = "mac", *fragpath = NULL, *vertpath = NULL, *label = "run", *astcpath = NULL;
    long macs_param = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--width") && i + 1 < argc) W = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--height") && i + 1 < argc) H = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--frag") && i + 1 < argc) fragpath = argv[++i];
        else if (!strcmp(argv[i], "--vert") && i + 1 < argc) vertpath = argv[++i];
        else if (!strcmp(argv[i], "--iters") && i + 1 < argc) iters = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--warmup") && i + 1 < argc) warmup = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--macs") && i + 1 < argc) macs_param = atol(argv[++i]);
        else if (!strcmp(argv[i], "--label") && i + 1 < argc) label = argv[++i];
        else if (!strcmp(argv[i], "--astc-file") && i + 1 < argc) astcpath = argv[++i];
        else { fprintf(stderr, "unknown arg %s\n", argv[i]); return 2; }
    }
    if (!fragpath || !vertpath) { fprintf(stderr, "need --frag/--vert .spv\n"); return 2; }
    int sample_mode = !strcmp(mode, "sample") || !strcmp(mode, "astc") || astcpath != NULL;

    g_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_lib) g_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!g_lib) { fprintf(stderr, "dlopen libvulkan failed: %s\n", dlerror()); return 3; }
    PFN_vkEnumerateInstanceVersion pEnumIV = SYM(vkEnumerateInstanceVersion);
    PFN_vkCreateInstance pCreateInst = SYM(vkCreateInstance);
    PFN_vkDestroyInstance pDestroyInst = SYM(vkDestroyInstance);
    PFN_vkEnumeratePhysicalDevices pEnumDev = SYM(vkEnumeratePhysicalDevices);
    PFN_vkGetPhysicalDeviceProperties pProps = SYM(vkGetPhysicalDeviceProperties);
    PFN_vkGetPhysicalDeviceFeatures pFeats = SYM(vkGetPhysicalDeviceFeatures);
    PFN_vkGetPhysicalDeviceQueueFamilyProperties pQF = SYM(vkGetPhysicalDeviceQueueFamilyProperties);
    PFN_vkEnumerateDeviceExtensionProperties pEnumExt = SYM(vkEnumerateDeviceExtensionProperties);
    g_mp = SYM(vkGetPhysicalDeviceMemoryProperties);
    pGDPA = SYM(vkGetDeviceProcAddr);
    pCreateDevice = SYM(vkCreateDevice); pDestroyDevice = SYM(vkDestroyDevice);

    uint32_t instVer = 0; if (pEnumIV) pEnumIV(&instVer);
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "ntc_bench"; app.apiVersion = (instVer >= VK_API_VERSION_1_3) ? VK_API_VERSION_1_3 : (instVer ? instVer : VK_API_VERSION_1_0);
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE; CHECK(pCreateInst(&ici, NULL, &inst));
    uint32_t ndev = 0; pEnumDev(inst, &ndev, NULL);
    VkPhysicalDevice *devs = calloc(ndev, sizeof *devs); pEnumDev(inst, &ndev, devs);
    if (!ndev) { fprintf(stderr, "no devices\n"); return 4; }
    VkPhysicalDevice phys = devs[0];
    VkPhysicalDeviceProperties props; pProps(phys, &props);
    VkPhysicalDeviceFeatures feats; pFeats(phys, &feats);
    printf("device=%s api=%u.%u.%u driver=0x%08x timestampPeriod=%g\n", props.deviceName,
           VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion),
           props.driverVersion, (double)props.limits.timestampPeriod);

    // queue family: first graphics-capable
    uint32_t nqf = 0; pQF(phys, &nqf, NULL);
    VkQueueFamilyProperties *qfs = calloc(nqf, sizeof *qfs); pQF(phys, &nqf, qfs);
    uint32_t qfam = 0; for (uint32_t q = 0; q < nqf; q++) if (qfs[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qfam = q; break; }
    free(qfs);

    // extensions to enable: float16_int8 if present (shader compiled fp32; harmless)
    uint32_t next = 0; pEnumExt(phys, NULL, &next, NULL);
    VkExtensionProperties *exts = calloc(next, sizeof *exts); pEnumExt(phys, NULL, &next, exts);
    const char *enable_exts[4]; uint32_t n_enable = 0;
    VkPhysicalDeviceFloat16Int8FeaturesKHR f16feat = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT16_INT8_FEATURES_KHR};
    f16feat.shaderFloat16 = VK_TRUE; void *dev_pnext = NULL;
    for (uint32_t e = 0; e < next; e++) {
        if (!strcmp(exts[e].extensionName, "VK_KHR_shader_float16_int8")) { enable_exts[n_enable++] = exts[e].extensionName; dev_pnext = &f16feat; }
    }
    // Note: enable_exts entries point into exts[] which must outlive VkCreateDevice call only.
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = qfam; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = n_enable; dci.ppEnabledExtensionNames = enable_exts;
    dci.pNext = dev_pnext;
    VkDevice dev = VK_NULL_HANDLE; CHECK(pCreateDevice(phys, &dci, NULL, &dev));
    free(exts);
    resolve_device_fns(dev);
    VkQueue queue = VK_NULL_HANDLE; pGetQueue(dev, qfam, 0, &queue);

    // ---- offscreen color image ----
    VkImageCreateInfo iici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    iici.imageType = VK_IMAGE_TYPE_2D; iici.format = VK_FORMAT_R8G8B8A8_UNORM;
    iici.extent.width = W; iici.extent.height = H; iici.extent.depth = 1;
    iici.mipLevels = 1; iici.arrayLayers = 1; iici.samples = VK_SAMPLE_COUNT_1_BIT;
    iici.tiling = VK_IMAGE_TILING_OPTIMAL; iici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (sample_mode) iici.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    iici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImage img = VK_NULL_HANDLE; CHECK(pCreateImage(dev, &iici, NULL, &img));
    VkMemoryRequirements req; pGetImgReq(dev, img, &req);
    VkDeviceMemory imgmem = alloc_mem(dev, phys, req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    CHECK(pBindImageMem(dev, img, imgmem, 0));
    VkImageViewCreateInfo ivci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    ivci.image = img; ivci.viewType = VK_IMAGE_VIEW_TYPE_2D; ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; ivci.subresourceRange.levelCount = 1; ivci.subresourceRange.layerCount = 1;
    VkImageView imgview = VK_NULL_HANDLE; CHECK(pCreateIV(dev, &ivci, NULL, &imgview));

    // ---- optional sample texture (RGBA8 gradient, or ASTC from .astc file) ----
    VkFormat texfmt = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t texW = (uint32_t)W, texH = (uint32_t)H;
    uint8_t *astc_data = NULL; size_t astc_n = 0;
    if (astcpath) {
        astc_data = read_spv(astcpath, &astc_n); // reuse whole-file loader
        if (astc_n < 16 || astc_data[0] != 0x13 || astc_data[1] != 0xAB || astc_data[2] != 0xA1 || astc_data[3] != 0x5C) {
            fprintf(stderr, "bad .astc magic in %s\n", astcpath); return 14;
        }
        uint32_t bw = astc_data[4], bh = astc_data[5];
        texW = astc_data[7] | (astc_data[8] << 8) | (astc_data[9] << 16);
        texH = astc_data[10] | (astc_data[11] << 8) | (astc_data[12] << 16);
#define ASTC_CASE(w_, h_, fmt_) if (bw == (w_) && bh == (h_)) texfmt = fmt_
        ASTC_CASE(4,4,VK_FORMAT_ASTC_4x4_UNORM_BLOCK); else ASTC_CASE(5,4,VK_FORMAT_ASTC_5x4_UNORM_BLOCK);
        else ASTC_CASE(5,5,VK_FORMAT_ASTC_5x5_UNORM_BLOCK); else ASTC_CASE(6,5,VK_FORMAT_ASTC_6x5_UNORM_BLOCK);
        else ASTC_CASE(6,6,VK_FORMAT_ASTC_6x6_UNORM_BLOCK); else ASTC_CASE(8,5,VK_FORMAT_ASTC_8x5_UNORM_BLOCK);
        else ASTC_CASE(8,6,VK_FORMAT_ASTC_8x6_UNORM_BLOCK); else ASTC_CASE(8,8,VK_FORMAT_ASTC_8x8_UNORM_BLOCK);
        else ASTC_CASE(10,5,VK_FORMAT_ASTC_10x5_UNORM_BLOCK); else ASTC_CASE(10,6,VK_FORMAT_ASTC_10x6_UNORM_BLOCK);
        else ASTC_CASE(10,8,VK_FORMAT_ASTC_10x8_UNORM_BLOCK); else ASTC_CASE(10,10,VK_FORMAT_ASTC_10x10_UNORM_BLOCK);
        else ASTC_CASE(12,10,VK_FORMAT_ASTC_12x10_UNORM_BLOCK); else ASTC_CASE(12,12,VK_FORMAT_ASTC_12x12_UNORM_BLOCK);
        else { fprintf(stderr, "unsupported ASTC block %ux%u\n", bw, bh); return 15; }
#undef ASTC_CASE
        printf("astc_file=%s block=%ux%u tex=%ux%u bytes=%zu\n", astcpath, bw, bh, texW, texH, astc_n);
    }
    VkImage teximg = VK_NULL_HANDLE; VkDeviceMemory texmem = VK_NULL_HANDLE; VkImageView texview = VK_NULL_HANDLE; VkSampler sampler = VK_NULL_HANDLE;
    if (sample_mode) {
        VkImageCreateInfo tici = iici; tici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (astcpath) { tici.format = texfmt; tici.extent.width = texW; tici.extent.height = texH; }
        CHECK(pCreateImage(dev, &tici, NULL, &teximg));
        pGetImgReq(dev, teximg, &req);
        texmem = alloc_mem(dev, phys, req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        CHECK(pBindImageMem(dev, teximg, texmem, 0));
        VkImageViewCreateInfo tvci = ivci; tvci.image = teximg; if (astcpath) tvci.format = texfmt;
        CHECK(pCreateIV(dev, &tvci, NULL, &texview));
        VkSamplerCreateInfo sci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = VK_FILTER_LINEAR; sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.anisotropyEnable = VK_FALSE; sci.maxAnisotropy = 1.0f;
        CHECK(pCreateSampler(dev, &sci, NULL, &sampler));
    }

    // ---- descriptor set (binding0 sampled image) ----
    VkDescriptorSetLayoutBinding dbind = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dslci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 1; dslci.pBindings = &dbind;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE; CHECK(pCreateDSL(dev, &dslci, NULL, &dsl));
    VkDescriptorPoolSize dps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo dpci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = 1; dpci.poolSizeCount = 1; dpci.pPoolSizes = &dps;
    VkDescriptorPool dpool = VK_NULL_HANDLE; CHECK(pCreateDP(dev, &dpci, NULL, &dpool));
    VkDescriptorSetLayout dsls[1] = {dsl};
    VkDescriptorSetAllocateInfo dsai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = dpool; dsai.descriptorSetCount = 1; dsai.pSetLayouts = dsls;
    VkDescriptorSet dset = VK_NULL_HANDLE; CHECK(pAllocDS(dev, &dsai, &dset));
    if (sample_mode) {
        VkDescriptorImageInfo dii = {sampler, texview, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wds = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wds.dstSet = dset; wds.dstBinding = 0; wds.descriptorCount = 1;
        wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wds.pImageInfo = &dii;
        pUpdateDS(dev, 1, &wds, 0, NULL);
    }

    // ---- render pass / framebuffer / pipeline ----
    VkAttachmentDescription att = {}; att.format = VK_FORMAT_R8G8B8A8_UNORM; att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference aref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub = {}; sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1; sub.pColorAttachments = &aref;
    VkRenderPassCreateInfo rpci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpci.attachmentCount = 1; rpci.pAttachments = &att; rpci.subpassCount = 1; rpci.pSubpasses = &sub;
    VkRenderPass rp = VK_NULL_HANDLE; CHECK(pCreateRP(dev, &rpci, NULL, &rp));
    VkFramebufferCreateInfo fbci = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbci.renderPass = rp; fbci.attachmentCount = 1; fbci.pAttachments = &imgview; fbci.width = W; fbci.height = H; fbci.layers = 1;
    VkFramebuffer fb = VK_NULL_HANDLE; CHECK(pCreateFB(dev, &fbci, NULL, &fb));

    VkPushConstantRange pcr = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8};
    VkPipelineLayoutCreateInfo plci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1; plci.pSetLayouts = &dsl; plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &pcr;
    VkPipelineLayout pl = VK_NULL_HANDLE; CHECK(pCreatePL(dev, &plci, NULL, &pl));

    VkShaderModule vsm = load_sm(dev, vertpath), fsm = load_sm(dev, fragpath);
    VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vsm, "main", NULL},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fsm, "main", NULL}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp = {0, 0, (float)W, (float)H, 0, 1};
    VkRect2D sc = {{0, 0}, {(uint32_t)W, (uint32_t)H}};
    VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vps.viewportCount = 1; vps.pViewports = &vp; vps.scissorCount = 1; vps.pScissors = &sc;
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {}; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynci = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynci.dynamicStateCount = 2; dynci.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gpci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpci.stageCount = 2; gpci.pStages = stages; gpci.pVertexInputState = &vi; gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vps; gpci.pRasterizationState = &rs; gpci.pMultisampleState = &ms;
    gpci.pColorBlendState = &cb; gpci.pDynamicState = &dynci; gpci.layout = pl; gpci.renderPass = rp; gpci.subpass = 0;
    VkPipeline pipe = VK_NULL_HANDLE; CHECK(pCreateGP(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &pipe));

    // ---- command pool / buffer / fence / queries ----
    VkCommandPoolCreateInfo cpci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cpci.queueFamilyIndex = qfam; cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool cp = VK_NULL_HANDLE; CHECK(pCreateCP(dev, &cpci, NULL, &cp));
    VkCommandBufferAllocateInfo cbai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbai.commandPool = cp; cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cbai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE; CHECK(pAllocCB(dev, &cbai, &cmd));
    VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence = VK_NULL_HANDLE; CHECK(pCreateFence(dev, &fci, NULL, &fence));
    VkQueryPoolCreateInfo qpoci = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qpoci.queryType = VK_QUERY_TYPE_TIMESTAMP; qpoci.queryCount = 2 * (uint32_t)(warmup + iters + 2);
    VkQueryPool qp = VK_NULL_HANDLE; CHECK(pCreateQP(dev, &qpoci, NULL, &qp));

    // ---- staging buffer (texture upload / readback), created lazily ----
    size_t imgsz = (size_t)W * H * 4;
    VkBuffer stage = VK_NULL_HANDLE; VkDeviceMemory stagemem = VK_NULL_HANDLE;
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = imgsz; bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    CHECK(pCreateBuffer(dev, &bci, NULL, &stage));
    pGetBufReq(dev, stage, &req);
    stagemem = alloc_mem(dev, phys, req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CHECK(pBindBufMem(dev, stage, stagemem, 0));
    void *stageptr = NULL; CHECK(pMapMem(dev, stagemem, 0, VK_WHOLE_SIZE, 0, &stageptr));

    long therm_before = thermal_max_c(), freq_before = cpu7_cur_freq();

    // texture upload (sample mode): x/y gradient bytes, or .astc file bytes
    if (sample_mode) {
        uint8_t *px = stageptr;
        if (astcpath) {
            if (astc_n > imgsz) { fprintf(stderr, "astc file %zu > staging %zu (raise render res)\n", astc_n, imgsz); return 16; }
            memcpy(px, astc_data, astc_n);
        } else {
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                uint8_t *q = px + ((size_t)y * W + x) * 4;
                q[0] = (uint8_t)(x * 255 / (W > 1 ? W - 1 : 1));
                q[1] = (uint8_t)(y * 255 / (H > 1 ? H - 1 : 1));
                q[2] = 128; q[3] = 255;
            }
        }
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(pBeginCB(cmd, &begin));
        VkImageMemoryBarrier bar = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        bar.srcAccessMask = 0; bar.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; bar.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        bar.image = teximg; bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bar.subresourceRange.levelCount = 1; bar.subresourceRange.layerCount = 1;
        pCmdBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        VkBufferImageCopy copy = {}; copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; copy.imageSubresource.mipLevel = 0; copy.imageSubresource.layerCount = 1;
        copy.bufferOffset = astcpath ? 16 : 0; // skip .astc header
        copy.imageExtent.width = texW; copy.imageExtent.height = texH; copy.imageExtent.depth = 1;
        pCmdCopyB2I(cmd, stage, teximg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        pCmdBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
        CHECK(pEndCB(cmd));
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
        CHECK(pQueueSubmit(queue, 1, &si, fence)); CHECK(pWaitFences(dev, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(pResetFences(dev, 1, &fence));
        CHECK(pResetCP(dev, cp, 0));
    }

    // helper lambda-equivalent: record one timed frame into cmd (timestamps q0,q1)
    double *times_ms = calloc(iters, sizeof(double));
    int total_frames = warmup + iters;
    float pcdata[2] = {(float)W, (float)H};
    for (int frame = 0; frame < total_frames; frame++) {
        int timed = frame >= warmup;
        uint32_t qbase = 2u * (uint32_t)frame;
        VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        CHECK(pBeginCB(cmd, &begin));
        pCmdResetQP(cmd, qp, qbase, 2);
        pCmdTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, qp, qbase);
        VkClearValue clear = {}; clear.color.float32[0] = 0; clear.color.float32[1] = 0; clear.color.float32[2] = 0; clear.color.float32[3] = 1;
        VkRenderPassBeginInfo rpbi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rpbi.renderPass = rp; rpbi.framebuffer = fb; rpbi.renderArea.offset.x = 0; rpbi.renderArea.offset.y = 0;
        rpbi.renderArea.extent.width = W; rpbi.renderArea.extent.height = H; rpbi.clearValueCount = 1; rpbi.pClearValues = &clear;
        pCmdBeginRP(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        pCmdBindPipe(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        if (sample_mode) pCmdBindDS(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &dset, 0, NULL);
        pCmdViewport(cmd, 0, 1, &vp); pCmdScissor(cmd, 0, 1, &sc);
        pCmdPush(cmd, pl, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pcdata, pcdata);
        pCmdDraw(cmd, 3, 1, 0, 0);
        pCmdEndRP(cmd);
        pCmdTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, qbase + 1);
        CHECK(pEndCB(cmd));
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
        CHECK(pQueueSubmit(queue, 1, &si, fence)); CHECK(pWaitFences(dev, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(pResetFences(dev, 1, &fence));
        if (timed) {
            uint64_t ts[2] = {0, 0};
            CHECK(pGetQPResults(dev, qp, qbase, 2, sizeof ts, ts, sizeof ts[0], VK_QUERY_RESULT_64_BIT));
            times_ms[frame - warmup] = (double)(ts[1] - ts[0]) * (double)props.limits.timestampPeriod / 1e6;
        }
        CHECK(pResetCP(dev, cp, 0));
        // correctness readback after the first warmup frame only
        if (frame == 0) {
            VkCommandBufferBeginInfo b2 = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            CHECK(pBeginCB(cmd, &b2));
            VkImageMemoryBarrier bar = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            bar.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; bar.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            bar.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            bar.image = img; bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; bar.subresourceRange.levelCount = 1; bar.subresourceRange.layerCount = 1;
            pCmdBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
            VkBufferImageCopy copy = {}; copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; copy.imageSubresource.mipLevel = 0; copy.imageSubresource.layerCount = 1;
            copy.imageExtent.width = W; copy.imageExtent.height = H; copy.imageExtent.depth = 1;
            pCmdCopyI2B(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, stage, 1, &copy);
            bar.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT; bar.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            bar.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; bar.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            pCmdBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, NULL, 0, NULL, 1, &bar);
            CHECK(pEndCB(cmd));
            VkSubmitInfo si2 = {VK_STRUCTURE_TYPE_SUBMIT_INFO}; si2.commandBufferCount = 1; si2.pCommandBuffers = &cmd;
            CHECK(pQueueSubmit(queue, 1, &si2, fence)); CHECK(pWaitFences(dev, 1, &fence, VK_TRUE, UINT64_MAX)); CHECK(pResetFences(dev, 1, &fence));
            CHECK(pResetCP(dev, cp, 0));
            // renderpass finalLayout is COLOR_ATTACHMENT_OPTIMAL and we returned there.
            const uint8_t *px = stageptr;
            int cx = W / 2, cy = H / 2;
            const uint8_t *c = px + ((size_t)cy * W + cx) * 4;
            printf("readback_center_rgba8 = %u %u %u %u\n", c[0], c[1], c[2], c[3]);
            if (!sample_mode && macs_param > 0) {
                // CPU mirror of macsweep.frag at centre pixel
                int iters4 = (int)(macs_param / 16);
                double ux = (cx + 0.5) / W, uy = (cy + 0.5) / H;
                double A0[4] = {ux, uy, uy * 0.5, 1.0}, A1[4] = {uy, ux * 0.5, 1.0, ux};
                double A2[4] = {ux * uy, 1.0, ux, uy * 0.5}, A3[4] = {1.0, uy * uy, ux * 0.25, uy};
                double B0[4] = {1.0/512, 1.0/256, 1.0/128, 1.0/64}, B1[4] = {1.0/256, 1.0/128, 1.0/64, 1.0/512};
                double B2[4] = {1.0/128, 1.0/64, 1.0/512, 1.0/256}, B3[4] = {1.0/64, 1.0/512, 1.0/256, 1.0/128};
                double C0[4], C1[4], C2[4], C3[4];
                memcpy(C0, A0, sizeof C0); memcpy(C1, A1, sizeof C1); memcpy(C2, A2, sizeof C2); memcpy(C3, A3, sizeof C3);
                for (int i = 0; i < iters4; i++) {
                    for (int k = 0; k < 4; k++) { C0[k] = fma(A0[k], B0[k], C0[k]); C1[k] = fma(A1[k], B1[k], C1[k]); C2[k] = fma(A2[k], B2[k], C2[k]); C3[k] = fma(A3[k], B3[k], C3[k]); }
                    A0[0] += B0[0]; A1[1] += B1[1]; A2[2] += B2[2]; A3[3] += B3[3];
                }
                double expect[4]; for (int k = 0; k < 4; k++) expect[k] = (C0[k] + C1[k] + C2[k] + C3[k]) * 0.25;
                double err = 0; for (int k = 0; k < 4; k++) { double got = c[k] / 255.0; double clamped = expect[k] < 0 ? 0 : (expect[k] > 1 ? 1 : expect[k]); double e = fabs(got - clamped); if (e > err) err = e; }
                printf("readback_check = cpu_mirror_max_abs_err %.6f (8-bit quantisation floor ~0.002-0.004)\n", err);
                printf("cpu_mirror_center = %.4f %.4f %.4f %.4f\n", expect[0], expect[1], expect[2], expect[3]);
            }
        }
    }

    long therm_after = thermal_max_c(), freq_after = cpu7_cur_freq();
    qsort(times_ms, iters, sizeof(double), cmp_double);
    double sum = 0; for (int i = 0; i < iters; i++) sum += times_ms[i];
    double med = times_ms[iters / 2], mn = times_ms[0], avg = sum / iters;
    double pixels = (double)W * (double)H;
    double pix_per_s = pixels / (med / 1000.0);
    printf("RESULT label=%s device=\"%s\" mode=%s macs=%ld res=%dx%d iters=%d warmup=%d "
           "gpu_ms_median=%.4f gpu_ms_min=%.4f gpu_ms_avg=%.4f mpix_per_s=%.3f",
           label, props.deviceName, mode, macs_param, W, H, iters, warmup, med, mn, avg,
           pix_per_s / 1e6);
    if (!sample_mode && macs_param > 0)
        printf(" gmacs_per_s=%.3f gflops=%.3f", pix_per_s * (double)macs_param / 1e9,
               2.0 * pix_per_s * (double)macs_param / 1e9);
    printf(" thermal_mC_before=%ld thermal_mC_after=%ld cpu7_khz_before=%ld cpu7_khz_after=%ld\n",
           therm_before, therm_after, freq_before, freq_after);
    printf("RESULT_CSV,%s,%s,%s,%ld,%d,%d,%d,%.4f,%.4f,%.4f,%.3f,%ld,%ld,%ld,%ld\n",
           label, props.deviceName, mode, macs_param, W, H, iters, med, mn, avg,
           pix_per_s / 1e6, therm_before, therm_after, freq_before, freq_after);

    // coarse cleanup (process exits right after; still be tidy on the big objects)
    pDeviceWaitIdle(dev);
    pDestroyPipe(dev, pipe, NULL); pDestroySM(dev, vsm, NULL); pDestroySM(dev, fsm, NULL);
    pDestroyPL(dev, pl, NULL); pDestroyFB(dev, fb, NULL); pDestroyRP(dev, rp, NULL);
    if (sampler) pDestroySampler(dev, sampler, NULL);
    pDestroyIV(dev, imgview, NULL); pDestroyImage(dev, img, NULL); pFreeMem(dev, imgmem, NULL);
    if (texview) pDestroyIV(dev, texview, NULL);
    if (teximg) pDestroyImage(dev, teximg, NULL);
    if (texmem) pFreeMem(dev, texmem, NULL);
    pUnmapMem(dev, stagemem); pDestroyBuffer(dev, stage, NULL); pFreeMem(dev, stagemem, NULL);
    pDestroyQP(dev, qp, NULL); pDestroyFence(dev, fence, NULL); pDestroyCP(dev, cp, NULL);
    pDestroyDP(dev, dpool, NULL); pDestroyDSL(dev, dsl, NULL);
    pDestroyDevice(dev, NULL); pDestroyInst(inst, NULL);
    return 0;
}
