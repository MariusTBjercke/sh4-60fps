#pragma once

#include <windows.h>

/* Direct3D 8 COM layout. The indices come from the DirectX 8 SDK d3d8.h method
 * order (verified 2026-11-25) and match what the shipped game calls:
 *
 *   IDirect3D8::CreateDevice     slot 15, called at 0x40317E / 0x4031C1
 *   IDirect3DDevice8::Present    slot 15, called at 0x55ADDB with four null args
 *   IDirect3DDevice8::BeginScene slot 34, called at 0x4150B8 / 0x4150C8
 *
 * On x86 COM methods are __stdcall and receive `this` as the first stack
 * argument, so the thunk typedefs below take it explicitly. */

#define SH4_D3D8_VTABLE_SIZE 16
#define SH4_D3D8_CREATE_DEVICE 15

#define SH4_D3DDEVICE_VTABLE_SIZE 97
#define SH4_D3DDEVICE_PRESENT 15
#define SH4_D3DDEVICE_BEGIN_SCENE 34

typedef HRESULT(WINAPI *Sh4CreateDeviceFn)(void *self, UINT adapter, DWORD device_type,
                                           HWND focus_window, DWORD behavior_flags,
                                           void *presentation_parameters, void **device_out);
typedef HRESULT(WINAPI *Sh4PresentFn)(void *self, const RECT *source, const RECT *dest,
                                      HWND dest_window, const void *dirty_region);
typedef HRESULT(WINAPI *Sh4BeginSceneFn)(void *self);
