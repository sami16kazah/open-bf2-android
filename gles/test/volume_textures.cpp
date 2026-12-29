// Compressed 3D textures through the port's Direct3D 9 device and its OpenGL ES backend: made, filled the way the
// engine's loader does it, and read back from the graphics memory. No game, no game files.
#include <d3d9.h>
#include <SDL3/SDL.h>
#include <GLES3/gl31.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
static int checks, failed;
static void check(const char* what, bool ok) { ++checks; if (!ok) ++failed; std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what); }
static D3DFORMAT four(const char* s) { return D3DFORMAT(unsigned(s[0]) | unsigned(s[1]) << 8 | unsigned(s[2]) << 16 | unsigned(s[3]) << 24); }
// one colour per slice and level, as RGB 5:6:5, and an alpha
static unsigned short colour(unsigned level, unsigned slice) { return (unsigned short)(((slice * 3 + 1) & 31) << 11 | ((level * 9 + 5) & 63) << 5 | ((slice + level) & 31)); }
static unsigned char alpha(unsigned slice) { return (unsigned char)(slice % 2 ? 255 : 0); }

static void volume(IDirect3DDevice9* dev, const char* name, unsigned w, unsigned h, unsigned d, unsigned levels)
{
    char what[200]; const bool dxt1 = !std::strcmp(name, "DXT1"); const unsigned block = dxt1 ? 8 : 16;
    IDirect3DVolumeTexture9* t = nullptr;
    const HRESULT hr = dev->CreateVolumeTexture(w, h, d, levels, 0, four(name), D3DPOOL_MANAGED, &t, nullptr);
    std::snprintf(what, sizeof what, "%s %ux%ux%u, %u levels: created (0x%08X)", name, w, h, d, levels, unsigned(hr)); check(what, SUCCEEDED(hr) && t);
    if (!t) return;
    bool pitches = true;
    for (unsigned l = 0; l < levels; ++l) {
        const unsigned lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1, ld = d >> l ? d >> l : 1, bw = (lw + 3) / 4, bh = (lh + 3) / 4;
        std::vector<unsigned char> file(std::size_t(bw) * bh * ld * block);     // the level as a .dds holds it
        for (unsigned k = 0; k < ld; ++k) for (unsigned b = 0; b < bw * bh; ++b) {
            unsigned char* p = &file[(std::size_t(k) * bw * bh + b) * block];
            if (!dxt1) { p[0] = p[1] = alpha(k); p += 8; }
            const unsigned short c = colour(l, k); p[0] = p[2] = c & 255; p[1] = p[3] = c >> 8;
        }
        D3DLOCKED_BOX box{};
        if (FAILED(t->LockBox(l, &box, nullptr, 0))) { check("LockBox", false); return; }
        pitches &= box.RowPitch == int(bw * block) && box.SlicePitch == int(bw * bh * block);
        // RendDX9/TextureManager.cpp: bpp * whole blocks * depth / 8 bytes in one read
        const int bpp = dxt1 ? 4 : 8; pitches &= std::size_t(bpp * (bw * 4) * (bh * 4) * ld / 8) == file.size();
        std::memcpy(box.pBits, file.data(), file.size());
        if (FAILED(t->UnlockBox(l))) { check("UnlockBox", false); return; }
    }
    check("  the loader's one read fills each level exactly", pitches);
    GLuint found = 0;
    for (GLuint id = 1; id < 200; ++id) {
        if (!glIsTexture(id)) continue;
        while (glGetError()) {}
        glBindTexture(GL_TEXTURE_3D, id); if (glGetError()) continue;
        GLint gw = 0, gd = 0; glGetTexLevelParameteriv(GL_TEXTURE_3D, 0, GL_TEXTURE_WIDTH, &gw); glGetTexLevelParameteriv(GL_TEXTURE_3D, 0, GL_TEXTURE_DEPTH, &gd);
        if (gw == GLint(w) && gd == GLint(d)) found = id;
    }
    check("  in graphics memory", found != 0);
    if (!found) return;
    GLuint fbo; glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    unsigned wrong = 0, pixels = 0;
    for (unsigned l = 0; l < levels; ++l) for (unsigned k = 0; k < (d >> l ? d >> l : 1); ++k) {
        const unsigned lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, found, GLint(l), GLint(k));
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { ++wrong; continue; }
        std::vector<unsigned char> px(std::size_t(lw) * lh * 4); glReadPixels(0, 0, GLsizei(lw), GLsizei(lh), GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        const unsigned c = colour(l, k); const int r = (c >> 11) * 255 / 31, g = (c >> 5 & 63) * 255 / 63, b = (c & 31) * 255 / 31, a = dxt1 ? 255 : alpha(k);
        for (std::size_t i = 0; i < px.size(); i += 4, ++pixels)
            wrong += std::abs(px[i] - r) > 5 || std::abs(px[i + 1] - g) > 5 || std::abs(px[i + 2] - b) > 5 || std::abs(px[i + 3] - a) > 5;
    }
    std::snprintf(what, sizeof what, "  every slice of every level has its colour (%u pixels, %u wrong)", pixels, wrong); check(what, !wrong && pixels);
    glDeleteFramebuffers(1, &fbo);
    check("  no OpenGL error", glGetError() == GL_NO_ERROR);
    t->Release();
}
int main()
{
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
    for (const char* f : {"DXT1", "DXT3", "DXT5"})
        check((std::string("the device says it takes 3D textures in ") + f).c_str(), SUCCEEDED(d3d->CheckDeviceFormat(0, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, 0, D3DRTYPE_VOLUMETEXTURE, four(f))));
    volume(dev, "DXT5", 32, 32, 8, 6);
    volume(dev, "DXT1", 64, 64, 32, 7);
    volume(dev, "DXT5", 256, 256, 16, 1);
    IDirect3DVolumeTexture9* t = nullptr;
    check("a plain 3D texture as before", SUCCEEDED(dev->CreateVolumeTexture(16, 16, 16, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr)) && t);
    if (t) t->Release();
    t = nullptr; check("one of an odd size is still refused", FAILED(dev->CreateVolumeTexture(30, 30, 4, 1, 0, four("DXT5"), D3DPOOL_MANAGED, &t, nullptr)) && !t);
    std::printf("%d checks, %d failed\n", checks, failed); std::fflush(stdout);
    _Exit(failed ? 1 : 0);
}
