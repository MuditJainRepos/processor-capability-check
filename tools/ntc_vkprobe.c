// ntc_vkprobe.c - Phase-0 capability probe for mobile NTC work.
//
// dlopen("libvulkan.so") + vkGetInstanceProcAddr dispatch, so the SAME
// binary runs against every loader stack by switching environment:
//   * proprietary: LD_LIBRARY_PATH=<shim with libvulkan.so -> /system/lib64/libvulkan.so>
//                  (Android loader finds the vendor ICD itself)
//   * generic loader + Turnip ICD:
//                  LD_LIBRARY_PATH=<generic-loader lib dir>:<driver lib dir>
//                  VK_ICD_FILENAMES=<icd>.json
// This avoids the Termux vulkan-loader-android stub trap (22 KB, Vulkan 1.0
// symbols only) that silently breaks direct-linked Vulkan binaries, which
// need vkGetPhysicalDeviceFeatures2 (1.1+) resolved via GetInstanceProcAddr.
//
// Prints: instance/device apiVersion, properties, features (incl. 1.2
// storageBuffer8BitAccess / timelineSemaphore / bufferDeviceAddress),
// device extensions of NTC interest, ASTC block format features, queue
// timestamp support, subgroup properties. Text output, stable labels.
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static void *g_lib;
static PFN_vkVoidFunction getproc(const char *name) {
    PFN_vkVoidFunction fn = NULL;
    if (g_lib && name) fn = dlsym(g_lib, name);
    return fn;
}
#define SYM(vkname) ((PFN_##vkname)getproc(#vkname))

static const char *api_str(uint32_t v, char *buf, size_t n) {
    snprintf(buf, n, "%u.%u.%u", VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v), VK_VERSION_PATCH(v));
    return buf;
}
static const char *bitstr(uint32_t f, const char *name) { return (f & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ? name : "-"; }

int main(void) {
    // libvulkan.so may need suffix in search; try plain name first.
    g_lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_GLOBAL);
    if (!g_lib) g_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!g_lib) { fprintf(stderr, "dlopen libvulkan failed: %s\n", dlerror()); return 2; }

    PFN_vkEnumerateInstanceVersion pEnumIV = SYM(vkEnumerateInstanceVersion);
    uint32_t instVer = 0;
    if (pEnumIV) pEnumIV(&instVer);
    char b1[32], b2[32];
    printf("instance_apiVersion=%s (raw 0x%08x)%s\n", api_str(instVer, b1, sizeof b1), instVer,
           pEnumIV ? "" : " [vkEnumerateInstanceVersion unavailable]");

    PFN_vkCreateInstance pCreate = SYM(vkCreateInstance);
    PFN_vkDestroyInstance pDestroy = SYM(vkDestroyInstance);
    PFN_vkEnumeratePhysicalDevices pEnumDev = SYM(vkEnumeratePhysicalDevices);
    PFN_vkGetPhysicalDeviceProperties pProps = SYM(vkGetPhysicalDeviceProperties);
    PFN_vkGetPhysicalDeviceFeatures pFeats = SYM(vkGetPhysicalDeviceFeatures);
    PFN_vkGetPhysicalDeviceQueueFamilyProperties pQF = SYM(vkGetPhysicalDeviceQueueFamilyProperties);
    PFN_vkGetPhysicalDeviceFormatProperties pFmt = SYM(vkGetPhysicalDeviceFormatProperties);
    PFN_vkEnumerateDeviceExtensionProperties pEnumExt = SYM(vkEnumerateDeviceExtensionProperties);
    PFN_vkGetInstanceProcAddr pGIPA = SYM(vkGetInstanceProcAddr);
    PFN_vkGetDeviceProcAddr pGDPA = SYM(vkGetDeviceProcAddr);
    (void)pGDPA;
    if (!pCreate || !pEnumDev) { fprintf(stderr, "core entrypoints missing\n"); return 3; }

    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "ntc_vkprobe"; app.applicationVersion = 1;
    app.pEngineName = "none"; app.engineVersion = 1;
    // Ask for the loader's version (cap 1.3): with apiVersion=1.0 the generic
    // loader filters Features2 pNext chains and 1.2 features read back zero.
    app.apiVersion = (instVer >= VK_API_VERSION_1_3) ? VK_API_VERSION_1_3 : (instVer ? instVer : VK_API_VERSION_1_0);
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = pCreate(&ici, NULL, &inst);
    if (r != VK_SUCCESS) { fprintf(stderr, "vkCreateInstance failed r=%d\n", r); return 4; }
    printf("instance_created=ok\n");

    // Optional 1.1+ entrypoints via instance proc addr (device-independent).
    PFN_vkGetPhysicalDeviceFeatures2 pFeats2 = NULL;
    PFN_vkGetPhysicalDeviceFormatProperties2 pFmt2 = NULL;
    PFN_vkGetPhysicalDeviceProperties2 pProps2 = NULL;
    if (pGIPA) {
        pFeats2 = (PFN_vkGetPhysicalDeviceFeatures2)pGIPA(inst, "vkGetPhysicalDeviceFeatures2");
        pFmt2 = (PFN_vkGetPhysicalDeviceFormatProperties2)pGIPA(inst, "vkGetPhysicalDeviceFormatProperties2");
        pProps2 = (PFN_vkGetPhysicalDeviceProperties2)pGIPA(inst, "vkGetPhysicalDeviceProperties2");
    }
    printf("has_vkGetPhysicalDeviceFeatures2=%d has_FormatProperties2=%d has_Properties2=%d\n",
           pFeats2 != NULL, pFmt2 != NULL, pProps2 != NULL);

    uint32_t ndev = 0;
    pEnumDev(inst, &ndev, NULL);
    VkPhysicalDevice *devs = calloc(ndev ? ndev : 1, sizeof *devs);
    pEnumDev(inst, &ndev, devs);
    printf("device_count=%u\n", ndev);

    static const struct { VkFormat f; const char *n; } astc_blocks[] = {
        {VK_FORMAT_ASTC_4x4_UNORM_BLOCK, "ASTC_4x4"}, {VK_FORMAT_ASTC_5x4_UNORM_BLOCK, "ASTC_5x4"},
        {VK_FORMAT_ASTC_5x5_UNORM_BLOCK, "ASTC_5x5"}, {VK_FORMAT_ASTC_6x5_UNORM_BLOCK, "ASTC_6x5"},
        {VK_FORMAT_ASTC_6x6_UNORM_BLOCK, "ASTC_6x6"}, {VK_FORMAT_ASTC_8x5_UNORM_BLOCK, "ASTC_8x5"},
        {VK_FORMAT_ASTC_8x6_UNORM_BLOCK, "ASTC_8x6"}, {VK_FORMAT_ASTC_8x8_UNORM_BLOCK, "ASTC_8x8"},
        {VK_FORMAT_ASTC_10x5_UNORM_BLOCK, "ASTC_10x5"}, {VK_FORMAT_ASTC_10x6_UNORM_BLOCK, "ASTC_10x6"},
        {VK_FORMAT_ASTC_10x8_UNORM_BLOCK, "ASTC_10x8"}, {VK_FORMAT_ASTC_10x10_UNORM_BLOCK, "ASTC_10x10"},
        {VK_FORMAT_ASTC_12x10_UNORM_BLOCK, "ASTC_12x10"},
        {VK_FORMAT_ASTC_12x12_UNORM_BLOCK, "ASTC_12x12"},
    };
    static const char *watch_ext[] = {
        "VK_KHR_shader_integer_dot_product", "VK_KHR_cooperative_matrix",
        "VK_EXT_cooperative_vector", "VK_KHR_timeline_semaphore",
        "VK_KHR_buffer_device_address", "VK_KHR_shader_float16_int8",
        "VK_EXT_texture_compression_astc_hdr", "VK_ARM_tensors",
        "VK_ARM_data_graph", "VK_QCOM_tile_shading", "VK_EXT_shader_tile_image",
        "VK_KHR_storage_buffer_storage_class", "VK_EXT_sampler_filter_minmax",
        NULL};

    for (uint32_t d = 0; d < ndev; d++) {
        VkPhysicalDevice dev = devs[d];
        VkPhysicalDeviceProperties props; pProps(dev, &props);
        VkPhysicalDeviceFeatures feats; pFeats(dev, &feats);
        printf("-- device[%u] --\n", d);
        printf("name=%s\n", props.deviceName);
        printf("device_apiVersion=%s driverVersion=0x%08x vendorID=0x%04x deviceID=0x%04x type=%u\n",
               api_str(props.apiVersion, b2, sizeof b2), props.driverVersion, props.vendorID, props.deviceID, props.deviceType);
        printf("timestampPeriod_ns=%g maxSamplerAnisotropy=%g maxImageDimension2D=%u\n",
               (double)props.limits.timestampPeriod, (double)props.limits.maxSamplerAnisotropy, props.limits.maxImageDimension2D);
        printf("features: shaderInt16=%u samplerAnisotropy=%u textureCompressionASTC_LDR=%u "
               "textureCompressionETC2=%u textureCompressionBC=%u geometryShader=%u tessellation=%u "
               "fragmentStoresAndAtomics=%u shaderStorageImageWriteWithoutFormat=%u multiViewport=%u\n",
               feats.shaderInt16, feats.samplerAnisotropy, feats.textureCompressionASTC_LDR,
               feats.textureCompressionETC2, feats.textureCompressionBC, feats.geometryShader, feats.tessellationShader,
               feats.fragmentStoresAndAtomics, feats.shaderStorageImageWriteWithoutFormat, feats.multiViewport);

        // 1.2 features chain (also covers timeline/BDA/storage8bit core features).
        if (pFeats2) {
            VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
            VkPhysicalDeviceVulkan11Features f11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
            f11.pNext = &f12;
            VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f2.pNext = &f11;
            pFeats2(dev, &f2);
            printf("vulkan12: storageBuffer8BitAccess=%u storageBuffer16BitAccess=%u timelineSemaphore=%u "
                   "bufferDeviceAddress=%u shaderFloat16=%u shaderInt8=%u\n",
                   f12.storageBuffer8BitAccess, f11.storageBuffer16BitAccess, f12.timelineSemaphore,
                   f12.bufferDeviceAddress, f12.shaderFloat16, f12.shaderInt8);
            // Subgroup props via Properties2 chain.
            if (pProps2) {
                VkPhysicalDeviceSubgroupProperties sp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
                VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
                sp.pNext = NULL; p2.pNext = &sp;
                pProps2(dev, &p2);
                printf("subgroup: size=%u stages=0x%x ops=0x%x quadOpsInAllStages=%u\n",
                       sp.subgroupSize, sp.supportedStages, sp.supportedOperations, sp.quadOperationsInAllStages);
            }
        } else {
            printf("vulkan12: [unavailable - no vkGetPhysicalDeviceFeatures2]\n");
        }

        // Extensions of interest.
        uint32_t next = 0; pEnumExt(dev, NULL, &next, NULL);
        VkExtensionProperties *exts = calloc(next ? next : 1, sizeof *exts);
        pEnumExt(dev, NULL, &next, exts);
        printf("extension_count=%u\n", next);
        for (int i = 0; watch_ext[i]; i++) {
            int found = 0;
            for (uint32_t e = 0; e < next; e++) if (!strcmp(exts[e].extensionName, watch_ext[i])) { found = 1; break; }
            printf("ext %s=%d\n", watch_ext[i], found);
        }
        free(exts);

        // Queue families (timestamps matter for the harness).
        uint32_t nqf = 0; pQF(dev, &nqf, NULL);
        VkQueueFamilyProperties *qfs = calloc(nqf ? nqf : 1, sizeof *qfs);
        pQF(dev, &nqf, qfs);
        for (uint32_t q = 0; q < nqf; q++) {
            printf("queue[%u]: flags=0x%x count=%u tsBits=%u w=%ux%ux%u\n", q, qfs[q].queueFlags,
                   qfs[q].queueCount, qfs[q].timestampValidBits,
                   qfs[q].minImageTransferGranularity.width, qfs[q].minImageTransferGranularity.height,
                   qfs[q].minImageTransferGranularity.depth);
        }
        free(qfs);

        // Format features (optimal tiling): SAMPLED + LINEAR filtering are
        // what hardware-filtered latents need.
        printf("formats (optimal tiling): name sampled linearFilter sampledSRGB\n");
        struct { VkFormat f; const char *n; } extra[] = {
            {VK_FORMAT_R8G8B8A8_UNORM, "RGBA8"}, {VK_FORMAT_R8G8B8A8_SRGB, "RGBA8_SRGB"},
            {VK_FORMAT_R16G16B16A16_SFLOAT, "RGBA16F"}, {VK_FORMAT_R8_UNORM, "R8"},
            {VK_FORMAT_R16G16B16A16_UNORM, "RGBA16_UNORM"}, {VK_FORMAT_BC1_RGB_UNORM_BLOCK, "BC1_RGB"},
            {VK_FORMAT_BC7_UNORM_BLOCK, "BC7"}, {VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, "ETC2_EAC"},
        };
        for (size_t i = 0; i < sizeof extra / sizeof extra[0]; i++) {
            VkFormatProperties fp; pFmt(dev, extra[i].f, &fp);
            printf("fmt %s sampled=%u linear=%u optimal=0x%x buffer=0x%x\n", extra[i].n,
                   !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT),
                   !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT),
                   fp.optimalTilingFeatures, fp.bufferFeatures);
        }
        for (size_t i = 0; i < sizeof astc_blocks / sizeof astc_blocks[0]; i++) {
            VkFormatProperties fp; pFmt(dev, astc_blocks[i].f, &fp);
            VkFormatProperties fs; pFmt(dev, astc_blocks[i].f + 1, &fs); // +1 is SRGB sibling in enum order? verify below
            printf("fmt %s sampled=%u linear=%u srgb_sampled=%u srgb_linear=%u optimal=0x%x\n", astc_blocks[i].n,
                   !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT),
                   !!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT),
                   !!(fs.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT),
                   !!(fs.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT),
                   fp.optimalTilingFeatures);
        }
        (void)bitstr;
    }
    free(devs);
    if (pDestroy) pDestroy(inst, NULL);
    return 0;
}
