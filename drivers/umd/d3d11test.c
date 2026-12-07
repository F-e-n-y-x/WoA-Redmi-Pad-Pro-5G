/*
 * d3d11test.c - E2E D3D11 + DXGI test for ruanwddm + ruanumd.dll (Adreno 710).
 * SPDX-License-Identifier: MIT.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

typedef HRESULT (WINAPI *PFN_D3DCOMPILE)(
    LPCVOID pSrcData, SIZE_T SrcDataSize, LPCSTR pSourceName,
    const D3D_SHADER_MACRO *pDefines, ID3DInclude *pInclude,
    LPCSTR pEntrypoint, LPCSTR pTarget, UINT Flags1, UINT Flags2,
    ID3DBlob **ppCode, ID3DBlob **ppErrorMsgs);

static const char g_vs_src[] =
    "struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
    "VSOut main(uint vid : SV_VertexID) {\n"
    "  VSOut o;\n"
    "  float2 p[3] = { float2(-1.0, -1.0), float2(0.0, 1.0), float2(1.0, -1.0) };\n"
    "  o.pos = float4(p[vid], 0.0, 1.0);\n"
    "  o.col = float4(0.25, 0.75, 0.50, 1.0);\n"
    "  return o;\n"
    "}\n";

static const char g_ps_src[] =
    "struct PSIn { float4 pos : SV_Position; float4 col : COLOR0; };\n"
    "float4 main(PSIn i) : SV_Target { return i.col; }\n";

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    IDXGIFactory1 *fac = NULL;
    IDXGIAdapter1 *ad = NULL, *ruan_ad = NULL;
    DXGI_ADAPTER_DESC1 desc;
    HRESULT hr;

    hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac);
    if (FAILED(hr)) { printf("FAIL: CreateDXGIFactory1 -> %08lx\n", hr); return 1; }

    for (UINT i = 0; IDXGIFactory1_EnumAdapters1(fac, i, &ad) == S_OK; i++) {
        memset(&desc, 0, sizeof desc);
        IDXGIAdapter1_GetDesc1(ad, &desc);
        wprintf(L"DXGI[%u]: '%s' Vid=%04x Did=%04x DedVRAM=%zu MiB ShrSys=%zu MiB Flags=%x\n",
                i, desc.Description, desc.VendorId, desc.DeviceId,
                desc.DedicatedVideoMemory >> 20, desc.SharedSystemMemory >> 20, desc.Flags);
        if (wcsstr(desc.Description, L"ruan") || wcsstr(desc.Description, L"Adreno")) {
            ruan_ad = ad;
        } else {
            IDXGIAdapter1_Release(ad);
        }
    }

    if (!ruan_ad) {
        printf("FAIL: ruan Adreno DXGI adapter not found\n");
        IDXGIFactory1_Release(fac);
        return 2;
    }

    D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL fl = 0;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    hr = D3D11CreateDevice((IDXGIAdapter *)ruan_ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0,
                           fls, 2, D3D11_SDK_VERSION, &dev, &fl, &ctx);
    printf("D3D11CreateDevice(ruan) -> hr=%08lx fl=%x\n", hr, fl);
    if (FAILED(hr) || !dev || !ctx) {
        printf("FAIL: D3D11CreateDevice failed\n");
        return 3;
    }

    /* RenderTarget clear + draw + staging readback */
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof td);
    td.Width = 64;
    td.Height = 64;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;

    ID3D11Texture2D *rt = NULL, *stg = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &rt);
    if (FAILED(hr)) { printf("FAIL: CreateTexture2D(RT) -> %08lx\n", hr); return 4; }
    hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)rt, NULL, &rtv);
    if (FAILED(hr)) { printf("FAIL: CreateRTV -> %08lx\n", hr); return 5; }

    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &stg);
    if (FAILED(hr)) { printf("FAIL: CreateTexture2D(STG) -> %08lx\n", hr); return 6; }

    float clear[4] = { 0.1f, 0.2f, 0.8f, 1.0f };
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);

    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    PFN_D3DCOMPILE pCompile = dc ? (PFN_D3DCOMPILE)(void *)GetProcAddress(dc, "D3DCompile") : NULL;
    if (pCompile) {
        ID3DBlob *vsb = NULL, *psb = NULL, *err = NULL;
        ID3D11VertexShader *vs = NULL;
        ID3D11PixelShader *ps = NULL;
        HRESULT h1 = pCompile(g_vs_src, sizeof(g_vs_src) - 1, NULL, NULL, NULL, "main", "vs_4_0", 0, 0, &vsb, &err);
        if (err) { printf("vs err: %s\n", (char *)ID3D10Blob_GetBufferPointer(err)); ID3D10Blob_Release(err); err = NULL; }
        HRESULT h2 = pCompile(g_ps_src, sizeof(g_ps_src) - 1, NULL, NULL, NULL, "main", "ps_4_0", 0, 0, &psb, &err);
        if (err) { printf("ps err: %s\n", (char *)ID3D10Blob_GetBufferPointer(err)); ID3D10Blob_Release(err); err = NULL; }
        if (SUCCEEDED(h1) && SUCCEEDED(h2)) {
            ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), NULL, &vs);
            ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb), ID3D10Blob_GetBufferSize(psb), NULL, &ps);
            if (vs && ps) {
                D3D11_VIEWPORT vp = { 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f };
                ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
                ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
                ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
                ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                ID3D11DeviceContext_Draw(ctx, 3, 0);
                printf("Draw(triangle) submitted\n");
            }
            if (vs) ID3D11VertexShader_Release(vs);
            if (ps) ID3D11PixelShader_Release(ps);
        } else {
            printf("D3DCompile hr=%08lx/%08lx\n", h1, h2);
        }
        if (vsb) ID3D10Blob_Release(vsb);
        if (psb) ID3D10Blob_Release(psb);
    }

    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)rt);
    ID3D11DeviceContext_Flush(ctx);

    D3D11_MAPPED_SUBRESOURCE map;
    memset(&map, 0, sizeof map);
    hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr)) { printf("FAIL: Map(STG) -> %08lx\n", hr); return 7; }
    const unsigned int *px = (const unsigned int *)map.pData;
    unsigned int corner = px[0];
    unsigned int center = ((const unsigned int *)((const char *)map.pData + 32 * map.RowPitch))[32];
    printf("Readback: corner(0,0)=0x%08x center(32,32)=0x%08x pitch=%u\n", corner, center, map.RowPitch);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stg, 0);

    ID3D11Texture2D_Release(stg);
    ID3D11RenderTargetView_Release(rtv);
    ID3D11Texture2D_Release(rt);
    ID3D11DeviceContext_Release(ctx);
    ID3D11Device_Release(dev);
    IDXGIAdapter1_Release(ruan_ad);
    IDXGIFactory1_Release(fac);

    if (corner == 0 || center == 0) {
        printf("FAIL: zero readback\n");
        return 8;
    }
    printf("RESULT: PASS\n");
    return 0;
}
