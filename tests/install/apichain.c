/* apichain.c: which Direct3D each API runs on, from Direct3D 12 down to DirectDraw (D3D7).
 *
 * For a Wine prefix with MetalVulkan installed, each API should create a device on MetalVulkan's DLL (VKD3D-Proton for
 * D3D12, DXVK for DXGI and D3D11 to 8, d7vk for ddraw), not on Wine's wined3d. Prints one line per API:
 *
 *   PASS d3d12  FL 12_2  d3d12core.dll=C:\windows\system32\d3d12core.dll [vkd3d-proton]
 *   FAIL d3d9   CreateDevice 0x8876086c
 *
 * and the DLL each API loaded, with what it is (MetalVulkan's builds carry a version resource or marker string; Wine's
 * builtins are marked "Wine builtin DLL"). Exit status: the number of APIs that failed.
 *
 * Build: x86_64-w64-mingw32-clang -O2 apichain.c apichain_d3d8.c apichain_ddraw.c -o apichain.exe -ldxgi -ld3d11 -ldxguid -luuid -luser32
 *        (i686-w64-mingw32-clang for the 32-bit build: D3D12 is 64-bit only, and D3D8 32-bit only, as on Windows)
 *
 * apichain.exe [api ...]: d3d12 d3d11 d3d10 d3d9 d3d8 ddraw (default: all)
 */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include "apichain.h"
#include <string.h>
#include <dxgi1_6.h>
#include <d3d11.h>
#include <d3d10_1.h>
#include <d3d9.h>
#ifdef _WIN64
#include <d3d12.h>
#endif

HWND window;
static int failures;

static BOOL contains(const unsigned char *base, SIZE_T size, const char *needle)
{
    size_t len = strlen(needle);
    for (SIZE_T i = 0; i + len < size; i++)
        if (base[i] == (unsigned char)needle[0] && !memcmp(base + i, needle, len)) return TRUE;
    return FALSE;
}

/* What a loaded DLL is: MetalVulkan's (VKD3D-Proton for D3D12, d7vk for ddraw, DXVK for the rest, each found by its
 * name in the image), Wine's builtin (whose DOS stub says so), or another native DLL. */
static const char *dll_kind(const char *name, HMODULE mod)
{
    const unsigned char *base = (const unsigned char *)mod;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    SIZE_T size = nt->OptionalHeader.SizeOfImage;
    /* d7vk's ddraw.dll is built in DXVK's tree, and carries its name */
    BOOL d3d12 = !_strnicmp(name, "d3d12", 5), ddraw = !_stricmp(name, "ddraw.dll");
    BOOL builtin = !memcmp(base + 0x40, "Wine builtin DLL", 16);

    if (!_stricmp(name, "metalvulkan.dll")) return builtin ? "wine-builtin" : "not a builtin";
    if (contains(base, size, d3d12 ? "vkd3d-proton" : "DXVK"))
        return d3d12 ? (builtin ? "wine-builtin, vkd3d-proton" : "vkd3d-proton")
             : ddraw ? (builtin ? "wine-builtin, d7vk" : "d7vk")
                     : (builtin ? "wine-builtin, dxvk" : "dxvk");
    return builtin ? "wine-builtin" : "native";
}

void show_dll(const char *name)
{
    char path[MAX_PATH];
    HMODULE mod = GetModuleHandleA(name);
    if (!mod) { printf("       %-14s not loaded\n", name); return; }
    if (!GetModuleFileNameA(mod, path, sizeof(path))) strcpy(path, "?");
    printf("       %-14s %s [%s]\n", name, path, dll_kind(name, mod));
}

void result(const char *api, BOOL ok, const char *fmt, ...)
{
    char text[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    printf("%s %-6s %s\n", ok ? "PASS" : "FAIL", api, text);
    if (!ok) failures++;
}

static const char *fl_name(unsigned fl)
{
    static char text[16];
    snprintf(text, sizeof(text), "%u_%u", fl >> 12, (fl >> 8) & 0xf);
    return text;
}

static void adapter_name(void)
{
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    DXGI_ADAPTER_DESC1 desc;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory))) { printf("     dxgi: no factory\n"); return; }
    if (SUCCEEDED(IDXGIFactory1_EnumAdapters1(factory, 0, &adapter))) {
        IDXGIAdapter1_GetDesc1(adapter, &desc);
        printf("     dxgi adapter 0: %ls (vendor %04x device %04x)\n", desc.Description, desc.VendorId, desc.DeviceId);
        IDXGIAdapter1_Release(adapter);
    }
    IDXGIFactory1_Release(factory);
    show_dll("dxgi.dll");
}

/* MetalVulkan's Wine module, which MetalVulkan's DXGI loads on Wines other than MetalSharp's. */
static void metalvulkan_status(void)
{
    typedef DWORD (WINAPI *status_t)(char *, DWORD);
    HMODULE mod = GetModuleHandleA("metalvulkan.dll");
    status_t status = mod ? (status_t)GetProcAddress(mod, "MetalVulkanStatus") : NULL;
    char text[512] = "";
    if (!status) { printf("     metalvulkan.dll: not loaded\n"); return; }
    printf("     metalvulkan.dll: status %lu, %s\n", status(text, sizeof(text)), text);
    show_dll("metalvulkan.dll");
}

/* The Vulkan drivers the process really loaded: MetalVulkan's MoltenVK (in metalvulkan/ beside metalvulkan.so), or
 * the Wine's own. */
static void metalvulkan_driver(void)
{
    typedef DWORD (WINAPI *driver_t)(char *, DWORD);
    HMODULE mod = GetModuleHandleA("metalvulkan.dll");
    driver_t driver = mod ? (driver_t)GetProcAddress(mod, "MetalVulkanDriver") : NULL;
    char text[1024] = "", *path, *next;
    if (!driver) return;
    if (!driver(text, sizeof(text))) { printf("     vulkan driver: none loaded\n"); return; }
    for (path = text; path; path = next) {
        if ((next = strchr(path, ';'))) *next++ = 0;
        printf("     vulkan driver: %s\n", path);
    }
}

#ifdef _WIN64
static void test_d3d12(void)
{
    typedef HRESULT (WINAPI *create_t)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
    static const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
    };
    D3D12_FEATURE_DATA_FEATURE_LEVELS query = { sizeof(levels) / sizeof(levels[0]), levels, 0 };
    /* D3D12_FEATURE_SHADER_MODEL and OPTIONS5 by Microsoft's numbering (mingw's headers number them differently) */
    struct { D3D_SHADER_MODEL HighestShaderModel; } sm = { (D3D_SHADER_MODEL)0x68 };
    struct { BOOL SRVOnlyTiledResourceTier3; D3D12_RENDER_PASS_TIER RenderPassesTier;
             D3D12_RAYTRACING_TIER RaytracingTier; } o5 = { 0 };
    HMODULE mod = LoadLibraryA("d3d12.dll");
    create_t create = mod ? (create_t)GetProcAddress(mod, "D3D12CreateDevice") : NULL;
    ID3D12Device *device = NULL;
    HRESULT hr;

    if (!create) { result("d3d12", FALSE, "no d3d12.dll"); return; }
    hr = create(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&device);
    if (FAILED(hr)) { result("d3d12", FALSE, "D3D12CreateDevice 0x%08lx", (unsigned long)hr); show_dll("d3d12.dll"); return; }
    ID3D12Device_CheckFeatureSupport(device, D3D12_FEATURE_FEATURE_LEVELS, &query, sizeof(query));
    ID3D12Device_CheckFeatureSupport(device, (D3D12_FEATURE)7 /* SHADER_MODEL */, &sm, sizeof(sm));
    hr = ID3D12Device_CheckFeatureSupport(device, (D3D12_FEATURE)27 /* OPTIONS5 */, &o5, sizeof(o5));
    result("d3d12", query.MaxSupportedFeatureLevel >= D3D_FEATURE_LEVEL_12_2, "FL %s, SM %x.%x, DXR tier %u",
           fl_name(query.MaxSupportedFeatureLevel), sm.HighestShaderModel >> 4, sm.HighestShaderModel & 0xf,
           SUCCEEDED(hr) ? (unsigned)o5.RaytracingTier : 0);
    show_dll("d3d12.dll");
    show_dll("d3d12core.dll");
    ID3D12Device_Release(device);
}
#endif

static void test_d3d11(void)
{
    ID3D11Device *device = NULL;
    D3D_FEATURE_LEVEL fl = 0;
    static const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0,
    };
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, levels, 4, D3D11_SDK_VERSION,
                                   &device, &fl, NULL);
    result("d3d11", SUCCEEDED(hr) && fl >= D3D_FEATURE_LEVEL_11_0, "hr 0x%08lx, FL %s", (unsigned long)hr, fl_name(fl));
    show_dll("d3d11.dll");
    if (device) ID3D11Device_Release(device);
}

static void test_d3d10(void)
{
    typedef HRESULT (WINAPI *create_t)(IDXGIAdapter *, D3D10_DRIVER_TYPE, HMODULE, UINT, D3D10_FEATURE_LEVEL1, UINT,
                                       ID3D10Device1 **);
    HMODULE mod = LoadLibraryA("d3d10_1.dll");
    create_t create = mod ? (create_t)GetProcAddress(mod, "D3D10CreateDevice1") : NULL;
    ID3D10Device1 *device = NULL;
    HRESULT hr = create ? create(NULL, D3D10_DRIVER_TYPE_HARDWARE, NULL, 0, D3D10_FEATURE_LEVEL_10_1,
                                 D3D10_1_SDK_VERSION, &device) : E_NOINTERFACE;
    result("d3d10", SUCCEEDED(hr), "hr 0x%08lx, FL 10_1", (unsigned long)hr);
    show_dll("d3d10_1.dll");
    show_dll("d3d10core.dll");
    if (device) ID3D10Device1_Release(device);
}

static D3DPRESENT_PARAMETERS present_params(void)
{
    D3DPRESENT_PARAMETERS pp = { 0 };
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.hDeviceWindow = window;
    return pp;
}

static void test_d3d9(void)
{
    typedef IDirect3D9 *(WINAPI *create_t)(UINT);
    HMODULE mod = LoadLibraryA("d3d9.dll");
    create_t create = mod ? (create_t)GetProcAddress(mod, "Direct3DCreate9") : NULL;
    IDirect3D9 *d3d = create ? create(D3D_SDK_VERSION) : NULL;
    D3DPRESENT_PARAMETERS pp = present_params();
    D3DADAPTER_IDENTIFIER9 id = { 0 };
    IDirect3DDevice9 *device = NULL;
    HRESULT hr;

    if (!d3d) { result("d3d9", FALSE, "Direct3DCreate9"); show_dll("d3d9.dll"); return; }
    IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &id);
    hr = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);
    result("d3d9", SUCCEEDED(hr), "hr 0x%08lx, adapter \"%s\"", (unsigned long)hr, id.Description);
    show_dll("d3d9.dll");
    if (device) IDirect3DDevice9_Release(device);
    IDirect3D9_Release(d3d);
}

static BOOL wanted(int argc, char **argv, const char *api)
{
    if (argc < 2) return TRUE;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], api)) return TRUE;
    return FALSE;
}

int main(int argc, char **argv)
{
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "apichain";
    RegisterClassA(&wc);
    window = CreateWindowA("apichain", "apichain", WS_OVERLAPPEDWINDOW, 40, 40, 320, 240, NULL, NULL,
                           wc.hInstance, NULL);
    ShowWindow(window, SW_SHOW);
    setvbuf(stdout, NULL, _IONBF, 0);

    printf("apichain (%s)\n",
#if defined(__aarch64__) || defined(__arm64ec__)
           "arm64"
#else
           sizeof(void *) == 8 ? "64-bit" : "32-bit"
#endif
           );
    adapter_name();
    metalvulkan_status();
#ifdef _WIN64
    if (wanted(argc, argv, "d3d12")) test_d3d12();
#endif
    if (wanted(argc, argv, "d3d11")) test_d3d11();
    if (wanted(argc, argv, "d3d10")) test_d3d10();
    if (wanted(argc, argv, "d3d9")) test_d3d9();
#ifndef _WIN64
    /* d3d8.dll is 32-bit only, as on Windows */
    if (wanted(argc, argv, "d3d8")) test_d3d8();
#endif
    if (wanted(argc, argv, "ddraw")) test_ddraw();
    metalvulkan_driver();
    printf("%d failed\n", failures);
    DestroyWindow(window);
    return failures;
}
