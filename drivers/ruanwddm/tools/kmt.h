/* kmt.h - the few D3DKMT structs (gdi32.dll) wddmtest2 needs, without WDK user-mode headers (llvm-mingw has no d3dkmthk.h).
 * SPDX-License-Identifier: MIT. Layouts = WDK d3dkmthk.h (checked at build time by kmtabi.c against the SDK header). */
#pragma once
#include <windows.h>
typedef UINT KMT_HANDLE;
typedef struct { KMT_HANDLE hAdapter; LUID AdapterLuid; ULONG NumOfSources; BOOL bPrecisePresentRegionsPreferred; } KMT_ADAPTERINFO;
typedef struct { ULONG NumAdapters; KMT_ADAPTERINFO *pAdapters; } KMT_ENUMADAPTERS2;
typedef struct { KMT_HANDLE hAdapter; KMT_HANDLE hDevice; UINT Type; UINT Flags; VOID *pPrivateDriverData; UINT PrivateDriverDataSize;
                 KMT_HANDLE hContext; } KMT_ESCAPE;   /* Type 0 = D3DKMT_ESCAPE_DRIVERPRIVATE */
typedef struct { KMT_HANDLE hAdapter; } KMT_CLOSEADAPTER;
typedef struct { union { KMT_HANDLE hAdapter; VOID *pAdapter; }; UINT Flags; KMT_HANDLE hDevice; VOID *pCommandBuffer; UINT CommandBufferSize;
                 VOID *pAllocationList; UINT AllocationListSize; VOID *pPatchLocationList; UINT PatchLocationListSize; } KMT_CREATEDEVICE;
typedef struct { KMT_HANDLE hDevice; } KMT_DESTROYDEVICE;
