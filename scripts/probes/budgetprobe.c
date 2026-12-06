/* The memory budget a libMoltenVK.dylib reports (VK_EXT_memory_budget), with macOS's memory pressure beside it.
 *   cc -I dxvk/include/vulkan/include scripts/probes/budgetprobe.c -o budgetprobe
 *   ./budgetprobe artifacts/mvk-new/libMoltenVK.dylib [seconds]
 * Prints heap 0's budget and usage every second, so a run under memory pressure shows the budget follow it
 * (MVK_CONFIG_MEMORY_BUDGET_FACTOR, MVK_CONFIG_MEMORY_PRESSURE_GOVERNOR; docs/runtime.md).
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <unistd.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "artifacts/mvk-new/libMoltenVK.dylib";
    int seconds = argc > 2 ? atoi(argv[2]) : 1;
    void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { fprintf(stderr, "dlopen failed: %s\n", dlerror()); return 1; }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) { fprintf(stderr, "no vkGetInstanceProcAddr\n"); return 1; }

    PFN_vkCreateInstance createInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    const char *exts[] = { VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME };
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "budgetprobe", 1, NULL, 0, VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL,
                                 0, &app, 0, NULL, 1, exts };
    VkInstance instance;
    if (createInstance(&ici, NULL, &instance) != VK_SUCCESS) { fprintf(stderr, "vkCreateInstance failed\n"); return 1; }

    PFN_vkEnumeratePhysicalDevices enumerate =
        (PFN_vkEnumeratePhysicalDevices)gipa(instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceMemoryProperties2 memoryProperties =
        (PFN_vkGetPhysicalDeviceMemoryProperties2)gipa(instance, "vkGetPhysicalDeviceMemoryProperties2");
    uint32_t count = 1;
    VkPhysicalDevice gpu;
    if (enumerate(instance, &count, &gpu) < 0 || !count) { fprintf(stderr, "no physical device\n"); return 1; }

    for (int i = 0; i < seconds; i++) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budget = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT };
        VkPhysicalDeviceMemoryProperties2 props = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget };
        memoryProperties(gpu, &props);
        int level = 0;
        size_t size = sizeof(level);
        sysctlbyname("kern.memorystatus_vm_pressure_level", &level, &size, NULL, 0);
        printf("heap 0: size %llu MB, budget %llu MB, usage %llu MB; memory pressure %d\n",
               (unsigned long long)(props.memoryProperties.memoryHeaps[0].size >> 20),
               (unsigned long long)(budget.heapBudget[0] >> 20), (unsigned long long)(budget.heapUsage[0] >> 20), level);
        fflush(stdout);
        if (i + 1 < seconds)
            sleep(1);
    }
    return 0;
}
