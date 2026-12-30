// How large the textures of a game's objects may be on this phone. A phone's graphics chip has no S3TC, so a DXT texture
// is unpacked to four times its size, and a mod with thousands of 1024 and 2048 pixel textures (DZB2: 6.7 GB on High)
// is ended by Android for low memory while its map loads. Nothing here calls OpenGL: gles/test/texture_limit.cpp runs it.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <vector>

namespace bf2texture {

// The player's choice (BF2_TEXTURE_LIMIT): nothing or 0 = as the memory allows, "full" = never smaller, else the
// largest side in pixels, and smaller where the memory asks for it.
struct Choice { bool full = false; unsigned side = 0; };
inline Choice choice(const char* text)
{
    Choice c;
    if (!text) return c;
    if (!std::strcmp(text, "full")) { c.full = true; return c; }
    const long side = std::atol(text);
    if (side >= 64 && side <= 16384) c.side = unsigned(side);
    return c;
}

// The memory textures may take: 35 % of the phone's. In the logs of games that took 1.5-2.3 GB, a phone of 8 GB then shrinks
// at most 21 of about 900 textures.
inline std::size_t budget(std::size_t phoneBytes) { return phoneBytes / 100 * 35; }

// The largest side of the next texture, 0 = any, by how much of the budget is taken. The first ones keep their size;
// the fuller it gets, the smaller the next.
inline unsigned side(const Choice& c, std::size_t used, std::size_t budget)
{
    if (c.full) return 0;
    const double taken = budget ? double(used) / double(budget) : 0;
    const unsigned most = taken < 0.40 ? 0 : taken < 0.60 ? 1024 : taken < 0.85 ? 512 : 256;
    return !most ? c.side : !c.side ? most : std::min(most, c.side);
}

// Only what vehicles, weapons, soldiers and buildings wear: the menu's and HUD's letters must stay readable, and the
// engine reads some of a level's own textures back (the ground's colours for the grass).
inline bool ofObject(const char* file)
{
    for (const char* at = file; at && *at; ++at)
        if ((at == file || at[-1] == '/' || at[-1] == '\\') && !strncasecmp(at, "objects", 7) && (at[7] == '/' || at[7] == '\\')) return true;
    return false;
}

// How often both sides are halved until the longer one fits. Neither goes below 8 pixels.
inline unsigned halvings(unsigned width, unsigned height, unsigned side)
{
    unsigned n = 0;
    if (!side) return 0;
    while (std::max(width >> n, height >> n) > side && std::min(width >> (n + 1), height >> (n + 1)) >= 8) ++n;
    return n;
}

// RGBA8 to half its width and height, each new pixel the mean of four. With one-bit alpha the see-through pixels, which
// are black, do not darken the others.
inline void halve(std::vector<unsigned char>& rgba, unsigned& width, unsigned& height, bool oneBitAlpha)
{
    const unsigned w = width / 2, h = height / 2;
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            const unsigned char* const row = rgba.data() + (std::size_t(y) * 2 * width + x * 2) * 4;
            const unsigned char* const from[4] = {row, row + 4, row + std::size_t(width) * 4, row + std::size_t(width) * 4 + 4};
            unsigned sum[4] = {0, 0, 0, 0}, seen = 0;
            for (const unsigned char* p : from) {
                sum[3] += p[3];
                if (oneBitAlpha && p[3] < 128) continue;
                ++seen;
                for (int c = 0; c < 3; ++c) sum[c] += p[c];
            }
            unsigned char* const out = rgba.data() + (std::size_t(y) * w + x) * 4;      // never ahead of what is still read
            for (int c = 0; c < 3; ++c) out[c] = static_cast<unsigned char>(seen ? (sum[c] + seen / 2) / seen : 0);
            out[3] = static_cast<unsigned char>((sum[3] + 2) / 4);
        }
    width = w; height = h;
    rgba.resize(std::size_t(w) * h * 4);
}

// RGBA8 to GL_UNSIGNED_SHORT_5_5_5_1, as the backend keeps DXT1.
inline void packRgb5a1(std::vector<unsigned char>& rgba)
{
    const std::size_t pixels = rgba.size() / 4;
    for (std::size_t i = 0; i < pixels; ++i) {
        const unsigned char* const p = rgba.data() + i * 4;
        const unsigned v = ((p[0] >> 3) << 11) | ((p[1] >> 3) << 6) | ((p[2] >> 3) << 1) | (p[3] >> 7);
        const unsigned short s = static_cast<unsigned short>(v);
        std::memcpy(rgba.data() + i * 2, &s, 2);
    }
    rgba.resize(pixels * 2);
}

} // namespace bf2texture
