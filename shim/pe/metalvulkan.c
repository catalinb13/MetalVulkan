/* metalvulkan.dll: MetalVulkan's Wine module, PE side.
 *
 * A Wine builtin (it carries Wine's builtin marker), so Wine loads its unix library, metalvulkan.so, from beside it.
 * MetalVulkan's DXGI, Direct3D 11 and 9 load it before they open Vulkan; it hands metalvulkan.so the prefix's
 * MoltenVK settings and has it point Wine's Vulkan at MetalVulkan's MoltenVK (see unix/metalvulkan_unix.c).
 *
 * Built with mingw's headers alone, so it builds without Wine's.
 */
#include <windows.h>
#include <winternl.h>

#include "../metalvulkan.h"

typedef UINT64 unixlib_handle_t;
NTSTATUS WINAPI NtQueryVirtualMemory(HANDLE, LPCVOID, ULONG, PVOID, SIZE_T, SIZE_T *);
#define MemoryWineUnixFuncs 1000

static struct metalvulkan_init_params result = { 0, 0, METALVULKAN_NO_UNIXLIB, "metalvulkan.so is not loaded" };
static NTSTATUS (WINAPI **dispatcher)(unixlib_handle_t, unsigned int, void *);
static unixlib_handle_t unixlib;

static BOOL wanted(const WCHAR *entry)
{
    static const WCHAR *const prefixes[] = { L"MVK_CONFIG_", L"MVK_DEBUG", L"METALSHARP_", L"METALVULKAN", L"VK_LOADER_" };
    for (unsigned i = 0; i < ARRAYSIZE(prefixes); i++)
        if (!wcsncmp(entry, prefixes[i], wcslen(prefixes[i]))) return TRUE;
    return FALSE;
}

/* The MoltenVK settings in this program's Windows environment, as UTF-8 "NAME=VALUE\0...\0\0". */
static char *settings(UINT32 *size)
{
    WCHAR *block = GetEnvironmentStringsW(), *entry;
    char *out, *pos;
    int total = 1;

    if (!block) return NULL;
    for (entry = block; *entry; entry += wcslen(entry) + 1)
        if (wanted(entry)) total += WideCharToMultiByte(CP_UTF8, 0, entry, -1, NULL, 0, NULL, NULL);
    if (!(out = pos = HeapAlloc(GetProcessHeap(), 0, total)))
    {
        FreeEnvironmentStringsW(block);
        return NULL;
    }
    for (entry = block; *entry; entry += wcslen(entry) + 1)
        if (wanted(entry)) pos += WideCharToMultiByte(CP_UTF8, 0, entry, -1, pos, out + total - pos, NULL, NULL);
    *pos = 0;
    FreeEnvironmentStringsW(block);
    *size = total;
    return out;
}

static void init(HINSTANCE instance)
{
    char *env;

    dispatcher = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "__wine_unix_call_dispatcher");
    if (!dispatcher || NtQueryVirtualMemory(GetCurrentProcess(), instance, MemoryWineUnixFuncs, &unixlib,
                                            sizeof(unixlib), NULL) || !unixlib)
    {
        OutputDebugStringA("metalvulkan: metalvulkan.so is not loaded (is metalvulkan.dll installed as a builtin?)\n");
        return;
    }
    env = settings(&result.env_size);
    result.env = (UINT_PTR)env;
    (*dispatcher)(unixlib, metalvulkan_init, &result);
    result.env = 0;
    result.env_size = 0;
    HeapFree(GetProcessHeap(), 0, env);
}

/* What the module did in this process: a metalvulkan_status, and a message for logs and tests. */
DWORD WINAPI MetalVulkanStatus(char *text, DWORD size)
{
    if (text && size) lstrcpynA(text, result.message, size);
    return result.status;
}

/* The Vulkan drivers and loaders this process has loaded, "path;path": which MoltenVK Wine's Vulkan really runs on. */
DWORD WINAPI MetalVulkanDriver(char *text, DWORD size)
{
    struct metalvulkan_query_params params = { "" };
    if (!unixlib || (*dispatcher)(unixlib, metalvulkan_query, &params)) return 0;
    if (text && size) lstrcpynA(text, params.loaded, size);
    return lstrlenA(params.loaded);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(instance);
        init(instance);
    }
    return TRUE;
}
