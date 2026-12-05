/* apichain.c's Direct3D 8 test: d3d8.h, d3d9.h and d3d.h don't build in one file. */
#define COBJMACROS
#include <windows.h>
#include <d3d8.h>
#include "apichain.h"

void test_d3d8(void)
{
    typedef IDirect3D8 *(WINAPI *create_t)(UINT);
    HMODULE mod = LoadLibraryA("d3d8.dll");
    create_t create = mod ? (create_t)GetProcAddress(mod, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d = create ? create(220) : NULL;
    D3DPRESENT_PARAMETERS pp = { 0 };
    IDirect3DDevice8 *device = NULL;
    HRESULT hr;

    if (!d3d) { result("d3d8", FALSE, "Direct3DCreate8"); show_dll("d3d8.dll"); return; }
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = D3DFMT_UNKNOWN;
    pp.hDeviceWindow = window;
    hr = IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);
    result("d3d8", SUCCEEDED(hr), "hr 0x%08lx", (unsigned long)hr);
    show_dll("d3d8.dll");
    show_dll("d3d9.dll");
    if (device) IDirect3DDevice8_Release(device);
    IDirect3D8_Release(d3d);
}
