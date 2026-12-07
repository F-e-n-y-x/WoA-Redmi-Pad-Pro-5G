/* kmtabi.c - build-time check (clang-cl, WDK SDK headers): kmt.h layouts = d3dkmthk.h. Compiled with /Zs only, never linked. MIT. */
#include <windows.h>
typedef LONG NTSTATUS;
#include <d3dkmthk.h>
#include <stddef.h>
#include "kmt.h"
#define SAME(a, b) _Static_assert(sizeof(a) == sizeof(b), #a)
#define OFF(a, b, f) _Static_assert(offsetof(a, f) == offsetof(b, f), #a "." #f)
SAME(KMT_ADAPTERINFO, D3DKMT_ADAPTERINFO); OFF(KMT_ADAPTERINFO, D3DKMT_ADAPTERINFO, NumOfSources);
SAME(KMT_ENUMADAPTERS2, D3DKMT_ENUMADAPTERS2); OFF(KMT_ENUMADAPTERS2, D3DKMT_ENUMADAPTERS2, pAdapters);
SAME(KMT_ESCAPE, D3DKMT_ESCAPE); OFF(KMT_ESCAPE, D3DKMT_ESCAPE, Type); OFF(KMT_ESCAPE, D3DKMT_ESCAPE, Flags);
OFF(KMT_ESCAPE, D3DKMT_ESCAPE, pPrivateDriverData); OFF(KMT_ESCAPE, D3DKMT_ESCAPE, PrivateDriverDataSize); OFF(KMT_ESCAPE, D3DKMT_ESCAPE, hContext);
SAME(KMT_CLOSEADAPTER, D3DKMT_CLOSEADAPTER);
SAME(KMT_CREATEDEVICE, D3DKMT_CREATEDEVICE); OFF(KMT_CREATEDEVICE, D3DKMT_CREATEDEVICE, Flags); OFF(KMT_CREATEDEVICE, D3DKMT_CREATEDEVICE, hDevice);
OFF(KMT_CREATEDEVICE, D3DKMT_CREATEDEVICE, pCommandBuffer); OFF(KMT_CREATEDEVICE, D3DKMT_CREATEDEVICE, PatchLocationListSize);
SAME(KMT_DESTROYDEVICE, D3DKMT_DESTROYDEVICE);
