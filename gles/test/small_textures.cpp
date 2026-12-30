// Object textures halved while they are unpacked, through the port's Direct3D 9 device and its OpenGL ES backend: made and
// filled as the engine's loader does it, in both pools, and read back from the graphics memory. No game, no game files.
#include <d3d9.h>
#include <SDL3/SDL.h>
#include <GLES3/gl31.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
bool bf2IsObjectTexture(const char* file);
unsigned bf2ObjectTextureHalvings(unsigned width, unsigned height);
void bf2NextTextureStorage(unsigned halvings, bool graphicsOnly);
static int checks, failed;
static void check(const char* what, bool ok) { ++checks; if (!ok) ++failed; std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what); }
static D3DFORMAT four(const char* s) { return D3DFORMAT(unsigned(s[0]) | unsigned(s[1]) << 8 | unsigned(s[2]) << 16 | unsigned(s[3]) << 24); }
// the picture: four fields of one colour each (RGB 5:6:5), so that a halved one has the same colours in the same places
static unsigned short colour(unsigned right, unsigned lower) { static const unsigned short c[4] = {0xF800, 0x07E0, 0x001F, 0xFFE0}; return c[lower * 2 + right]; }

static void picture(IDirect3DDevice9* dev, const char* name, D3DPOOL pool, unsigned w, unsigned h, unsigned levels, unsigned halvings)
{
    const bool dxt1 = !std::strcmp(name, "DXT1"); const unsigned block = dxt1 ? 8 : 16; char what[200];
    const bool halved = halvings && levels == 1; const unsigned gw = halved ? w >> halvings : w, gh = halved ? h >> halvings : h;
    std::snprintf(what, sizeof what, "%s %ux%u, %u level%s, pool %d, halved %u times: made", name, w, h, levels, levels > 1 ? "s" : "", int(pool), halvings);
    std::vector<char> had(1000);
    for (GLuint id = 1; id < 1000; ++id) had[id] = glIsTexture(id);
    IDirect3DTexture9* t = nullptr;
    bf2NextTextureStorage(halvings, true);
    const bool made = SUCCEEDED(dev->CreateTexture(w, h, levels, 0, four(name), pool, &t, nullptr)) && t;
    check(what, made);
    if (!made) return;
    D3DSURFACE_DESC desc{}; t->GetLevelDesc(0, &desc);
    check("  the engine sees the size of the file", desc.Width == w && desc.Height == h);
    bool filled = true;
    for (unsigned l = 0; l < levels; ++l) {
        const unsigned lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1, bw = (lw + 3) / 4, bh = (lh + 3) / 4;
        std::vector<unsigned char> file(std::size_t(bw) * bh * block);
        for (unsigned y = 0; y < bh; ++y) for (unsigned x = 0; x < bw; ++x) {
            unsigned char* p = &file[(std::size_t(y) * bw + x) * block];
            if (!dxt1) { std::memset(p, !std::strcmp(name, "DXT3") ? 255 : 0, 8); p[0] = p[1] = 255; p += 8; }
            const unsigned short c = colour(x * 2 >= bw, y * 2 >= bh); p[0] = c & 255; p[1] = c >> 8;
        }
        D3DLOCKED_RECT r{};
        if (pool == D3DPOOL_DEFAULT) {                      // RendDX9/Texture.cpp: through a surface in the main memory
            IDirect3DTexture9* staging = nullptr; IDirect3DSurface9 *from = nullptr, *to = nullptr;
            filled &= SUCCEEDED(dev->CreateTexture(lw, lh, 1, 0, four(name), D3DPOOL_SYSTEMMEM, &staging, nullptr)) && staging;
            if (!staging) break;
            staging->GetSurfaceLevel(0, &from); t->GetSurfaceLevel(l, &to);
            filled &= SUCCEEDED(from->LockRect(&r, nullptr, 0)); std::memcpy(r.pBits, file.data(), file.size()); from->UnlockRect();
            filled &= SUCCEEDED(dev->UpdateSurface(from, nullptr, to, nullptr));
            from->Release(); to->Release(); staging->Release();
        } else {
            filled &= SUCCEEDED(t->LockRect(l, &r, nullptr, 0)); std::memcpy(r.pBits, file.data(), file.size());
            filled &= SUCCEEDED(t->UnlockRect(l));
        }
    }
    check("  filled", filled);
    GLuint found = 0;
    for (GLuint id = 1; id < 1000; ++id) {
        if (had[id] || !glIsTexture(id)) continue;
        while (glGetError()) {}
        glBindTexture(GL_TEXTURE_2D, id); if (!glGetError()) { GLint x = 0, y = 0; glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &x); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &y);
            if (x == GLint(gw) && y == GLint(gh)) found = id; }
    }
    std::snprintf(what, sizeof what, "  %ux%u in graphics memory", gw, gh); check(what, found != 0);
    if (!found) { t->Release(); return; }
    GLuint fbo; glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    unsigned wrong = 0, pixels = 0;
    for (unsigned l = 0; l < levels; ++l) {
        const unsigned lw = gw >> l ? gw >> l : 1, lh = gh >> l ? gh >> l : 1;
        if (lw < 8 || lh < 8) break;                        // smaller ones have no four fields
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, found, GLint(l));
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { ++wrong; continue; }
        std::vector<unsigned char> px(std::size_t(lw) * lh * 4); glReadPixels(0, 0, GLsizei(lw), GLsizei(lh), GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        for (unsigned y = 0; y < lh; ++y) for (unsigned x = 0; x < lw; ++x, ++pixels) {
            const unsigned c = colour(x * 2 >= lw, y * 2 >= lh); const unsigned char* p = &px[(std::size_t(y) * lw + x) * 4];
            wrong += std::abs(p[0] - int((c >> 11) * 255 / 31)) > 9 || std::abs(p[1] - int((c >> 5 & 63) * 255 / 63)) > 9 || std::abs(p[2] - int((c & 31) * 255 / 31)) > 9 || p[3] < 250;
        }
    }
    std::snprintf(what, sizeof what, "  its four colours are where they were (%u pixels, %u wrong)", pixels, wrong); check(what, pixels && !wrong);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fbo);
    check("  no OpenGL error", glGetError() == GL_NO_ERROR);
    t->Release();
}
int main()
{
    setenv("BF2_TEXTURE_BUDGET_MB", "20", 1); unsetenv("BF2_TEXTURE_LIMIT");
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::printf("SDL: %s\n", SDL_GetError()); return 2; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3); SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_Window* window = SDL_CreateWindow("t", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!window) { std::printf("window: %s\n", SDL_GetError()); return 2; }
    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    D3DPRESENT_PARAMETERS pp{}; pp.BackBufferWidth = pp.BackBufferHeight = 64; pp.BackBufferFormat = D3DFMT_A8R8G8B8; pp.BackBufferCount = 1;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = (HWND)window; pp.Windowed = 1; pp.EnableAutoDepthStencil = 1; pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    IDirect3DDevice9* dev = nullptr;
    const HRESULT hr = d3d->CreateDevice(0, D3DDEVTYPE_HAL, (HWND)window, 0x40, &pp, &dev);
    if (FAILED(hr) || !dev) { std::printf("device: 0x%08X\n", unsigned(hr)); return 2; }
    for (D3DPOOL pool : {D3DPOOL_MANAGED, D3DPOOL_DEFAULT}) {
        picture(dev, "DXT1", pool, 1024, 1024, 1, 1);
        picture(dev, "DXT5", pool, 1024, 512, 1, 2);
        picture(dev, "DXT3", pool, 256, 256, 1, 0);
        picture(dev, "DXT5", pool, 256, 256, 7, 2);         // a file with its own smaller levels is never halved here
    }
    // the request is for one texture only
    bf2NextTextureStorage(1, true);
    IDirect3DTexture9 *a = nullptr, *b = nullptr;
    dev->CreateTexture(64, 64, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &a, nullptr);
    std::vector<char> had(1000); for (GLuint id = 1; id < 1000; ++id) had[id] = glIsTexture(id);
    dev->CreateTexture(128, 128, 1, 0, four("DXT1"), D3DPOOL_MANAGED, &b, nullptr);
    GLint wide = 0; for (GLuint id = 1; id < 1000; ++id) if (!had[id] && glIsTexture(id)) { glBindTexture(GL_TEXTURE_2D, id); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &wide); }
    check("the next texture after it keeps its size", a && b && wide == 128);
    if (a) a->Release(); if (b) b->Release();
    // the limit follows what the device holds: a budget of 20 MB here
    check("object textures by their folder", bf2IsObjectTexture("objects/vehicles/x.dds") && !bf2IsObjectTexture("menu/x.dds"));
    const unsigned first = bf2ObjectTextureHalvings(2048, 2048);
    std::vector<IDirect3DTexture9*> many; unsigned last = first; bool falls = true;
    for (int i = 0; i < 40; ++i) {
        const unsigned n = bf2ObjectTextureHalvings(2048, 2048); falls &= n >= last; last = n;
        bf2NextTextureStorage(n, true); IDirect3DTexture9* t = nullptr;
        if (SUCCEEDED(dev->CreateTexture(1024, 1024, 1, 0, four("DXT5"), D3DPOOL_MANAGED, &t, nullptr)) && t) many.push_back(t);
    }
    check("with more loaded the next get smaller", first == 0 && last == 3 && falls && many.size() == 40);
    for (auto* t : many) t->Release();
    check("and large again when the map's are gone", bf2ObjectTextureHalvings(2048, 2048) == 0);
    std::printf("%d checks, %d failed\n", checks, failed); std::fflush(stdout);
    _Exit(failed ? 1 : 0);
}
