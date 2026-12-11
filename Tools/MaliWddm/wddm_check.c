/* Standalone freestanding WinPE diagnostic + D3D11 triangle + Present test
 * for Exynos 8895 Mali-G71 WDDM. Links only kernel32.Lib (zero CRT DLLs). */
#define COBJMACROS
#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdarg.h>

#include "maliwddm_abi.h"

int _fltused = 0;

void * __cdecl memset(void *dst, int c, size_t n)
{
    unsigned char *p = (unsigned char *)dst;
    while (n--)
        *p++ = (unsigned char)c;
    return dst;
}

typedef int (__cdecl *PFN_vsnprintf)(char *, size_t, const char *, va_list);
static PFN_vsnprintf pVsnprintf;

static void OutStr(const char *s, DWORD len)
{
    DWORD written;
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    if (h && h != INVALID_HANDLE_VALUE)
        WriteFile(h, s, len, &written, NULL);
}

static void PrintFmt(const char *fmt, ...)
{
    char buf[1024];
    int n;
    va_list ap;

    if (!pVsnprintf) {
        HMODULE nt = GetModuleHandleA("ntdll.dll");
        if (nt)
            pVsnprintf = (PFN_vsnprintf)GetProcAddress(nt, "_vsnprintf");
    }
    if (!pVsnprintf) {
        DWORD len = 0;
        while (fmt[len]) len++;
        OutStr(fmt, len);
        return;
    }
    va_start(ap, fmt);
    n = pVsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n > 0) {
        if ((size_t)n >= sizeof(buf))
            n = (int)sizeof(buf) - 1;
        OutStr(buf, (DWORD)n);
    }
}

static int WcsContainsAscii(const WCHAR *hay, const char *needle)
{
    for (; *hay; hay++) {
        const WCHAR *h = hay;
        const char *n = needle;
        while (*h && *n && *h == (WCHAR)(unsigned char)*n) {
            h++;
            n++;
        }
        if (*n == 0)
            return 1;
    }
    return 0;
}

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((LONG)(Status)) >= 0)
#endif

typedef struct {
    ULONG hAdapter;
    LUID AdapterLuid;
    ULONG NumOfSources;
    BOOL bPresentMoveRegionsPreferred;
} D3DKMT_ADAPTERINFO_MINI;

typedef struct {
    ULONG NumAdapters;
    D3DKMT_ADAPTERINFO_MINI *pAdapters;
} D3DKMT_ENUMADAPTERS2_MINI;

typedef struct {
    ULONG hAdapter;
} D3DKMT_CLOSEADAPTER_MINI;

typedef struct {
    ULONG hAdapter;
    ULONG hDevice;
    ULONG Type;
    ULONG Flags;
    PVOID pPrivateDriverData;
    ULONG PrivateDriverDataSize;
    ULONG hContext;
} D3DKMT_ESCAPE_MINI;

typedef LONG (WINAPI *PFN_D3DKMTEnumAdapters2)(D3DKMT_ENUMADAPTERS2_MINI *);
typedef LONG (WINAPI *PFN_D3DKMTCloseAdapter)(const D3DKMT_CLOSEADAPTER_MINI *);
typedef LONG (WINAPI *PFN_D3DKMTEscape)(const D3DKMT_ESCAPE_MINI *);

static int CheckEscape(BOOL sampleDesktop)
{
    HMODULE gdi = LoadLibraryA("gdi32.dll");
    HMODULE w32u = LoadLibraryA("win32u.dll");
    PFN_D3DKMTEnumAdapters2 pEnum = NULL;
    PFN_D3DKMTCloseAdapter pClose = NULL;
    PFN_D3DKMTEscape pEsc = NULL;
    D3DKMT_ADAPTERINFO_MINI adapters[16];
    D3DKMT_ENUMADAPTERS2_MINI ea;
    LONG st;
    int found = 0;

    if (w32u) {
        pEnum = (PFN_D3DKMTEnumAdapters2)GetProcAddress(w32u, "NtGdiDdDDIEnumAdapters2");
        pClose = (PFN_D3DKMTCloseAdapter)GetProcAddress(w32u, "NtGdiDdDDICloseAdapter");
        pEsc = (PFN_D3DKMTEscape)GetProcAddress(w32u, "NtGdiDdDDIEscape");
    }
    if ((!pEnum || !pClose || !pEsc) && gdi) {
        if (!pEnum) pEnum = (PFN_D3DKMTEnumAdapters2)GetProcAddress(gdi, "D3DKMTEnumAdapters2");
        if (!pClose) pClose = (PFN_D3DKMTCloseAdapter)GetProcAddress(gdi, "D3DKMTCloseAdapter");
        if (!pEsc) pEsc = (PFN_D3DKMTEscape)GetProcAddress(gdi, "D3DKMTEscape");
    }
    if (!pEnum || !pClose || !pEsc) {
        PrintFmt("KMT: missing D3DKMT exports (%p %p %p)\n",
                 (void *)pEnum, (void *)pClose, (void *)pEsc);
        return 1;
    }

    memset(adapters, 0, sizeof(adapters));
    ea.NumAdapters = 16;
    ea.pAdapters = adapters;
    st = pEnum(&ea);
    PrintFmt("KMT: EnumAdapters2 st=0x%08lx count=%lu\n", (unsigned long)st, (unsigned long)ea.NumAdapters);
    if (!NT_SUCCESS(st))
        return 1;

    for (ULONG i = 0; i < ea.NumAdapters && i < 16; i++) {
        D3DKMT_CLOSEADAPTER_MINI ca;
        D3DKMT_ESCAPE_MINI esc;
        MW_ESCAPE_GPU_INFO_DATA info;
        MW_ESCAPE_WDDM_DATA wddm;
        MW_ESCAPE_STATS_DATA stats;
        MW_ESCAPE_PERF_DATA perf;

        memset(&info, 0, sizeof(info));
        info.Code = MW_ESCAPE_GPU_INFO;
        memset(&esc, 0, sizeof(esc));
        esc.hAdapter = adapters[i].hAdapter;
        esc.Type = 0; /* D3DKMT_ESCAPE_DRIVERPRIVATE */
        esc.pPrivateDriverData = &info;
        esc.PrivateDriverDataSize = sizeof(info);
        st = pEsc(&esc);
        PrintFmt("KMT[%lu] h=0x%x src=%lu luid=%08lx:%08lx GPU_INFO st=0x%08lx cnt=%u valid=0x%I64x id=0x%I64x sh=0x%I64x\n",
                 i,
                 adapters[i].hAdapter,
                 (unsigned long)adapters[i].NumOfSources,
                 (unsigned long)adapters[i].AdapterLuid.HighPart,
                 (unsigned long)adapters[i].AdapterLuid.LowPart,
                 (unsigned long)st,
                 info.Count,
                 (unsigned __int64)info.Valid,
                 (unsigned __int64)info.Value[0],
                 (unsigned __int64)info.Value[2]);

        if (NT_SUCCESS(st) && info.Valid != 0) {
            found = 1;
            if (sampleDesktop) {
                ULONGLONG start = GetTickCount64();
                PrintFmt("ms,flips,scan_flips,copies,scan_faults,gpu_failures,gpu_timeouts,job_status,mmu_status\n");
                for (unsigned sample = 0; sample <= 60; sample++) {
                    MW_ESCAPE_SCANOUT_DATA scan = {0};
                    scan.Code = MW_ESCAPE_SCANOUT;
                    scan.Mode = 3;
                    esc.pPrivateDriverData = &scan;
                    esc.PrivateDriverDataSize = sizeof(scan);
                    LONG scanStatus = pEsc(&esc);

                    memset(&stats, 0, sizeof(stats));
                    stats.Code = MW_ESCAPE_STATS;
                    esc.pPrivateDriverData = &stats;
                    esc.PrivateDriverDataSize = sizeof(stats);
                    st = pEsc(&esc);
                    if (NT_SUCCESS(st) && NT_SUCCESS(scanStatus)) {
                        PrintFmt("%I64u,%u,%u,%u,%u,%u,%u,0x%x,0x%x\n",
                                 GetTickCount64() - start, stats.Flips, scan.Flips,
                                 stats.FlipCopies, scan.Faults, stats.JobsFailed,
                                 stats.JobsTimedOut, stats.LastJsStatus, stats.LastFaultStatus);
                    } else {
                        PrintFmt("%I64u,query_failed,0x%08lx,0x%08lx\n",
                                 GetTickCount64() - start, (unsigned long)st, (unsigned long)scanStatus);
                    }
                    if (sample < 60)
                        Sleep(1000);
                }
                ca.hAdapter = adapters[i].hAdapter;
                pClose(&ca);
                continue;
            }
            memset(&wddm, 0, sizeof(wddm));
            wddm.Code = MW_ESCAPE_WDDM;
            esc.pPrivateDriverData = &wddm;
            esc.PrivateDriverDataSize = sizeof(wddm);
            st = pEsc(&esc);
            PrintFmt("KMT[%lu] WDDM st=0x%08lx ver=0x%x needs=0x%x\n",
                     i, (unsigned long)st, wddm.WddmVersion, wddm.Needs);

            memset(&perf, 0, sizeof(perf));
            perf.Code = MW_ESCAPE_PERF;
            esc.pPrivateDriverData = &perf;
            esc.PrivateDriverDataSize = sizeof(perf);
            st = pEsc(&esc);
            PrintFmt("KMT[%lu] PERF st=0x%08lx gpu_hz=%u\n",
                     i, (unsigned long)st, perf.GpuHz);

            memset(&stats, 0, sizeof(stats));
            stats.Code = MW_ESCAPE_STATS;
            esc.pPrivateDriverData = &stats;
            esc.PrivateDriverDataSize = sizeof(stats);
            st = pEsc(&esc);
            PrintFmt("KMT[%lu] STATS st=0x%08lx renders=%u submits=%u done=%u failed=%u flips=%u vsyncs=%u\n",
                     i, (unsigned long)st, stats.Renders, stats.Submits, stats.JobsDone,
                     stats.JobsFailed, stats.Flips, stats.Vsyncs);
        }

        ca.hAdapter = adapters[i].hAdapter;
        pClose(&ca);
    }
    return found ? 0 : 1;
}

typedef HRESULT (WINAPI *PFN_CreateDXGIFactory1)(REFIID, void **);
typedef HRESULT (WINAPI *PFN_D3D11CreateDevice)(
    IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL *, UINT, UINT,
    ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *PFN_D3D11CreateDeviceAndSwapChain)(
    IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL *, UINT, UINT,
    const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **,
    ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
typedef HRESULT (WINAPI *PFN_D3DCompile)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *,
    LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);

typedef ATOM (WINAPI *PFN_RegisterClassA)(const WNDCLASSA *);
typedef HWND (WINAPI *PFN_CreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef BOOL (WINAPI *PFN_ShowWindow)(HWND, int);
typedef BOOL (WINAPI *PFN_DestroyWindow)(HWND);
typedef BOOL (WINAPI *PFN_PeekMessageA)(LPMSG, HWND, UINT, UINT, UINT);
typedef LRESULT (WINAPI *PFN_DispatchMessageA)(const MSG *);
typedef LRESULT (WINAPI *PFN_DefWindowProcA)(HWND, UINT, WPARAM, LPARAM);

static const GUID kIidIDXGIFactory1 = {
    0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 }
};
static const GUID kIidID3D11Texture2D = {
    0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c }
};

static void CopyBytes(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
}

static const char kStressHlsl[] =
    "cbuffer Cb : register(b0) { float4 tint; };\n"
    "float4 vs(float2 p : POSITION) : SV_Position { return float4(p, 0.0, 1.0); }\n"
    "float4 ps() : SV_Target { return tint; }\n";

static int StressD3d11AndScanout(
    IDXGIAdapter1 *pick,
    ID3D11Device *dev,
    ID3D11DeviceContext *ctx,
    PFN_D3D11CreateDeviceAndSwapChain pCreateDevSwap,
    PFN_D3DCompile pCompile,
    HMODULE hU32)
{
    ID3DBlob *vsb = NULL, *psb = NULL, *err = NULL;
    ID3D11VertexShader *vs = NULL;
    ID3D11PixelShader *ps = NULL;
    ID3D11InputLayout *il = NULL;
    ID3D11Buffer *vb = NULL, *cb = NULL;
    ID3D11Texture2D *rt = NULL, *st = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    D3D11_INPUT_ELEMENT_DESC ied = { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
    D3D11_BUFFER_DESC bd;
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE mapped;
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, 256.0f, 256.0f, 0.0f, 1.0f };
    UINT stride = 8, offset = 0;
    HRESULT hr;
    int rc = 1;

    hr = pCompile(kStressHlsl, sizeof(kStressHlsl) - 1, "stress", NULL, NULL, "vs", "vs_4_0", 0, 0, &vsb, &err);
    if (err) { ID3D10Blob_Release(err); err = NULL; }
    if (FAILED(hr)) { PrintFmt("STRESS: vs compile hr=0x%08lx\n", (unsigned long)hr); goto out; }

    hr = pCompile(kStressHlsl, sizeof(kStressHlsl) - 1, "stress", NULL, NULL, "ps", "ps_4_0", 0, 0, &psb, &err);
    if (err) { ID3D10Blob_Release(err); err = NULL; }
    if (FAILED(hr)) { PrintFmt("STRESS: ps compile hr=0x%08lx\n", (unsigned long)hr); goto out; }

    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), NULL, &vs);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb), ID3D10Blob_GetBufferSize(psb), NULL, &ps);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreateInputLayout(dev, &ied, 1, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), &il);
    if (FAILED(hr)) goto out;

    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = 18 * 2 * sizeof(float);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(dev, &bd, NULL, &vb);
    if (FAILED(hr)) goto out;

    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(dev, &bd, NULL, &cb);
    if (FAILED(hr)) goto out;

    memset(&td, 0, sizeof(td));
    td.Width = 256; td.Height = 256; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &rt);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)rt, NULL, &rtv);
    if (FAILED(hr)) goto out;

    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &st);
    if (FAILED(hr)) goto out;

    /* 250 batches x 40 draws = 10,000 JS1+JS0 draws with dynamic VB/CB updates + BO reuse */
    for (UINT f = 0; f < 250; f++) {
        float tri[36] = {
            -1.0f,  1.0f,  1.0f,  1.0f,  1.0f, -1.0f,
            -1.0f,  1.0f,  1.0f, -1.0f, -1.0f, -1.0f,
            -0.8f,  0.8f,  0.8f,  0.8f,  0.0f, -0.8f,
            -0.5f,  0.5f,  0.5f,  0.5f,  0.5f, -0.5f,
            -0.3f,  0.3f,  0.3f,  0.3f, -0.3f, -0.3f,
             0.0f,  0.9f,  0.9f, -0.9f, -0.9f, -0.9f,
        };
        float cbData[4] = {
            (f & 1) ? 1.0f : 0.0f,
            (f & 2) ? 1.0f : 0.0f,
            (f & 4) ? 1.0f : 0.0f,
            1.0f
        };
        float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        tri[0] += 0.001f * (float)(f % 7);

        hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) { PrintFmt("STRESS: Map VB f=%u hr=0x%08lx\n", f, (unsigned long)hr); goto out; }
        CopyBytes(mapped.pData, tri, sizeof(tri));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)vb, 0);

        hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) { PrintFmt("STRESS: Map CB f=%u hr=0x%08lx\n", f, (unsigned long)hr); goto out; }
        CopyBytes(mapped.pData, cbData, sizeof(cbData));
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)cb, 0);

        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
        ID3D11DeviceContext_IASetInputLayout(ctx, il);
        ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
        ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, bg);
        for (UINT d = 0; d < 40; d++)
            ID3D11DeviceContext_Draw(ctx, 18, 0);
        if ((f % 5) == 4 || f == 0 || f == 124 || f == 249)
            ID3D11DeviceContext_Flush(ctx);

        if (f == 0 || f == 124 || f == 249) {
            UINT gotPx = 0;
            UINT expect = 0xFF000000u |
                          ((f & 1) ? 0x000000FFu : 0u) |
                          ((f & 2) ? 0x0000FF00u : 0u) |
                          ((f & 4) ? 0x00FF0000u : 0u);
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)rt);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mapped);
            if (FAILED(hr)) { PrintFmt("STRESS: Map st f=%u hr=0x%08lx\n", f, (unsigned long)hr); goto out; }
            gotPx = *((const UINT *)((const unsigned char *)mapped.pData + 128 * mapped.RowPitch) + 128);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0);
            if (gotPx != expect) {
                PrintFmt("STRESS: pixel mismatch f=%u got=0x%08x expect=0x%08x\n", f, gotPx, expect);
                goto out;
            }
        }
        if ((f % 16) == 15) {
            D3D11_TEXTURE2D_DESC tmpd = td;
            ID3D11Texture2D *t2 = NULL;
            ID3D11RenderTargetView *t2v = NULL;
            tmpd.Width = 128; tmpd.Height = 128;
            tmpd.Usage = D3D11_USAGE_DEFAULT;
            tmpd.BindFlags = D3D11_BIND_RENDER_TARGET;
            tmpd.CPUAccessFlags = 0;
            if (SUCCEEDED(ID3D11Device_CreateTexture2D(dev, &tmpd, NULL, &t2))) {
                if (SUCCEEDED(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t2, NULL, &t2v))) {
                    D3D11_VIEWPORT tvp = { 0.0f, 0.0f, 128.0f, 128.0f, 0.0f, 1.0f };
                    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &t2v, NULL);
                    ID3D11DeviceContext_RSSetViewports(ctx, 1, &tvp);
                    ID3D11DeviceContext_ClearRenderTargetView(ctx, t2v, cbData);
                    ID3D11DeviceContext_Draw(ctx, 6, 0);
                    ID3D11DeviceContext_Flush(ctx);
                    ID3D11RenderTargetView_Release(t2v);
                }
                ID3D11Texture2D_Release(t2);
            }
        }
    }
    PrintFmt("STRESS: 10000 D3D11 draws + dynamic VB/CB + RT churn PASSED\n");

    if (hU32 && pCreateDevSwap) {
        PFN_RegisterClassA pReg = (PFN_RegisterClassA)GetProcAddress(hU32, "RegisterClassA");
        PFN_CreateWindowExA pWin = (PFN_CreateWindowExA)GetProcAddress(hU32, "CreateWindowExA");
        PFN_ShowWindow pShow = (PFN_ShowWindow)GetProcAddress(hU32, "ShowWindow");
        PFN_DestroyWindow pDest = (PFN_DestroyWindow)GetProcAddress(hU32, "DestroyWindow");
        PFN_DefWindowProcA pDef = (PFN_DefWindowProcA)GetProcAddress(hU32, "DefWindowProcA");
        if (pReg && pWin && pShow && pDest && pDef) {
            WNDCLASSA wc;
            memset(&wc, 0, sizeof(wc));
            wc.lpfnWndProc = pDef;
            wc.lpszClassName = "ExynosMaliStressWnd";
            pReg(&wc);
            for (int round = 0; round < 2; round++) {
                UINT w = (round == 0) ? 800 : 1440;
                UINT h = (round == 0) ? 600 : 2960;
                HWND hwnd = pWin(0, wc.lpszClassName, "stress", WS_POPUP, 0, 0, (int)w, (int)h, NULL, NULL, NULL, NULL);
                DXGI_SWAP_CHAIN_DESC sd;
                IDXGISwapChain *sc = NULL;
                ID3D11Device *sdev = NULL;
                ID3D11DeviceContext *sctx = NULL;
                D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0, gotFl = 0;
                memset(&sd, 0, sizeof(sd));
                sd.BufferCount = 2;
                sd.BufferDesc.Width = w;
                sd.BufferDesc.Height = h;
                sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sd.OutputWindow = hwnd;
                sd.SampleDesc.Count = 1;
                sd.Windowed = TRUE;
                sd.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
                if (hwnd) pShow(hwnd, 5);
                hr = pCreateDevSwap((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                                    D3D11_SDK_VERSION, &sd, &sc, &sdev, &gotFl, &sctx);
                if (FAILED(hr) || !sc) {
                    PrintFmt("STRESS: SwapChain round=%d (%ux%u) hr=0x%08lx\n", round, w, h, (unsigned long)hr);
                    if (hwnd) pDest(hwnd);
                    goto out;
                }
                for (UINT p = 0; p < 20; p++) {
                    ID3D11Texture2D *bb = NULL;
                    ID3D11RenderTargetView *brtv = NULL;
                    if (SUCCEEDED(IDXGISwapChain_GetBuffer(sc, 0, &kIidID3D11Texture2D, (void **)&bb))) {
                        if (SUCCEEDED(ID3D11Device_CreateRenderTargetView(sdev, (ID3D11Resource *)bb, NULL, &brtv))) {
                            float col[4] = { (p & 1) ? 0.8f : 0.2f, 0.3f, (float)round, 1.0f };
                            ID3D11DeviceContext_ClearRenderTargetView(sctx, brtv, col);
                            ID3D11RenderTargetView_Release(brtv);
                        }
                        ID3D11Texture2D_Release(bb);
                    }
                    hr = IDXGISwapChain_Present(sc, 0, 0);
                    if (FAILED(hr)) {
                        PrintFmt("STRESS: Present round=%d p=%u hr=0x%08lx\n", round, p, (unsigned long)hr);
                        IDXGISwapChain_Release(sc);
                        ID3D11DeviceContext_Release(sctx);
                        ID3D11Device_Release(sdev);
                        if (hwnd) pDest(hwnd);
                        goto out;
                    }
                }
                if (round == 0) {
                    hr = IDXGISwapChain_ResizeBuffers(sc, 2, 640, 480, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
                    PrintFmt("STRESS: ResizeBuffers hr=0x%08lx\n", (unsigned long)hr);
                    for (UINT p = 0; p < 10; p++)
                        (void)IDXGISwapChain_Present(sc, 0, 0);
                }
                IDXGISwapChain_Release(sc);
                ID3D11DeviceContext_Release(sctx);
                ID3D11Device_Release(sdev);
                if (hwnd) pDest(hwnd);
            }
            PrintFmt("STRESS: SwapChain recreate + ScanOut map/flip/unmap PASSED\n");
            {
                /* Non-fatal fullscreen mode probe to exercise direct SetVidPnSourceAddress flips if DXGI allows it in WinPE. */
                PFN_PeekMessageA pPeek = (PFN_PeekMessageA)GetProcAddress(hU32, "PeekMessageA");
                PFN_DispatchMessageA pDisp = (PFN_DispatchMessageA)GetProcAddress(hU32, "DispatchMessageA");
                HWND hwndFs = pWin(0, wc.lpszClassName, "stress-fs", WS_POPUP, 0, 0, 1440, 2960, NULL, NULL, NULL, NULL);
                DXGI_SWAP_CHAIN_DESC sd;
                IDXGISwapChain *fsc = NULL;
                ID3D11Device *fdev = NULL;
                ID3D11DeviceContext *fctx = NULL;
                D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0, gotFl = 0;
                memset(&sd, 0, sizeof(sd));
                sd.BufferCount = 2;
                sd.BufferDesc.Width = 1440;
                sd.BufferDesc.Height = 2960;
                sd.BufferDesc.RefreshRate.Numerator = 60;
                sd.BufferDesc.RefreshRate.Denominator = 1;
                sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sd.OutputWindow = hwndFs;
                sd.SampleDesc.Count = 1;
                sd.Windowed = TRUE;
                sd.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
                sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
                if (hwndFs) pShow(hwndFs, 5);
                hr = pCreateDevSwap((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                                    D3D11_SDK_VERSION, &sd, &fsc, &fdev, &gotFl, &fctx);
                if (SUCCEEDED(hr) && fsc) {
                    HRESULT fsHr = IDXGISwapChain_SetFullscreenState(fsc, TRUE, NULL);
                    PrintFmt("STRESS: SetFullscreenState(TRUE) hr=0x%08lx\n", (unsigned long)fsHr);
                    if (SUCCEEDED(fsHr)) {
                        for (UINT p = 0; p < 4; p++) {
                            ID3D11Texture2D *bb = NULL;
                            ID3D11RenderTargetView *brtv = NULL;
                            if (SUCCEEDED(IDXGISwapChain_GetBuffer(fsc, 0, &kIidID3D11Texture2D, (void **)&bb))) {
                                if (SUCCEEDED(ID3D11Device_CreateRenderTargetView(fdev, (ID3D11Resource *)bb, NULL, &brtv))) {
                                    float col[4] = { (p & 1) ? 0.1f : 0.9f, 0.7f, 0.2f, 1.0f };
                                    ID3D11DeviceContext_ClearRenderTargetView(fctx, brtv, col);
                                    ID3D11RenderTargetView_Release(brtv);
                                }
                                ID3D11Texture2D_Release(bb);
                            }
                            hr = IDXGISwapChain_Present(fsc, 1, 0);
                            if (pPeek && pDisp) {
                                MSG m;
                                while (pPeek(&m, NULL, 0, 0, PM_REMOVE))
                                    pDisp(&m);
                            }
                        }
                        PrintFmt("STRESS: Fullscreen Present x4 last_hr=0x%08lx\n", (unsigned long)hr);
                        (void)IDXGISwapChain_SetFullscreenState(fsc, FALSE, NULL);
                    }
                    IDXGISwapChain_Release(fsc);
                    ID3D11DeviceContext_Release(fctx);
                    ID3D11Device_Release(fdev);
                } else {
                    PrintFmt("STRESS: Fullscreen swapchain create hr=0x%08lx\n", (unsigned long)hr);
                }
                if (hwndFs) pDest(hwndFs);
            }
        }
    }

    /* Textured + Indexed DrawIndexed verification (JS1 vertex/tiler + JS0 SRV/sampler) */
    {
        static const char kTexHlsl[] =
            "Texture2D tex0 : register(t0);\n"
            "SamplerState samp0 : register(s0);\n"
            "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
            "VSOut vs(float2 p : POSITION) {\n"
            "    VSOut o; o.pos = float4(p, 0.0, 1.0); o.uv = p * 0.5 + 0.5; return o;\n"
            "}\n"
            "float4 ps(VSOut i) : SV_Target { return tex0.Sample(samp0, i.uv); }\n";
        static const float kQuad[8] = { -1.0f, -1.0f,  1.0f, -1.0f,  -1.0f, 1.0f,  1.0f, 1.0f };
        static const unsigned short kIdx[6] = { 0, 2, 1,  1, 2, 3 };
        ID3DBlob *tvsb = NULL, *tpsb = NULL;
        ID3D11VertexShader *tvs = NULL;
        ID3D11PixelShader *tps = NULL;
        ID3D11InputLayout *til = NULL;
        ID3D11Buffer *tvb = NULL, *tib = NULL;
        ID3D11Texture2D *tex = NULL;
        ID3D11ShaderResourceView *srv = NULL;
        ID3D11SamplerState *samp = NULL;
        UINT *texels = NULL;
        D3D11_SUBRESOURCE_DATA init;
        D3D11_TEXTURE2D_DESC xtd;
        D3D11_SAMPLER_DESC xsd;
        const UINT kWantPx = 0xFF804020u;
        UINT gotTexPx = 0;

        hr = pCompile(kTexHlsl, sizeof(kTexHlsl) - 1, "texquad", NULL, NULL, "vs", "vs_4_0", 0, 0, &tvsb, &err);
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (FAILED(hr)) { PrintFmt("STRESS: tex vs hr=0x%08lx\n", (unsigned long)hr); goto tex_out; }
        hr = pCompile(kTexHlsl, sizeof(kTexHlsl) - 1, "texquad", NULL, NULL, "ps", "ps_4_0", 0, 0, &tpsb, &err);
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (FAILED(hr)) { PrintFmt("STRESS: tex ps hr=0x%08lx\n", (unsigned long)hr); goto tex_out; }

        hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(tvsb), ID3D10Blob_GetBufferSize(tvsb), NULL, &tvs);
        if (FAILED(hr)) goto tex_out;
        hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(tpsb), ID3D10Blob_GetBufferSize(tpsb), NULL, &tps);
        if (FAILED(hr)) goto tex_out;
        hr = ID3D11Device_CreateInputLayout(dev, &ied, 1, ID3D10Blob_GetBufferPointer(tvsb), ID3D10Blob_GetBufferSize(tvsb), &til);
        if (FAILED(hr)) goto tex_out;

        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(kQuad);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        memset(&init, 0, sizeof(init));
        init.pSysMem = kQuad;
        hr = ID3D11Device_CreateBuffer(dev, &bd, &init, &tvb);
        if (FAILED(hr)) goto tex_out;

        bd.ByteWidth = sizeof(kIdx);
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        init.pSysMem = kIdx;
        hr = ID3D11Device_CreateBuffer(dev, &bd, &init, &tib);
        if (FAILED(hr)) goto tex_out;

        texels = (UINT *)HeapAlloc(GetProcessHeap(), 0, 64u * 64u * sizeof(UINT));
        if (!texels) goto tex_out;
        for (UINT ti = 0; ti < 64u * 64u; ti++)
            texels[ti] = kWantPx;

        memset(&xtd, 0, sizeof(xtd));
        xtd.Width = 64; xtd.Height = 64; xtd.MipLevels = 1; xtd.ArraySize = 1;
        xtd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        xtd.SampleDesc.Count = 1;
        xtd.Usage = D3D11_USAGE_IMMUTABLE;
        xtd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        init.pSysMem = texels;
        init.SysMemPitch = 64u * 4u;
        init.SysMemSlicePitch = 0;
        hr = ID3D11Device_CreateTexture2D(dev, &xtd, &init, &tex);
        if (FAILED(hr)) goto tex_out;
        hr = ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)tex, NULL, &srv);
        if (FAILED(hr)) goto tex_out;

        memset(&xsd, 0, sizeof(xsd));
        xsd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        xsd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        xsd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        xsd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        xsd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        xsd.MaxLOD = 3.402823466e+38F;
        hr = ID3D11Device_CreateSamplerState(dev, &xsd, &samp);
        if (FAILED(hr)) goto tex_out;

        {
            const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
            ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black);
            ID3D11DeviceContext_IASetInputLayout(ctx, til);
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &tvb, &stride, &offset);
            ID3D11DeviceContext_IASetIndexBuffer(ctx, tib, DXGI_FORMAT_R16_UINT, 0);
            ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_VSSetShader(ctx, tvs, NULL, 0);
            ID3D11DeviceContext_PSSetShader(ctx, tps, NULL, 0);
            ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 1, &srv);
            ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &samp);
            ID3D11DeviceContext_DrawIndexed(ctx, 6, 0, 0);
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)rt);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mapped);
            if (FAILED(hr)) { PrintFmt("STRESS: tex Map hr=0x%08lx\n", (unsigned long)hr); goto tex_out; }
            gotTexPx = *((const UINT *)((const unsigned char *)mapped.pData + 128u * mapped.RowPitch) + 128u);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0);
        }
        PrintFmt("STRESS: DrawIndexed+SRV pixel=0x%08x (want 0x%08x)\n", gotTexPx, kWantPx);
        if (gotTexPx != kWantPx) {
            hr = E_FAIL;
        } else {
            hr = S_OK;
        }

    tex_out:
        if (texels) HeapFree(GetProcessHeap(), 0, texels);
        if (samp) ID3D11SamplerState_Release(samp);
        if (srv) ID3D11ShaderResourceView_Release(srv);
        if (tex) ID3D11Texture2D_Release(tex);
        if (tib) ID3D11Buffer_Release(tib);
        if (tvb) ID3D11Buffer_Release(tvb);
        if (til) ID3D11InputLayout_Release(til);
        if (tps) ID3D11PixelShader_Release(tps);
        if (tvs) ID3D11VertexShader_Release(tvs);
        if (tpsb) ID3D10Blob_Release(tpsb);
        if (tvsb) ID3D10Blob_Release(tvsb);
        if (FAILED(hr) || gotTexPx != kWantPx)
            goto out;
    }
    rc = 0;
out:
    if (st) ID3D11Texture2D_Release(st);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    if (rt) ID3D11Texture2D_Release(rt);
    if (cb) ID3D11Buffer_Release(cb);
    if (vb) ID3D11Buffer_Release(vb);
    if (il) ID3D11InputLayout_Release(il);
    if (ps) ID3D11PixelShader_Release(ps);
    if (vs) ID3D11VertexShader_Release(vs);
    if (psb) ID3D10Blob_Release(psb);
    if (vsb) ID3D10Blob_Release(vsb);
    return rc;
}

static const char kHlsl[] =
    "float4 vs(float2 p : POSITION) : SV_Position { return float4(p, 0.0, 1.0); }\n"
    "float4 ps() : SV_Target { return float4(1.0, 0.0, 0.0, 1.0); }\n";

static int TestTdrRecovery(
    IDXGIAdapter1 *pick,
    PFN_D3D11CreateDevice pCreateDev,
    PFN_D3DCompile pCompile)
{
    static const char kTdrHlsl[] =
        "cbuffer TdrCb : register(b0) { uint iters; uint p0; uint p1; uint p2; float4 seed; };\n"
        "float4 vs(float2 p : POSITION) : SV_Position { return float4(p, 0.0, 1.0); }\n"
        "float4 ps(float4 pos : SV_Position) : SV_Target {\n"
        "    float4 v = seed + pos * 0.0001f;\n"
        "    [loop] for (uint i = 0; i < iters; i++) {\n"
        "        v = sin(v * 1.0001f + seed);\n"
        "        v = cos(v * 0.9999f - seed);\n"
        "    }\n"
        "    return v * 0.0001f + float4(0.25f, 0.5f, 0.75f, 1.0f);\n"
        "}\n";
    static const float kQuad[12] = {
        -1.0f, -1.0f,  -1.0f, 1.0f,   1.0f, -1.0f,
         1.0f, -1.0f,  -1.0f, 1.0f,   1.0f,  1.0f
    };
    static const float kTri[6] = {
         0.0f, -0.6f,   0.6f, 0.6f,  -0.6f,  0.6f
    };
    struct TdrCbData { UINT iters, p0, p1, p2; float seed[4]; };
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0, got = 0;
    ID3D11Device *tdrDev = NULL, *recDev = NULL;
    ID3D11DeviceContext *tdrCtx = NULL, *recCtx = NULL;
    ID3DBlob *vsb = NULL, *psb = NULL, *err = NULL;
    ID3D11VertexShader *vs = NULL;
    ID3D11PixelShader *ps = NULL;
    ID3D11InputLayout *il = NULL;
    ID3D11Buffer *vb = NULL, *cb = NULL;
    ID3D11Texture2D *rt = NULL, *st = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    ID3D11Texture2D *rrt = NULL, *rst = NULL;
    ID3D11RenderTargetView *rrtv = NULL;
    ID3D11Buffer *rvb = NULL;
    ID3D11VertexShader *rvs = NULL;
    ID3D11PixelShader *rps = NULL;
    ID3D11InputLayout *ril = NULL;
    ID3DBlob *rvsb = NULL, *rpsb = NULL;
    D3D11_INPUT_ELEMENT_DESC ied = { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
    D3D11_TEXTURE2D_DESC td;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    D3D11_MAPPED_SUBRESOURCE mapped;
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, 512.0f, 512.0f, 0.0f, 1.0f };
    UINT stride = 8, offset = 0;
    ULONGLONG t0, probeMs = 0, tdrMs = 0;
    UINT probeIters = 500u, tdrIters = 32000u;
    HRESULT hr, mapHr = S_OK, remHr = S_OK;
    UINT centre = 0, corner = 0;
    int rc = 1;

    hr = pCreateDev((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                    D3D11_SDK_VERSION, &tdrDev, &got, &tdrCtx);
    if (FAILED(hr)) { PrintFmt("TDR: CreateDevice hr=0x%08lx\n", (unsigned long)hr); goto out; }

    hr = pCompile(kTdrHlsl, sizeof(kTdrHlsl) - 1, "tdr", NULL, NULL, "vs", "vs_4_0", 0, 0, &vsb, &err);
    if (err) { ID3D10Blob_Release(err); err = NULL; }
    if (FAILED(hr)) goto out;
    hr = pCompile(kTdrHlsl, sizeof(kTdrHlsl) - 1, "tdr", NULL, NULL, "ps", "ps_4_0", 0, 0, &psb, &err);
    if (err) { ID3D10Blob_Release(err); err = NULL; }
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreateVertexShader(tdrDev, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), NULL, &vs);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreatePixelShader(tdrDev, ID3D10Blob_GetBufferPointer(psb), ID3D10Blob_GetBufferSize(psb), NULL, &ps);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreateInputLayout(tdrDev, &ied, 1, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), &il);
    if (FAILED(hr)) goto out;

    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(kQuad);
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    memset(&init, 0, sizeof(init));
    init.pSysMem = kQuad;
    hr = ID3D11Device_CreateBuffer(tdrDev, &bd, &init, &vb);
    if (FAILED(hr)) goto out;

    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(struct TdrCbData);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = ID3D11Device_CreateBuffer(tdrDev, &bd, NULL, &cb);
    if (FAILED(hr)) goto out;

    memset(&td, 0, sizeof(td));
    td.Width = 512; td.Height = 512; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr = ID3D11Device_CreateTexture2D(tdrDev, &td, NULL, &rt);
    if (FAILED(hr)) goto out;
    hr = ID3D11Device_CreateRenderTargetView(tdrDev, (ID3D11Resource *)rt, NULL, &rtv);
    if (FAILED(hr)) goto out;

    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(tdrDev, &td, NULL, &st);
    if (FAILED(hr)) goto out;

    /* Calibrate shader loop cost so the next draw reliably crosses the 2s TDR timeout */
    for (int step = 0; step < 2; step++) {
        struct TdrCbData cbv = { probeIters, 0, 0, 0, { 0.31f, 0.57f, 0.83f, 1.0f } };
        hr = ID3D11DeviceContext_Map(tdrCtx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) goto out;
        CopyBytes(mapped.pData, &cbv, sizeof(cbv));
        ID3D11DeviceContext_Unmap(tdrCtx, (ID3D11Resource *)cb, 0);
        ID3D11DeviceContext_OMSetRenderTargets(tdrCtx, 1, &rtv, NULL);
        ID3D11DeviceContext_RSSetViewports(tdrCtx, 1, &vp);
        ID3D11DeviceContext_IASetInputLayout(tdrCtx, il);
        ID3D11DeviceContext_IASetVertexBuffers(tdrCtx, 0, 1, &vb, &stride, &offset);
        ID3D11DeviceContext_IASetPrimitiveTopology(tdrCtx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(tdrCtx, vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(tdrCtx, ps, NULL, 0);
        ID3D11DeviceContext_PSSetConstantBuffers(tdrCtx, 0, 1, &cb);
        t0 = GetTickCount64();
        ID3D11DeviceContext_Draw(tdrCtx, 6, 0);
        ID3D11DeviceContext_CopyResource(tdrCtx, (ID3D11Resource *)st, (ID3D11Resource *)rt);
        hr = ID3D11DeviceContext_Map(tdrCtx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mapped);
        probeMs = GetTickCount64() - t0;
        if (SUCCEEDED(hr)) ID3D11DeviceContext_Unmap(tdrCtx, (ID3D11Resource *)st, 0);
        if (probeMs >= 60 || step == 1)
            break;
        probeIters = 4000u;
    }
    tdrIters = (UINT)((ULONGLONG)probeIters * 4000ull / (probeMs > 10 ? probeMs : 10));
    if (tdrIters < 12000u) tdrIters = 12000u;
    if (tdrIters > 500000u) tdrIters = 500000u;

    {
        struct TdrCbData cbv = { tdrIters, 0, 0, 0, { 0.41f, 0.67f, 0.91f, 1.0f } };
        hr = ID3D11DeviceContext_Map(tdrCtx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) goto out;
        CopyBytes(mapped.pData, &cbv, sizeof(cbv));
        ID3D11DeviceContext_Unmap(tdrCtx, (ID3D11Resource *)cb, 0);
        t0 = GetTickCount64();
        ID3D11DeviceContext_Draw(tdrCtx, 6, 0);
        ID3D11DeviceContext_CopyResource(tdrCtx, (ID3D11Resource *)st, (ID3D11Resource *)rt);
        mapHr = ID3D11DeviceContext_Map(tdrCtx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mapped);
        tdrMs = GetTickCount64() - t0;
        if (SUCCEEDED(mapHr)) ID3D11DeviceContext_Unmap(tdrCtx, (ID3D11Resource *)st, 0);
        remHr = ID3D11Device_GetDeviceRemovedReason(tdrDev);
        PrintFmt("TDR: probe=%u->%llums iters=%u run=%llums map_hr=0x%08lx removed=0x%08lx\n",
                 probeIters, probeMs, tdrIters, tdrMs, (unsigned long)mapHr, (unsigned long)remHr);
    }

    if (st) { ID3D11Texture2D_Release(st); st = NULL; }
    if (rtv) { ID3D11RenderTargetView_Release(rtv); rtv = NULL; }
    if (rt) { ID3D11Texture2D_Release(rt); rt = NULL; }
    if (cb) { ID3D11Buffer_Release(cb); cb = NULL; }
    if (vb) { ID3D11Buffer_Release(vb); vb = NULL; }
    if (il) { ID3D11InputLayout_Release(il); il = NULL; }
    if (ps) { ID3D11PixelShader_Release(ps); ps = NULL; }
    if (vs) { ID3D11VertexShader_Release(vs); vs = NULL; }
    ID3D11DeviceContext_Release(tdrCtx); tdrCtx = NULL;
    ID3D11Device_Release(tdrDev); tdrDev = NULL;
    {
        typedef int (__cdecl *PFN_fflush)(void *);
        HMODULE hCrt = GetModuleHandleA("ucrtbase.dll");
        PFN_fflush pFlush;
        if (!hCrt) hCrt = GetModuleHandleA("msvcrt.dll");
        pFlush = hCrt ? (PFN_fflush)GetProcAddress(hCrt, "fflush") : NULL;
        if (pFlush) pFlush(NULL);
    }
    PrintFmt("TDR: after tdrDev release\n");
    Sleep(300);

    /* Fresh D3D11 device + triangle readback after WDDM recovery. */
    hr = pCreateDev((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                    D3D11_SDK_VERSION, &recDev, &got, &recCtx);
    if (FAILED(hr)) { PrintFmt("TDR: post-TDR CreateDevice hr=0x%08lx\n", (unsigned long)hr); goto out; }

    {
        ID3D11RasterizerState *rrs = NULL;
        D3D11_RASTERIZER_DESC rd;

        hr = pCompile(kHlsl, sizeof(kHlsl) - 1, "rec", NULL, NULL, "vs", "vs_4_0", 0, 0, &rvsb, &err);
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (FAILED(hr)) goto rec_out;
        hr = pCompile(kHlsl, sizeof(kHlsl) - 1, "rec", NULL, NULL, "ps", "ps_4_0", 0, 0, &rpsb, &err);
        if (err) { ID3D10Blob_Release(err); err = NULL; }
        if (FAILED(hr)) goto rec_out;
        hr = ID3D11Device_CreateVertexShader(recDev, ID3D10Blob_GetBufferPointer(rvsb), ID3D10Blob_GetBufferSize(rvsb), NULL, &rvs);
        if (FAILED(hr)) goto rec_out;
        hr = ID3D11Device_CreatePixelShader(recDev, ID3D10Blob_GetBufferPointer(rpsb), ID3D10Blob_GetBufferSize(rpsb), NULL, &rps);
        if (FAILED(hr)) goto rec_out;
        hr = ID3D11Device_CreateInputLayout(recDev, &ied, 1, ID3D10Blob_GetBufferPointer(rvsb), ID3D10Blob_GetBufferSize(rvsb), &ril);
        if (FAILED(hr)) goto rec_out;

        memset(&rd, 0, sizeof(rd));
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        hr = ID3D11Device_CreateRasterizerState(recDev, &rd, &rrs);
        if (FAILED(hr)) goto rec_out;

        memset(&bd, 0, sizeof(bd));
        bd.ByteWidth = sizeof(kTri);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        memset(&init, 0, sizeof(init));
        init.pSysMem = kTri;
        hr = ID3D11Device_CreateBuffer(recDev, &bd, &init, &rvb);
        if (FAILED(hr)) goto rec_out;

        memset(&td, 0, sizeof(td));
        td.Width = 64; td.Height = 64; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        hr = ID3D11Device_CreateTexture2D(recDev, &td, NULL, &rrt);
        if (FAILED(hr)) goto rec_out;
        hr = ID3D11Device_CreateRenderTargetView(recDev, (ID3D11Resource *)rrt, NULL, &rrtv);
        if (FAILED(hr)) goto rec_out;

        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = ID3D11Device_CreateTexture2D(recDev, &td, NULL, &rst);
        if (FAILED(hr)) goto rec_out;

        {
            const float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
            D3D11_VIEWPORT rvp = { 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f };
            ID3D11DeviceContext_ClearRenderTargetView(recCtx, rrtv, blue);
            ID3D11DeviceContext_OMSetRenderTargets(recCtx, 1, &rrtv, NULL);
            ID3D11DeviceContext_RSSetViewports(recCtx, 1, &rvp);
            ID3D11DeviceContext_RSSetState(recCtx, rrs);
            ID3D11DeviceContext_IASetVertexBuffers(recCtx, 0, 1, &rvb, &stride, &offset);
            ID3D11DeviceContext_IASetInputLayout(recCtx, ril);
            ID3D11DeviceContext_IASetPrimitiveTopology(recCtx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ID3D11DeviceContext_VSSetShader(recCtx, rvs, NULL, 0);
            ID3D11DeviceContext_PSSetShader(recCtx, rps, NULL, 0);
            ID3D11DeviceContext_Draw(recCtx, 3, 0);
            ID3D11DeviceContext_CopyResource(recCtx, (ID3D11Resource *)rst, (ID3D11Resource *)rrt);
            hr = ID3D11DeviceContext_Map(recCtx, (ID3D11Resource *)rst, 0, D3D11_MAP_READ, 0, &mapped);
            if (FAILED(hr)) { PrintFmt("TDR: post-TDR Map hr=0x%08lx\n", (unsigned long)hr); goto rec_out; }
            centre = *(const UINT *)((const BYTE *)mapped.pData + 32 * mapped.RowPitch + 32 * 4);
            corner = *(const UINT *)((const BYTE *)mapped.pData + 1 * mapped.RowPitch + 1 * 4);
            ID3D11DeviceContext_Unmap(recCtx, (ID3D11Resource *)rst, 0);
        }
    rec_out:
        if (rrs) ID3D11RasterizerState_Release(rrs);
        if (FAILED(hr)) goto out;
    }
    {
        HMODULE hAdv = LoadLibraryA("advapi32.dll");
        if (hAdv) {
            typedef LONG (WINAPI *PFN_RegOpenKeyExA)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
            typedef LONG (WINAPI *PFN_RegQueryValueExA)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
            typedef LONG (WINAPI *PFN_RegCloseKey)(HKEY);
            PFN_RegOpenKeyExA pOpen = (PFN_RegOpenKeyExA)GetProcAddress(hAdv, "RegOpenKeyExA");
            PFN_RegQueryValueExA pQ = (PFN_RegQueryValueExA)GetProcAddress(hAdv, "RegQueryValueExA");
            PFN_RegCloseKey pClose = (PFN_RegCloseKey)GetProcAddress(hAdv, "RegCloseKey");
            HKEY hk = NULL;
            if (pOpen && pQ && pClose &&
                pOpen(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Enum\\ACPI\\EXYN8898\\0\\Device Parameters\\maliwddm",
                      0, KEY_READ, &hk) == 0) {
                static const char *const kNames[] = {
                    "TdrCount", "Tdr0_LastSubmitted", "Tdr0_LastCompleted", "Tdr0_QueueCount",
                    "Tdr0_JsStatus", "Tdr0_GpuStatus", "Wd_LastSubmittedFence", "Wd_LastCompletedFence",
                    "JobsFailed", "Enter_ResetEngine", "Enter_ResetFromTimeout", "Enter_RestartFromTimeout"
                };
                for (UINT qi = 0; qi < sizeof(kNames) / sizeof(kNames[0]); qi++) {
                    DWORD v = 0, sz = sizeof(v), tp = 0;
                    if (pQ(hk, kNames[qi], NULL, &tp, (LPBYTE)&v, &sz) == 0)
                        PrintFmt("TDR_REG: %s=0x%lx\n", kNames[qi], (unsigned long)v);
                }
                pClose(hk);
            }
        }
    }
    PrintFmt("TDR: post-TDR centre=0x%08x corner=0x%08x\n", centre, corner);
    if (centre == 0xff0000ffu && corner == 0xffff0000u && (FAILED(mapHr) || FAILED(remHr) || tdrMs >= 1800)) {
        PrintFmt("TDR: post-TDR D3D11 recovery PASSED\n");
        rc = 0;
    } else {
        PrintFmt("TDR: FAIL (did not trigger TDR cleanly or post-TDR draw mismatched)\n");
        rc = 1;
    }

out:
    if (rst) ID3D11Texture2D_Release(rst);
    if (rrtv) ID3D11RenderTargetView_Release(rrtv);
    if (rrt) ID3D11Texture2D_Release(rrt);
    if (rvb) ID3D11Buffer_Release(rvb);
    if (ril) ID3D11InputLayout_Release(ril);
    if (rps) ID3D11PixelShader_Release(rps);
    if (rvs) ID3D11VertexShader_Release(rvs);
    if (rpsb) ID3D10Blob_Release(rpsb);
    if (rvsb) ID3D10Blob_Release(rvsb);
    if (recCtx) ID3D11DeviceContext_Release(recCtx);
    if (recDev) ID3D11Device_Release(recDev);
    if (st) ID3D11Texture2D_Release(st);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    if (rt) ID3D11Texture2D_Release(rt);
    if (cb) ID3D11Buffer_Release(cb);
    if (vb) ID3D11Buffer_Release(vb);
    if (il) ID3D11InputLayout_Release(il);
    if (ps) ID3D11PixelShader_Release(ps);
    if (vs) ID3D11VertexShader_Release(vs);
    if (psb) ID3D10Blob_Release(psb);
    if (vsb) ID3D10Blob_Release(vsb);
    if (tdrCtx) ID3D11DeviceContext_Release(tdrCtx);
    if (tdrDev) ID3D11Device_Release(tdrDev);
    return rc;
}

static int CheckD3d11AndPresent(void)
{
    HMODULE hDxgi = LoadLibraryA("dxgi.dll");
    HMODULE hD3d11 = LoadLibraryA("d3d11.dll");
    HMODULE hComp = LoadLibraryA("D3DCompiler_47.dll");
    HMODULE hU32 = LoadLibraryA("user32.dll");
    PFN_CreateDXGIFactory1 pCreateFactory;
    PFN_D3D11CreateDevice pCreateDev;
    PFN_D3D11CreateDeviceAndSwapChain pCreateDevSwap;
    PFN_D3DCompile pCompile;
    IDXGIFactory1 *fac = NULL;
    IDXGIAdapter1 *pick = NULL, *a = NULL;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_10_0, got = 0;
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *rt = NULL, *stTex = NULL;
    ID3D11RenderTargetView *rtv = NULL;
    ID3DBlob *vsb = NULL, *psb = NULL, *err = NULL;
    ID3D11VertexShader *vs = NULL;
    ID3D11PixelShader *ps = NULL;
    ID3D11Buffer *vb = NULL;
    ID3D11InputLayout *il = NULL;
    ID3D11RasterizerState *rs = NULL;
    D3D11_BUFFER_DESC bd;
    D3D11_SUBRESOURCE_DATA init;
    D3D11_INPUT_ELEMENT_DESC ied = { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 };
    D3D11_RASTERIZER_DESC rd;
    D3D11_MAPPED_SUBRESOURCE mapped;
    const float verts[6] = { 0.0f, 0.8f, 0.8f, -0.8f, -0.8f, -0.8f };
    const float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f };
    UINT stride = 8, offset = 0;
    HRESULT hr;
    UINT centre, corner;
    int rc = 1;

    if (!hDxgi || !hD3d11 || !hComp) {
        PrintFmt("D3D: missing DLLs dxgi=%p d3d11=%p comp=%p\n", (void *)hDxgi, (void *)hD3d11, (void *)hComp);
        return 1;
    }

    pCreateFactory = (PFN_CreateDXGIFactory1)GetProcAddress(hDxgi, "CreateDXGIFactory1");
    pCreateDev = (PFN_D3D11CreateDevice)GetProcAddress(hD3d11, "D3D11CreateDevice");
    pCreateDevSwap = (PFN_D3D11CreateDeviceAndSwapChain)GetProcAddress(hD3d11, "D3D11CreateDeviceAndSwapChain");
    pCompile = (PFN_D3DCompile)GetProcAddress(hComp, "D3DCompile");
    if (!pCreateFactory || !pCreateDev || !pCompile) {
        PrintFmt("D3D: missing exports\n");
        return 1;
    }

    hr = pCreateFactory(&kIidIDXGIFactory1, (void **)&fac);
    if (FAILED(hr)) {
        PrintFmt("D3D: CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
        return 1;
    }
    for (UINT i = 0; IDXGIFactory1_EnumAdapters1(fac, i, &a) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        char ascii[128];
        int k;
        IDXGIAdapter1_GetDesc1(a, &d);
        for (k = 0; k < 127 && d.Description[k]; k++)
            ascii[k] = (d.Description[k] < 128) ? (char)d.Description[k] : '?';
        ascii[k] = 0;
        PrintFmt("D3D: adapter %u: %s (vid=0x%04x did=0x%04x luid=%08lx:%08lx flags=0x%x)\n",
                 i, ascii, d.VendorId, d.DeviceId,
                 (unsigned long)d.AdapterLuid.HighPart, (unsigned long)d.AdapterLuid.LowPart, d.Flags);
        if (!pick && WcsContainsAscii(d.Description, "Mali"))
            pick = a;
        else
            IDXGIAdapter1_Release(a);
    }
    if (!pick) {
        PrintFmt("D3D: FAIL no Mali DXGI adapter found\n");
        goto done;
    }

    hr = pCreateDev((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                    D3D11_SDK_VERSION, &dev, &got, &ctx);
    PrintFmt("D3D: D3D11CreateDevice(hw) hr=0x%08lx fl=0x%x\n", (unsigned long)hr, got);
    if (FAILED(hr))
        goto done;
    if (StressD3d11AndScanout(pick, dev, ctx, pCreateDevSwap, pCompile, hU32) != 0)
        goto done;

    memset(&td, 0, sizeof(td));
    td.Width = td.Height = 64;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &rt);
    if (FAILED(hr)) { PrintFmt("D3D: CreateTexture2D(rt) hr=0x%08lx\n", (unsigned long)hr); goto done; }

    hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)rt, NULL, &rtv);
    if (FAILED(hr)) { PrintFmt("D3D: CreateRTV hr=0x%08lx\n", (unsigned long)hr); goto done; }

    hr = pCompile(kHlsl, sizeof(kHlsl) - 1, "tri", NULL, NULL, "vs", "vs_4_0", 0, 0, &vsb, &err);
    if (FAILED(hr)) { PrintFmt("D3D: VS compile hr=0x%08lx\n", (unsigned long)hr); goto done; }
    hr = pCompile(kHlsl, sizeof(kHlsl) - 1, "tri", NULL, NULL, "ps", "ps_4_0", 0, 0, &psb, &err);
    if (FAILED(hr)) { PrintFmt("D3D: PS compile hr=0x%08lx\n", (unsigned long)hr); goto done; }

    hr = ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), NULL, &vs);
    if (FAILED(hr)) { PrintFmt("D3D: CreateVS hr=0x%08lx\n", (unsigned long)hr); goto done; }
    hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(psb), ID3D10Blob_GetBufferSize(psb), NULL, &ps);
    if (FAILED(hr)) { PrintFmt("D3D: CreatePS hr=0x%08lx\n", (unsigned long)hr); goto done; }

    memset(&bd, 0, sizeof(bd));
    bd.ByteWidth = sizeof(verts);
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    init.pSysMem = verts;
    init.SysMemPitch = 0;
    init.SysMemSlicePitch = 0;
    hr = ID3D11Device_CreateBuffer(dev, &bd, &init, &vb);
    if (FAILED(hr)) { PrintFmt("D3D: CreateBuffer hr=0x%08lx\n", (unsigned long)hr); goto done; }

    hr = ID3D11Device_CreateInputLayout(dev, &ied, 1, ID3D10Blob_GetBufferPointer(vsb), ID3D10Blob_GetBufferSize(vsb), &il);
    if (FAILED(hr)) { PrintFmt("D3D: CreateInputLayout hr=0x%08lx\n", (unsigned long)hr); goto done; }

    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    hr = ID3D11Device_CreateRasterizerState(dev, &rd, &rs);
    if (FAILED(hr)) { PrintFmt("D3D: CreateRS hr=0x%08lx\n", (unsigned long)hr); goto done; }

    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, blue);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(ctx, rs);
    ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
    ID3D11DeviceContext_IASetInputLayout(ctx, il);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);

    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &stTex);
    if (FAILED(hr)) { PrintFmt("D3D: CreateTexture2D(staging) hr=0x%08lx\n", (unsigned long)hr); goto done; }

    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)stTex, (ID3D11Resource *)rt);
    hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)stTex, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) { PrintFmt("D3D: Map hr=0x%08lx\n", (unsigned long)hr); goto done; }

    centre = *(const UINT *)((const BYTE *)mapped.pData + 32 * mapped.RowPitch + 32 * 4);
    corner = *(const UINT *)((const BYTE *)mapped.pData + 1 * mapped.RowPitch + 1 * 4);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)stTex, 0);

    PrintFmt("D3D: centre=0x%08x (want 0xff0000ff) corner=0x%08x (want 0xffff0000)\n", centre, corner);
    if (centre == 0xff0000ffu && corner == 0xffff0000u) {
        PrintFmt("RESULT: PASS (Mali-G71 D3D11 hardware triangle ok)\n");
        rc = 0;
    } else {
        PrintFmt("RESULT: FAIL (pixel mismatch)\n");
        rc = 2;
    }

    /* Exercise SwapChain + Present if user32 windowing is available */
    if (rc == 0 && hU32 && pCreateDevSwap) {
        PFN_RegisterClassA pReg = (PFN_RegisterClassA)GetProcAddress(hU32, "RegisterClassA");
        PFN_CreateWindowExA pCreateW = (PFN_CreateWindowExA)GetProcAddress(hU32, "CreateWindowExA");
        PFN_ShowWindow pShow = (PFN_ShowWindow)GetProcAddress(hU32, "ShowWindow");
        PFN_DestroyWindow pDestroy = (PFN_DestroyWindow)GetProcAddress(hU32, "DestroyWindow");
        PFN_PeekMessageA pPeek = (PFN_PeekMessageA)GetProcAddress(hU32, "PeekMessageA");
        PFN_DispatchMessageA pDisp = (PFN_DispatchMessageA)GetProcAddress(hU32, "DispatchMessageA");
        PFN_DefWindowProcA pDef = (PFN_DefWindowProcA)GetProcAddress(hU32, "DefWindowProcA");
        if (pReg && pCreateW && pShow && pDestroy && pDef) {
            WNDCLASSA wc;
            HWND hwnd;
            memset(&wc, 0, sizeof(wc));
            wc.lpfnWndProc = pDef;
            wc.hInstance = GetModuleHandleA(NULL);
            wc.lpszClassName = "mali-winpe-swap";
            pReg(&wc);
            hwnd = pCreateW(0, "mali-winpe-swap", "mali-winpe-swap", WS_OVERLAPPEDWINDOW,
                            0, 0, 160, 160, NULL, NULL, wc.hInstance, NULL);
            if (hwnd) {
                DXGI_SWAP_CHAIN_DESC sd;
                IDXGISwapChain *swap = NULL;
                ID3D11Device *sdev = NULL;
                ID3D11DeviceContext *sctx = NULL;
                D3D_FEATURE_LEVEL sgot = 0;
                pShow(hwnd, SW_SHOWNOACTIVATE);
                memset(&sd, 0, sizeof(sd));
                sd.BufferCount = 1;
                sd.BufferDesc.Width = 64;
                sd.BufferDesc.Height = 64;
                sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sd.OutputWindow = hwnd;
                sd.SampleDesc.Count = 1;
                sd.Windowed = TRUE;
                sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
                hr = pCreateDevSwap((IDXGIAdapter *)pick, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1,
                                    D3D11_SDK_VERSION, &sd, &swap, &sdev, &sgot, &sctx);
                PrintFmt("SWAP: CreateDeviceAndSwapChain hr=0x%08lx\n", (unsigned long)hr);
                if (SUCCEEDED(hr) && swap) {
                    ID3D11Texture2D *back = NULL;
                    ID3D11RenderTargetView *brtv = NULL;
                    if (SUCCEEDED(IDXGISwapChain_GetBuffer(swap, 0, &kIidID3D11Texture2D, (void **)&back)) &&
                        SUCCEEDED(ID3D11Device_CreateRenderTargetView(sdev, (ID3D11Resource *)back, NULL, &brtv))) {
                        for (int f = 0; f < 3; f++) {
                            const float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
                            ID3D11DeviceContext_OMSetRenderTargets(sctx, 1, &brtv, NULL);
                            ID3D11DeviceContext_ClearRenderTargetView(sctx, brtv, green);
                            hr = IDXGISwapChain_Present(swap, 0, 0);
                            if (pPeek && pDisp) {
                                MSG m;
                                while (pPeek(&m, NULL, 0, 0, PM_REMOVE))
                                    pDisp(&m);
                            }
                        }
                        PrintFmt("SWAP: Present(0,0) x3 last_hr=0x%08lx\n", (unsigned long)hr);
                        ID3D11RenderTargetView_Release(brtv);
                    }
                    if (back) ID3D11Texture2D_Release(back);
                    IDXGISwapChain_Release(swap);
                    ID3D11DeviceContext_Release(sctx);
                    ID3D11Device_Release(sdev);
                }
                pDestroy(hwnd);
            }
        }
    }

    if (rc == 0 && !WcsContainsAscii(GetCommandLineW(), "--no-tdr") &&
        TestTdrRecovery(pick, pCreateDev, pCompile) != 0)
        rc = 3;

done:
    if (stTex) ID3D11Texture2D_Release(stTex);
    if (rs) ID3D11RasterizerState_Release(rs);
    if (il) ID3D11InputLayout_Release(il);
    if (vb) ID3D11Buffer_Release(vb);
    if (ps) ID3D11PixelShader_Release(ps);
    if (vs) ID3D11VertexShader_Release(vs);
    if (err) ID3D10Blob_Release(err);
    if (psb) ID3D10Blob_Release(psb);
    if (vsb) ID3D10Blob_Release(vsb);
    if (rtv) ID3D11RenderTargetView_Release(rtv);
    if (rt) ID3D11Texture2D_Release(rt);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (dev) ID3D11Device_Release(dev);
    if (pick) IDXGIAdapter1_Release(pick);
    if (fac) IDXGIFactory1_Release(fac);
    return rc;
}

void mainCRTStartup(void)
{
    int kmt_rc, d3d_rc, kmt_after;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (WcsContainsAscii(GetCommandLineW(), "--sample-desktop"))
        ExitProcess((UINT)CheckEscape(TRUE));
    PrintFmt("=== Exynos 8895 Mali-G71 WDDM WinPE Check ===\n");
    kmt_rc = CheckEscape(FALSE);
    d3d_rc = CheckD3d11AndPresent();
    kmt_after = CheckEscape(FALSE);
    PrintFmt("SUMMARY: kmt_before=%d d3d=%d kmt_after=%d\n", kmt_rc, d3d_rc, kmt_after);
    ExitProcess((UINT)((kmt_rc == 0 && d3d_rc == 0 && kmt_after == 0) ? 0 : 1));
}
