// A pretend ASIO driver the shape of a Studio 192: 26 in, 32 out, 24 in 32 bit. Each output comes back on the same input.
// For the build machine only. Never ships.
#include <windows.h>
#include <unknwn.h>
#include "asiosys.h"
#include "asio.h"
#include "iasiodrv.h"
#include <cstdio>
#include <cstring>
#include <vector>

static const CLSID ID = {0x05050505, 0x0505, 0x0505, {5, 5, 5, 5, 5, 5, 5, 5}};
constexpr long INS = 26, OUTS = 32;

struct Fake final : IASIO {
    long refs = 1, size = 64;
    double rate = 48000;
    std::vector<ASIOBufferInfo> bufs;
    std::vector<std::vector<int>> mem;
    ASIOCallbacks cb{};
    HANDLE th = nullptr;
    volatile bool run = false;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** p) override { *p = this; AddRef(); return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { const long r = --refs; if (!r) delete this; return r; }
    ASIOBool init(void*) override { return ASIOTrue; }
    void getDriverName(char* s) override { strcpy_s(s, 32, "Studio 192 pretend"); }
    long getDriverVersion() override { return 1; }
    void getErrorMessage(char* s) override { s[0] = 0; }
    ASIOError getChannels(long* i, long* o) override { *i = INS; *o = OUTS; return ASE_OK; }
    ASIOError getLatencies(long* i, long* o) override { *i = size + 60; *o = size + 80; return ASE_OK; }
    ASIOError getBufferSize(long* lo, long* hi, long* p, long* g) override { *lo = 16; *hi = 1024; *p = 64; *g = -1; return ASE_OK; }
    ASIOError canSampleRate(ASIOSampleRate r) override { return r == 44100 || r == 48000 || r == 96000 ? ASE_OK : ASE_NoClock; }
    ASIOError getSampleRate(ASIOSampleRate* r) override { *r = rate; return ASE_OK; }
    ASIOError setSampleRate(ASIOSampleRate r) override { rate = r; return ASE_OK; }
    ASIOError getClockSources(ASIOClockSource*, long* n) override { *n = 0; return ASE_OK; }
    ASIOError setClockSource(long) override { return ASE_OK; }
    ASIOError getSamplePosition(ASIOSamples*, ASIOTimeStamp*) override { return ASE_SPNotAdvancing; }
    ASIOError getChannelInfo(ASIOChannelInfo* c) override {
        c->type = ASIOSTInt32LSB; c->isActive = ASIOFalse; c->channelGroup = 0;
        sprintf_s(c->name, 32, c->isInput ? "Mic/Line %ld" : "Line Out %ld", c->channel + 1);
        return c->channel < (c->isInput ? INS : OUTS) ? ASE_OK : ASE_InvalidParameter;
    }
    ASIOError createBuffers(ASIOBufferInfo* i, long n, long s, ASIOCallbacks* c) override {
        size = s; cb = *c;
        mem.assign(2 * n, std::vector<int>(s, 0));
        for (long k = 0; k < n; k++) for (int h = 0; h < 2; h++) i[k].buffers[h] = mem[2 * k + h].data();
        bufs.assign(i, i + n);
        return ASE_OK;
    }
    ASIOError disposeBuffers() override { stop(); bufs.clear(); mem.clear(); return ASE_OK; }
    ASIOError controlPanel() override { return ASE_OK; }
    ASIOError future(long, void*) override { return ASE_InvalidParameter; }
    ASIOError outputReady() override { return ASE_NotPresent; }
    static DWORD WINAPI body(void* p) { static_cast<Fake*>(p)->loop(); return 0; }
    ASIOError start() override { run = true; th = CreateThread(nullptr, 0, body, this, 0, nullptr); return ASE_OK; }
    ASIOError stop() override { run = false; if (th) { WaitForSingleObject(th, INFINITE); CloseHandle(th); th = nullptr; } return ASE_OK; }
    void loop() {
        LARGE_INTEGER f, t0, t;
        QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
        for (long long k = 0; run; k++) {
            for (;;) { QueryPerformanceCounter(&t); if (double(t.QuadPart - t0.QuadPart) / double(f.QuadPart) * rate >= double((k + 1) * size) || !run) break; Sleep(1); }
            const int h = k & 1;
            for (auto& in : bufs) if (in.isInput) for (auto& out : bufs) if (!out.isInput && out.channelNum == in.channelNum) memcpy(in.buffers[h], out.buffers[1 - h], size * 4);
            cb.bufferSwitch(h, ASIOTrue);
        }
    }
};
struct Factory : IClassFactory {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** p) override { *p = this; return S_OK; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown*, REFIID, void** p) override { *p = static_cast<IASIO*>(new Fake); return S_OK; }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};
static Factory F;
#pragma comment(linker, "/EXPORT:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/EXPORT:DllCanUnloadNow,PRIVATE")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
STDAPI DllGetClassObject(REFCLSID c, REFIID, void** p) { if (memcmp(&c, &ID, sizeof ID)) return CLASS_E_CLASSNOTAVAILABLE; *p = &F; return S_OK; }
STDAPI DllCanUnloadNow() { return S_FALSE; }
