/* MetalVulkan's Wine module: the interface between metalvulkan.dll (PE) and metalvulkan.so (unix).
 *
 * The structures are fixed-width, so a 32-bit (WoW64) caller and a 64-bit one share one layout and the unix library
 * serves both through the same functions.
 */
#ifndef METALVULKAN_H
#define METALVULKAN_H

#include <stdint.h>

enum metalvulkan_call
{
    metalvulkan_init,
    metalvulkan_query,
};

enum metalvulkan_status
{
    METALVULKAN_CONFIGURED = 0,   /* Wine's Vulkan will open MetalVulkan's MoltenVK */
    METALVULKAN_DISABLED = 1,     /* METALVULKAN=0 */
    METALVULKAN_TOO_LATE = 2,     /* this process had already loaded another Vulkan driver */
    METALVULKAN_NO_MOLTENVK = 3,  /* no MoltenVK beside metalvulkan.so */
    METALVULKAN_NATIVE_WINE = 4,  /* MetalSharp Wine, which runs MetalVulkan itself */
    METALVULKAN_NO_UNIXLIB = 5,   /* metalvulkan.so wasn't found (set by the PE side) */
};

struct metalvulkan_init_params
{
    /* in: the program's Windows environment variables that configure MoltenVK, as UTF-8 "NAME=VALUE\0...\0\0" */
    uint64_t env;
    uint32_t env_size;
    /* out */
    uint32_t status;
    char message[512];
};

/* metalvulkan_query: the Vulkan drivers and loaders this process has loaded, as "path;path" (for tests and logs) */
struct metalvulkan_query_params
{
    char loaded[1024];
};

#endif
