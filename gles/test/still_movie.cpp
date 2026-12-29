// A movie of one picture (the menu background of many mods) is decoded once, an ordinary one at every step. The engine's own
// Video.cpp, with counting stand-ins for the decoder and the texture.
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include <list>
#include <map>
#include <new>
#include <string>
#include <vector>
#define private public
#include "GeomMisc/MenuRend/Video.cpp"
#undef private

static int failed, decoded, copied, advanced, waits;
static bool late = true;                             // whether the clock says the next picture is due
static void same(const char* what, long got, long want)
{
    if (got != want) ++failed;
    std::printf("%s%s", got == want ? "ok      " : "FAILED  ", what);
    std::printf(got == want ? "\n" : ": %ld, not %ld\n", got, want);
}

struct Surface final : IDirect3DSurface9
{
    unsigned pixels[4] = {};
    int locks = 0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return 1; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9**) override { return 1; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, const void*, DWORD, DWORD) override { return 1; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, void*, DWORD*) override { return 1; }
    HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID) override { return 1; }
    DWORD STDMETHODCALLTYPE SetPriority(DWORD) override { return 0; }
    DWORD STDMETHODCALLTYPE GetPriority() override { return 0; }
    void STDMETHODCALLTYPE PreLoad() override {}
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override { return D3DRESOURCETYPE(); }
    HRESULT STDMETHODCALLTYPE GetContainer(REFIID, void**) override { return 1; }
    HRESULT STDMETHODCALLTYPE GetDesc(D3DSURFACE_DESC*) override { return 1; }
    HRESULT STDMETHODCALLTYPE LockRect(D3DLOCKED_RECT* r, const RECT*, DWORD) override
    { ++locks; r->pBits = pixels; r->Pitch = 8; return 0; }
    HRESULT STDMETHODCALLTYPE UnlockRect() override { return 0; }
};

namespace renddx9abi {
void* engineAlloc(unsigned int size) { return std::malloc(size); }
void engineFree(void* p) { std::free(p); }
void logf(const char*, ...) {}
extern "C" {
HBINK BinkOpen(const char*, unsigned int) { return 0; }
void BinkClose(HBINK) {}
int BinkWait(HBINK) { ++waits; return late ? 0 : 1; }
int BinkDoFrame(HBINK) { ++decoded; return 0; }
void BinkNextFrame(HBINK b) { ++advanced; b->FrameNum = b->FrameNum >= b->Frames ? 1 : b->FrameNum + 1; }
void BinkCopyToBuffer(HBINK, void*, int, unsigned int, unsigned int, unsigned int, unsigned int) { ++copied; }
void BinkGetSummary(HBINK, BINKSUMMARY*) {}
void BinkPause(HBINK, int) {}
int BinkSetSoundSystem(void*, unsigned int) { return 1; }
void* BinkOpenDirectSound(unsigned int) { return 0; }
}
}
namespace dice { namespace hfe {
renddx9abi::HostFileManager* fileManager = nullptr;
namespace dx9rend {
void registerDeviceLostResetListener(void*, int) {}
void unregisterDeviceLostResetListener(void*) {}
void* renderDevice() { return nullptr; }
}
} }
HRESULT WINAPI D3DXCreateTexture(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**) { return 1; }

using namespace dice::hfe::geom;
static void play(unsigned pictures, int steps, int wantDecoded, const char* what)
{
    renddx9abi::BINK movie = {1920, 1280, pictures, 1};
    Surface surface;
    alignas(Video) unsigned char room[sizeof(Video)];
    std::memset(room, 0xA5, sizeof(room));           // the engine's allocator does not clear it either
    Video* video = new (room) Video();
    alignas(VideoTarget) unsigned char target[sizeof(VideoTarget)];
    video->m_target = new (target) VideoTarget();
    video->m_target->m_surface = &surface;
    video->m_hbink = &movie;
    decoded = copied = advanced = waits = 0;

    late = false;
    videoDoFrame(video);
    same("nothing before the clock says so", decoded, 0);
    late = true;
    for (int i = 0; i < steps; ++i) videoDoFrame(video);
    same(what, decoded, wantDecoded);
    same("  copied as often", copied, wantDecoded);
    same("  and advanced", advanced, wantDecoded);
    same("  isDone", videoIsDone(video), movie.FrameNum >= movie.Frames);

    video->onDeviceLost();
    videoDoFrame(video);
    same("  nothing while the device is away", decoded, wantDecoded);
    video->onDeviceReset();                          // the texture is new and empty
    videoDoFrame(video);
    videoDoFrame(video);
    same("  the picture comes back after a reset", decoded, wantDecoded + (pictures == 1 ? 1 : 2));

    video->m_target = 0;
    video->m_hbink = 0;
}

int main()
{
    play(1, 500, 1, "one picture: decoded once in 500 steps");
    play(2, 500, 500, "two pictures: at every step");
    play(3396, 500, 500, "Battlefield 2's menu movie: at every step");
    std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
