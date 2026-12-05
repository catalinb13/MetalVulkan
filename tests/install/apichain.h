/* apichain: shared between apichain.c and its per-API files, whose Direct3D headers don't build together. */
#include <windows.h>

extern HWND window;
void result(const char *api, BOOL ok, const char *fmt, ...);
void show_dll(const char *name);
void test_d3d8(void);
void test_ddraw(void);
