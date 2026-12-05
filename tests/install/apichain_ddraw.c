/* apichain.c's DirectDraw (D3D7) test: d3d8.h, d3d9.h and d3d.h don't build in one file. */
#define COBJMACROS
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>
#include "apichain.h"

void test_ddraw(void)
{
    typedef HRESULT (WINAPI *create_t)(GUID *, void **, REFIID, IUnknown *);
    HMODULE mod = LoadLibraryA("ddraw.dll");
    create_t create = mod ? (create_t)GetProcAddress(mod, "DirectDrawCreateEx") : NULL;
    IDirectDraw7 *dd = NULL;
    IDirect3D7 *d3d = NULL;
    IDirectDrawSurface7 *rt = NULL;
    IDirect3DDevice7 *device = NULL;
    DDSURFACEDESC2 desc = { sizeof(desc) };
    HRESULT hr;

    if (!create) { result("ddraw", FALSE, "no DirectDrawCreateEx"); return; }
    if (FAILED(hr = create(NULL, (void **)&dd, &IID_IDirectDraw7, NULL))) goto fail;
    if (FAILED(hr = IDirectDraw7_SetCooperativeLevel(dd, window, DDSCL_NORMAL))) goto fail;
    if (FAILED(hr = IDirectDraw7_QueryInterface(dd, &IID_IDirect3D7, (void **)&d3d))) goto fail;
    desc.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    desc.dwWidth = 64;
    desc.dwHeight = 64;
    if (FAILED(hr = IDirectDraw7_CreateSurface(dd, &desc, &rt, NULL))) goto fail;
    if (FAILED(hr = IDirect3D7_CreateDevice(d3d, &IID_IDirect3DHALDevice, rt, &device))) goto fail;
fail:
    result("ddraw", SUCCEEDED(hr), "D3D7 HAL device hr 0x%08lx", (unsigned long)hr);
    show_dll("ddraw.dll");
    show_dll("ddraw_.dll");
    show_dll("d3d9.dll");
    if (device) IDirect3DDevice7_Release(device);
    if (rt) IDirectDrawSurface7_Release(rt);
    if (d3d) IDirect3D7_Release(d3d);
    if (dd) IDirectDraw7_Release(dd);
}
