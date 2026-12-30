// gles/TextureLimit.h: which object textures get smaller, and how. No OpenGL, no game files.
#include "../TextureLimit.h"
#include <cstdio>
#include <random>
using namespace bf2texture;
static int checks, failed;
static void check(const char* what, bool ok) { ++checks; if (!ok) ++failed; std::printf("%s%s\n", ok ? "ok      " : "FAILED  ", what); }
constexpr std::size_t MB = std::size_t(1) << 20;

// A map's object textures as they load, with full levels: DXT5 (4 bytes a pixel here). Returns what they take in MB.
static std::size_t load(const Choice& c, std::size_t phoneMB, int textures, unsigned side, bool levels, std::size_t already, unsigned* smallest = nullptr)
{
    const std::size_t most = budget(phoneMB * MB);
    std::size_t used = already * MB;
    unsigned least = side;
    for (int i = 0; i < textures; ++i) {
        const unsigned s = side >> halvings(side, side, bf2texture::side(c, used, most));
        least = std::min(least, s);
        const std::size_t one = std::size_t(s) * s * 4;
        used += levels ? one * 4 / 3 : one;
    }
    if (smallest) *smallest = least;
    return used / MB;
}

int main()
{
    check("no choice, 0 and nonsense: as the memory allows", !choice(nullptr).full && !choice(nullptr).side && !choice("0").side && !choice("x").side && !choice("7").side);
    check("full and a number", choice("full").full && choice("1024").side == 1024 && !choice("1024").full);

    check("object textures: at the start, inside a folder, other slashes and letters",
          ofObject("objects/vehicles/land/a.dds") && ofObject("mods/x/Objects/a.dds") && ofObject("Objects\\a.dds"));
    check("not the menu's, a map's, or names that only contain it",
          !ofObject("menu/hud/texture/a.dds") && !ofObject("levels/gulf/a.dds") && !ofObject("common/myobjects/a.dds") && !ofObject("common/objects.dds")
          && !ofObject("common/objectset/a.dds") && !ofObject("") && !ofObject(nullptr));

    const Choice automatic, full = choice("full"), small = choice("512");
    check("the fuller, the smaller", side(automatic, 0, 1000) == 0 && side(automatic, 399, 1000) == 0 && side(automatic, 401, 1000) == 1024
          && side(automatic, 601, 1000) == 512 && side(automatic, 851, 1000) == 256 && side(automatic, 5000, 1000) == 256);
    check("full size stays so, whatever is taken", side(full, 5000, 1000) == 0);
    check("a chosen size holds from the start, and still shrinks", side(small, 0, 1000) == 512 && side(small, 500, 1000) == 512 && side(small, 900, 1000) == 256);
    check("a phone that does not tell its memory: no limit", side(automatic, 5000, 0) == 0);

    check("halvings", halvings(2048, 2048, 1024) == 1 && halvings(2048, 2048, 256) == 3 && halvings(1024, 1024, 1024) == 0 && halvings(4096, 4096, 0) == 0);
    check("the longer side counts, the shorter one stops at 8", halvings(2048, 512, 512) == 2 && halvings(2048, 16, 256) == 1 && halvings(4096, 8, 256) == 0
          && halvings(2048, 4, 256) == 0);

    // the sizes seen in the crash logs: 8 GB phones with Battlefield 2 on High keep theirs; DZB2's thousands do not fit
    unsigned least = 0;
    const std::size_t normal = load(automatic, 7441, 260, 1024, true, 400, &least);
    check("the game's own on an 8 GB phone stay below 2.6 GB", normal < 2600 && least >= 512);
    const std::size_t big = load(automatic, 11112, 1400, 1024, false, 1500, &least), was = load(full, 11112, 1400, 1024, false, 1500);
    std::printf("        1400 textures of 1024 pixels on a 12 GB phone: %zu MB, were %zu MB\n", big, was);
    check("a mod's thousands on a 12 GB phone stay below the budget and a fifth", was > 6500 && big < budget(11112 * MB) / MB * 6 / 5);
    const std::size_t tiny = load(automatic, 3742, 1400, 1024, false, 500);
    std::printf("        the same on a 4 GB phone: %zu MB\n", tiny);
    check("and on a 4 GB phone below half its memory", tiny < 3742 / 2);

    // the pictures themselves
    std::vector<unsigned char> p(8 * 8 * 4);
    for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 8; ++x) { unsigned char* o = &p[(y * 8 + x) * 4]; o[0] = x < 4 ? 200 : 40; o[1] = y < 4 ? 100 : 20; o[2] = 60; o[3] = 255; }
    unsigned w = 8, h = 8;
    halve(p, w, h, false);
    bool right = w == 4 && h == 4 && p.size() == 64;
    for (unsigned y = 0; right && y < 4; ++y) for (unsigned x = 0; x < 4; ++x) { const unsigned char* o = &p[(y * 4 + x) * 4]; right &= o[0] == (x < 2 ? 200 : 40) && o[1] == (y < 2 ? 100 : 20) && o[2] == 60 && o[3] == 255; }
    check("half the size, the same picture", right);
    p = {200, 100, 50, 255, 0, 0, 0, 0, 200, 100, 50, 255, 0, 0, 0, 0}; w = h = 2;
    std::vector<unsigned char> q = p; unsigned qw = 2, qh = 2;
    halve(p, w, h, true); halve(q, qw, qh, false);
    check("holes do not darken the edge of a one-bit picture", p[0] == 200 && p[1] == 100 && p[2] == 50 && p[3] == 128);
    check("smooth transparency is a plain mean", q[0] == 100 && q[3] == 128);
    p.assign(2 * 2 * 4, 0); w = h = 2; halve(p, w, h, true);
    check("all holes stay a hole", p == std::vector<unsigned char>(4, 0));
    // the mean of many random pictures does not drift, wide and high ones keep their size's shape
    std::mt19937 rng(1); p.resize(256 * 32 * 4); double before = 0, after = 0;
    for (auto& b : p) before += b = static_cast<unsigned char>(rng());
    before /= double(p.size()); w = 256; h = 32; halve(p, w, h, false); halve(p, w, h, false);
    for (auto b : p) after += b;
    after /= double(p.size());
    check("a wide one halved twice", w == 64 && h == 8 && p.size() == 64 * 8 * 4 && after - before < 1 && before - after < 1);
    p = {255, 0, 255, 255, 0, 255, 0, 0}; packRgb5a1(p);
    unsigned short s[2]; std::memcpy(s, p.data(), 4);
    check("packed as the backend keeps DXT1", p.size() == 4 && s[0] == 0xF83F && s[1] == 0x07C0);
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
