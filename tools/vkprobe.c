/*
 * vkprobe: enumerate Vulkan device features/extensions on Android/Termux.
 *
 * Build & run (Termux, stock Android driver):
 *   clang -O2 -o vkprobe tools/vkprobe.c /system/lib64/libvulkan.so
 *   LD_LIBRARY_PATH=/system/lib64 ./vkprobe
 *
 * Traps this works around:
 *  - Termux clang's RUNPATH loads $PREFIX/lib/libvulkan.so (loader stub)
 *    whose vkCreateInstance fails; LD_LIBRARY_PATH=/system/lib64 must win.
 *  - Android's libvulkan exports only Vulkan 1.0 symbols; 1.1+ entry points
 *    (vkEnumerateInstanceVersion, Features2/Properties2) are resolved via
 *    vkGetInstanceProcAddr instead of direct linking.
 * See docs/LOCAL_BUILD.md for the SM8250/Adreno 650 results it produced.
 */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ext_has(uint32_t n, const char**names, const char* want){
    for(uint32_t i=0;i<n;i++) if(strcmp(names[i],want)==0){ printf("  ext YES %s\n",want); return; }
    printf("  ext no  %s\n",want);
}
typedef VkResult (*PFN_enumVer)(uint32_t*);
typedef void (*PFN_feat2)(VkPhysicalDevice, VkPhysicalDeviceFeatures2*);
typedef void (*PFN_prop2)(VkPhysicalDevice, VkPhysicalDeviceProperties2*);
static PFN_feat2 pFeat2; static PFN_prop2 pProp2;
int main(){
    uint32_t api=0; int r=VK_ERROR_INITIALIZATION_FAILED;
    VkApplicationInfo app={VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName="vkprobe"; app.apiVersion=VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo=&app;
    VkInstance inst; r=vkCreateInstance(&ici,NULL,&inst);
    printf("createInstance: %d (%s)\n", r, r==VK_SUCCESS?"ok":"FAIL");
    if(r!=VK_SUCCESS) return 1;
    PFN_enumVer pEnumVer=(PFN_enumVer)vkGetInstanceProcAddr(inst,"vkEnumerateInstanceVersion");
    if(pEnumVer){ r=pEnumVer(&api); printf("instance apiVersion: %u.%u.%u (%s)\n",VK_VERSION_MAJOR(api),VK_VERSION_MINOR(api),VK_VERSION_PATCH(api),r==VK_SUCCESS?"ok":"FAIL"); }
    else printf("instance apiVersion: <not exposed by loader>\n");
    pFeat2=(PFN_feat2)vkGetInstanceProcAddr(inst,"vkGetPhysicalDeviceFeatures2");
    pProp2=(PFN_prop2)vkGetInstanceProcAddr(inst,"vkGetPhysicalDeviceProperties2");
    printf("procaddr Features2=%p Properties2=%p\n",(void*)pFeat2,(void*)pProp2);
    uint32_t ndev=0; vkEnumeratePhysicalDevices(inst,&ndev,NULL);
    printf("devices: %u\n", ndev);
    VkPhysicalDevice* devs=malloc(sizeof(VkPhysicalDevice)*(ndev?ndev:1));
    vkEnumeratePhysicalDevices(inst,&ndev,devs);
    for(uint32_t d=0;d<ndev;d++){
        VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(devs[d],&p);
        printf("\n[%u] %s\n  apiVersion=%u.%u.%u driverVersion=0x%x vendorID=0x%x deviceID=0x%x type=%u\n",
            d,p.deviceName, VK_VERSION_MAJOR(p.apiVersion),VK_VERSION_MINOR(p.apiVersion),VK_VERSION_PATCH(p.apiVersion),
            p.driverVersion,p.vendorID,p.deviceID,p.deviceType);
        printf("  limits: maxComputeWorkGroupInvocations=%u maxComputeWorkGroupSize=[%u %u %u] maxPushConstants=%u bufferImageGranularity=%llu\n",
            p.limits.maxComputeWorkGroupInvocations,p.limits.maxComputeWorkGroupSize[0],p.limits.maxComputeWorkGroupSize[1],p.limits.maxComputeWorkGroupSize[2],
            p.limits.maxPushConstantsSize,(unsigned long long)p.limits.bufferImageGranularity);
        VkPhysicalDeviceFeatures f; vkGetPhysicalDeviceFeatures(devs[d],&f);
        VkPhysicalDeviceShaderFloat16Int8Features f16={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES};
        VkPhysicalDeviceFeatures2 pf2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        pf2.pNext=&f16; if(pFeat2) pFeat2(devs[d],&pf2);
        printf("  features: shaderFloat16=%u shaderInt16=%u shaderInt64=%u geometryShader=%u\n",
            f16.shaderFloat16,f.shaderInt16,f.shaderInt64,f.geometryShader);
        VkPhysicalDeviceSubgroupProperties sp={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
        VkPhysicalDeviceShaderSubgroupExtendedTypesFeatures ext2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_EXTENDED_TYPES_FEATURES};
        ext2.pNext=NULL; sp.pNext=&ext2;
        VkPhysicalDeviceProperties2 pr2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        pr2.pNext=&sp; if(pProp2) pProp2(devs[d],&pr2);
        VkPhysicalDeviceFeatures2 f2={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkPhysicalDeviceShaderSubgroupExtendedTypesFeatures extfeat={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_SUBGROUP_EXTENDED_TYPES_FEATURES};
        f2.pNext=&extfeat; if(pFeat2) pFeat2(devs[d],&f2);
        ext2.shaderSubgroupExtendedTypes=extfeat.shaderSubgroupExtendedTypes;
        printf("  subgroup: size=%u supportedStages=0x%x supportedOps=0x%x quadInAllStages=%u extendedTypes=%u\n",
            sp.subgroupSize, sp.supportedStages, sp.supportedOperations, sp.quadOperationsInAllStages, ext2.shaderSubgroupExtendedTypes);
        uint32_t ne=0; vkEnumerateDeviceExtensionProperties(devs[d],NULL,&ne,NULL);
        const char** names=malloc(sizeof(char*)*(ne?ne:1));
        VkExtensionProperties* eps=malloc(sizeof(VkExtensionProperties)*(ne?ne:1));
        vkEnumerateDeviceExtensionProperties(devs[d],NULL,&ne,eps);
        for(uint32_t i=0;i<ne;i++) names[i]=eps[i].extensionName;
        const char* wants[]={"VK_KHR_shader_integer_dot_product","VK_KHR_cooperative_matrix","VK_QCOM_cooperative_matrix_conversion",
            "VK_KHR_shader_float16","VK_KHR_16bit_storage","VK_EXT_subgroup_size_control","VK_KHR_shader_bfloat16",
            "VK_VALVE_shader_mixed_float_dot_product","VK_KHR_workgroup_memory_explicit_layout","VK_KHR_shader_clock"};
        for(size_t i=0;i<sizeof(wants)/sizeof(*wants);i++) ext_has(ne,names,wants[i]);
        printf("  total device extensions: %u\n", ne);
        VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(devs[d],&mp);
        for(uint32_t h=0;h<mp.memoryHeapCount;h++)
            printf("  heap[%u] size=%lluMiB flags=0x%x\n",h,(unsigned long long)mp.memoryHeaps[h].size/1048576,mp.memoryHeaps[h].flags);
        for(uint32_t t=0;t<mp.memoryTypeCount;t++)
            printf("  memtype[%u] props=0x%x heap=%u\n",t,mp.memoryTypes[t].propertyFlags,mp.memoryTypes[t].heapIndex);
        free(names); free(eps);
    }
    return 0;
}
