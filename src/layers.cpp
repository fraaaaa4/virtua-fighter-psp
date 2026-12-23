// After MAME's segaic24 (BSD-3-Clause, copyright-holders: Olivier Galibert) as Virtua Fighter Recomp keeps it (MIT):
// which layer shows where. Here a map is an 8-bit texture; each 32 lines of it have 16 of the board's rows of 16
// colours (the skies need no more), so a change of palette costs nothing but the tables.
#include "board.h"
#include "layers.h"
#include <malloc.h>
#include "store.h"
#include <cstdlib>
#include <algorithm>
#ifdef __PSP__
#include <psputils.h>
#endif
using namespace ge;

namespace layers {
namespace {

enum { BANDS = 16, SOLID = 2 };  // (maps 2 and 3 are drawn solid, behind the rest)
uint8_t* tex[4];                 // swizzled: blocks of 16 x 8
uint8_t blank[0x4000];           // a tile with nothing in it
struct band {
    uint8_t row[16];
    bool used[16];
    uint8_t slot[256];
};
band bands[4][BANDS];
alignas(64) uint16_t clut[4][BANDS][256];  // pen 0 is clear, but for the solid maps
struct rect {
    int16_t x0, y0, x1, y1;
};  // of a map, in tiles; or of the screen, in the board's pixels
struct rects {
    int n;
    rect r[400];
};
rects runs[4][2];    // the tiles with something in them, by priority
rects window[2][2];  // where a pair's first and second map show
uint32_t pal_seen;
bool mask_known;

void colours(const model1& m, int l, int b, int s) {
    const unsigned c = bands[l][b].row[s];
    for (int i = 0; i < 16; i++) {
        const uint16_t v = m.m_paletteram16[c * 16 + unsigned(i)];
        uint16_t o = v & 0x7fff;
        if (!(v & 0x8000)) o = uint16_t(o >> 1 & 0x3def);
        clut[l][b][s * 16 + i] = i || l >= SOLID ? uint16_t(o | 0x8000) : uint16_t(0);
    }
}
void side_colours(int b, bool* on);  // the rows of colours the sky's sides use in 32 lines of map 2
int slot_for(const model1& m, int l, int b, unsigned c) {
    band& q = bands[l][b];
    if (q.slot[c] != 0xff) return q.slot[c];
    int s = 0;
    while (s < 16 && q.used[s]) s++;
    if (s == 16) {  // full: which are still on the map?
        bool on[256] = {};
        const uint16_t* e = m.m_tile_ram + l * 0x1000 + b * 256;
        for (int i = 0; i < 256; i++)
            if (l >= SOLID || !blank[e[i] & 0x3fff]) on[e[i] >> 7 & 0xff] = true;
        if (l == 2) side_colours(b, on);
        bool keep[16] = {};
        for (int i = 0; i < 256; i++)
            if (on[i] && q.slot[i] != 0xff) keep[q.slot[i]] = true;
        for (int i = 0; i < 256; i++)
            if (q.slot[i] != 0xff && !keep[q.slot[i]]) q.used[q.slot[i]] = false, q.slot[i] = 0xff;
        for (s = 0; s < 16 && q.used[s]; s++);
        if (s == 16) {  // more than 16 at once (a corner of one sky): the nearest there is
            int best = 1 << 30;
            for (int i = 0; i < 16; i++) {
                int d = 0;
                for (int k = 0; k < 16; k++) {
                    const unsigned x = m.m_paletteram16[c * 16 + unsigned(k)],
                                   y = m.m_paletteram16[q.row[i] * 16u + unsigned(k)];
                    for (int h = 0; h < 15; h += 5) d += abs(int(x >> h & 31) - int(y >> h & 31));
                }
                if (d < best) best = d, s = i;
            }
            return q.slot[c] = uint8_t(s);
        }
    }
    q.used[s] = true, q.row[s] = uint8_t(c), q.slot[c] = uint8_t(s);
    colours(m, l, b, s);
    return s;
}

inline uint32_t four(uint32_t h) { return (h >> 12 & 0xf) | (h & 0xf00) | (h & 0xf0) << 12 | (h & 0xf) << 24; }

void tile(const model1& m, uint8_t* t, int l, int tx, int ty, uint16_t v) {
    const int b = ty >> 2;
    const unsigned code = v & 0x3fff, c = v >> 7 & 0xff;
    uint32_t* d = reinterpret_cast<uint32_t*>(t + (ty * 32 + (tx >> 1)) * 128 + (tx & 1) * 8);
    const uint32_t add =
        l < SOLID && blank[code]
            ? 0
            : uint32_t(slot_for(m, l, b, c)) *
                  0x10101010u;  // (nothing is clear in any colours; where a map is drawn solid it has its own)
    if (blank[code]) {
        for (int y = 0; y < 8; y++, d += 4) d[0] = d[1] = add;
        return;
    }
    const uint16_t* p = m.m_char_ram + code * 16;
    for (int y = 0; y < 8; y++, d += 4, p += 2) d[0] = four(p[0]) | add, d[1] = four(p[1]) | add;
}

void find_runs(const model1& m, int l) {
    for (int k = 0; k < 2; k++) {
        rects& o = runs[l][k];
        o.n = 0;
        int from = 0, prev = 0;  // the rows above whose runs are the same as this one's can grow
        for (int y = 0; y < 64; y++) {
            const uint16_t* e = m.m_tile_ram + l * 0x1000 + y * 64;
            const int row = o.n;
            for (int x = 0; x < 64;) {
                while (x < 64 && (blank[e[x] & 0x3fff] || (e[x] >> 15) != k)) x++;
                if (x == 64) break;
                const int x0 = x;
                int gap = 0, x1 = x;
                for (; x < 64 && gap < 1; x++) {
                    const bool on = !blank[e[x] & 0x3fff] && (e[x] >> 15) == k;
                    if (on)
                        x1 = x + 1, gap = 0;
                    else
                        gap++;
                }
                if (o.n < 400) o.r[o.n++] = {int16_t(x0), int16_t(y), int16_t(x1), int16_t(y + 1)};
            }
            const int n = o.n - row;
            bool same = n && n == prev && (y & 3);
            for (int i = 0; same && i < n; i++)
                same = o.r[row + i].x0 == o.r[from + i].x0 && o.r[row + i].x1 == o.r[from + i].x1;
            if (same) {
                for (int i = 0; i < n; i++) o.r[from + i].y1 = int16_t(y + 1);
                o.n = row;
            } else
                from = row, prev = n;
        }
    }
}

void find_windows(const model1& m) {
    for (int q = 0; q < 2; q++) {
        const uint16_t* w = m.m_tile_ram + (q ? 0x6800 : 0x6000);
        window[q][0].n = window[q][1].n = 0;
        for (int y = 0; y < 384;) {
            int y1 = y + 1;
            while (y1 < 384 && !memcmp(w + y * 4, w + y1 * 4, 8)) y1++;
            for (int x = 0; x < 62;) {
                const auto bit = [&](int c) { return w[y * 4 + (c >> 4)] >> (15 - (c & 15)) & 1; };
                const int b = bit(x), x0 = x;
                while (x < 62 && bit(x) == b) x++;
                rects& o = window[q][b];
                if (o.n < 400) o.r[o.n++] = {int16_t(x0 * 8), int16_t(y), int16_t(x * 8), int16_t(y1)};
            }
            y = y1;
        }
    }
}

// ---- the sky beyond the board's picture. A stage's is a panorama of 256 columns in the program's ROM; the game keeps
// the 64 round the camera in map 2, from row 6 on. Where those are in the panorama says what comes at the sides. (Where
// the panoramas are: Virtua Fighter Recomp, MIT. Addresses only.)
struct panorama {
    uint32_t rom, top;
    int rows;
    uint16_t* e;
    uint32_t hash[256];
    bool once[256];
};
panorama skies[] = {{0x110002c, 0}, {0x11117a8, 0}, {0x1134370, 0}, {0x114c878, 0},
                    {0x11655b4, 0}, {0x116af60, 0}, {0x118a0e8, 0}, {0x11190b8, 0x2e7aa4}};
enum { SKY_MAP = 2, SKY_ROW = 6 };
uint8_t* side_tex[2];
int side_has[2][64];     // left, right: rings of 64 columns too
uint8_t in_sky[0x4000];  // the tiles the panorama is made of
int sky = -1, sky_x, sky_c;
uint32_t sky_seen = ~0u, map_gen[4];
uint32_t column(const uint16_t* e, int step, int rows) {
    uint32_t h = 2166136261u;
    for (int r = 1; r < rows; r++) h = (h ^ e[r * step]) * 16777619u;
    return h;
}  // (its first row the game may write over)
void read_skies(const model1& m) {
    const auto at = [&](uint32_t a) -> const uint8_t* {
        if (a >= 0x1000000 && store::small) return store::bank_page((a - 0x1000000) >> 16) + (a & 0xffff);
        return a >= 0x1000000 ? m.m_rom.banks + (a - 0x1000000) : m.m_rom.romx + (a - 0x200000);
    };
    const auto r32 = [&](uint32_t a) {
        uint32_t v;
        memcpy(&v, at(a), 4);
        return v;
    };
    const auto r16 = [&](uint32_t a) {
        uint16_t v;
        memcpy(&v, at(a), 2);
        return v;
    };
    for (panorama& p : skies) {
        const auto block = [&](uint32_t rec, int b) {
            return (rec & ~0xfffffu) + (r32(rec + 8 + 4 * uint32_t(b)) & 0xfffff);
        };
        p.rows = 0;
        for (int b = 0; b < 8; b++) p.rows = std::max(p.rows, std::min(int(r32(block(p.rom, b) + 4)), 48));
        if (p.rows <= 1) {
            p.rows = 0;
            continue;
        }
        p.e = static_cast<uint16_t*>(calloc(size_t(256 * p.rows), 2));
        if (!p.e) {
            p.rows = 0;
            continue;
        }
        for (int b = 0; b < 8; b++) {
            const uint32_t k = block(p.rom, b);
            const int rows = std::min(int(r32(k + 4)), 48), step = int(r32(k + 8));
            for (int y = 0; y < rows; y++)
                for (int x = 0; x < 32; x++) p.e[y * 256 + b * 32 + x] = r16(k + 12 + 2 * uint32_t(y * step + x));
            if (p.top) {
                const uint32_t t = block(p.top, b);
                if (r32(t + 4) >= 1)
                    for (int x = 0; x < 32; x++) p.e[b * 32 + x] = r16(t + 12 + 2 * uint32_t(x));
            }
        }
        for (int x = 0; x < 256; x++) p.hash[x] = column(p.e + x, 256, p.rows);
        int turn = 256;  // (some go round two or four times)
        for (int t = 32; t < 256; t *= 2) {
            bool same = true;
            for (int x = 0; x < 256 && same; x++) same = p.hash[x] == p.hash[(x + t) & 255];
            if (same) {
                turn = t;
                break;
            }
        }
        for (int x = 0; x < 256; x++) {
            int n = 0;
            for (int y = 0; y < turn; y++) n += p.hash[y] == p.hash[x];
            p.once[x] = n == 1;
        }
    }
}
inline int middle_of(const model1& m) {
    return (((-m.m_tile_ram[0x5000 + SKY_MAP]) & 511) >> 3) + 31;
}  // the map's column in the middle of the screen, 31-94
void find_sky(const model1& m)  // which panorama, and which of its columns (sky_c) is column sky_x of the map
{
    if (sky_seen == map_gen[SKY_MAP]) return;
    sky_seen = map_gen[SKY_MAP];
    const uint16_t* map = m.m_tile_ram + SKY_MAP * 0x1000 + SKY_ROW * 64;
    const int middle = middle_of(m);
    const auto look = [&](int s) {
        const panorama& p = skies[s];
        if (!p.rows) return false;
        for (int i = 0; i < 40; i++) {
            const int x = (middle + (i & 1 ? -(i + 1) / 2 : i / 2)) & 63;
            const uint32_t h = column(map + x, 64, p.rows);
            for (int c = 0; c < 256; c++)
                if (p.hash[c] == h && p.once[c]) {
                    sky = s, sky_x = x, sky_c = c;
                    return true;
                }
        }
        return false;
    };
    const int was = sky;
    if (sky < 0 || !look(sky)) {
        sky = -1;
        for (int s = 0; s < int(sizeof skies / sizeof *skies) && sky < 0; s++) look(s);
    }
    if (sky != was && sky >= 0) {
        memset(in_sky, 0, sizeof in_sky);
        for (int i = 0; i < 256 * skies[sky].rows; i++) in_sky[skies[sky].e[i] & 0x3fff] = 1;
        memset(side_has, 0xff, sizeof side_has);
    }
}
int side_col[2][24], side_n[2];  // the panorama's columns on show
void side_colours(int b, bool* on) {
    if (sky < 0) return;
    const panorama& p = skies[sky];
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < side_n[s]; i++)
            for (int y = std::max(b * 4, int(SKY_ROW)); y < std::min(b * 4 + 4, SKY_ROW + p.rows); y++)
                on[p.e[(y - SKY_ROW) * 256 + side_col[s][i]] >> 7 & 0xff] = true;
        for (int& h : side_has[s]) {
            bool shown = false;
            for (int i = 0; i < side_n[s]; i++) shown |= (h & 255) == side_col[s][i];
            if (!shown) h = -1;
        }  // (the others may lose theirs)
    }
}
void side_columns(const model1& m, int side, int from,
                  int n)  // the map's columns from.. (past its ends), as the panorama has them
{
    const panorama& p = skies[sky];
    const int middle = middle_of(m),
              known = middle + ((sky_x - middle + 32) & 63) -
                      32;  // (the map is a ring: the known column is one of the 64 round the middle)
    bool any = false;
    side_n[side] = std::min(n, 24);
    for (int i = 0; i < side_n[side]; i++) side_col[side][i] = (sky_c + from + i - known) & 255;
    for (int i = 0; i < n; i++) {
        const int x = from + i, c = (sky_c + x - known) & 255, has = sky << 8 | c;
        if (side_has[side][x & 63] == has) continue;
        side_has[side][x & 63] = has, any = true;
        for (int y = 0; y < 64; y++)
            tile(m, side_tex[side], SKY_MAP, x & 63, y,
                 y >= SKY_ROW && y < SKY_ROW + p.rows ? p.e[(y - SKY_ROW) * 256 + c]
                                                      : m.m_tile_ram[SKY_MAP * 0x1000 + y * 64 + (x & 63)]);
    }
#ifdef __PSP__
    if (any) sceKernelDcacheWritebackRange(side_tex[side], 512 * 512);
#endif
    (void)any;
}

struct painter {
    const video::screen& s;
    tvert* v;
    int map = -1, solid = -1;
    int X(int x) const { return int(float(x - 248) * s.ax * 16 + 4096.5f) - 4096; }
    int Y(int y) const { return int(float(y - 192) * s.ay * 16 + 4096.5f) - 4096; }

    void use(int l, bool opaque) {
        if (map != l) {
            const uint32_t a = uint32_t(uintptr_t(l < 4 ? tex[l] : side_tex[l - 4]));  // (4, 5: the sky's sides)
            cmd(TBP, a), cmd(TBW, 512 | (a >> 8 & 0xf0000)), cmd(TFLUSH), map = l;
        }
        if (solid != int(opaque)) cmd(ABE, !opaque), solid = opaque;
    }
    // A part of map l, where the clip lets it be seen. (sx, sy): the map's pixel at the screen's corner
    void paint(int l, bool opaque, const rects& what, const rect& clip, int sx, int sy) {
        if (clip.x0 >= clip.x1 || clip.y0 >= clip.y1) return;
        use(l, opaque);
        for (int b = 0; b < BANDS; b++) {
            tvert* const from = v;
            for (int i = 0; i < what.n; i++) {
                const rect& r = what.r[i];
                if (r.y0 >> 2 != b) continue;
                for (int oy = r.y0 * 8 - sy; oy < clip.y1; oy += 512) {
                    const int y0 = std::max<int>(oy, clip.y0), y1 = std::min<int>(oy + (r.y1 - r.y0) * 8, clip.y1);
                    if (y0 >= y1) continue;
                    // (half a dot in from the ends of the 32 lines: the next one's dots have other colours)
                    const int t0 = (r.y0 * 8 + y0 - oy) * 64, t1 = (r.y0 * 8 + y1 - oy) * 64,
                              v0 = t0 & 2047 ? t0 : t0 + 32, v1 = t1 & 2047 ? t1 : t1 - 32;
                    for (int ox = r.x0 * 8 - sx - 512; ox < clip.x1; ox += 512) {
                        const int x0 = std::max<int>(ox, clip.x0), x1 = std::min<int>(ox + (r.x1 - r.x0) * 8, clip.x1);
                        if (x0 >= x1) continue;
                        const int u = r.x0 * 8 + x0 - ox;
                        v[0] = {uint16_t(u * 64), uint16_t(v0), int16_t(X(x0)), int16_t(Y(y0)), 0};
                        v[1] = {uint16_t((u + x1 - x0) * 64), uint16_t(v1), int16_t(X(x1)), int16_t(Y(y1)), 0};
                        v += 2;
                    }
                }
            }
            if (v == from) continue;
            const uint32_t c = uint32_t(uintptr_t(clut[l < 4 ? l : int(SKY_MAP)][b]));
            cmd(CBP, c), cmd(CBPH, c >> 8 & 0xf0000), cmd(CLOAD, 16);
            vertices(from, V_UV16 | V_XYZ16);
            prim(SPRITES, int(v - from));
        }
    }
};

rects whole;  // all of a map, 32 lines at a time

void layer(const model1& m, painter& p, int n, bool opaque) {
    const uint16_t* t = m.m_tile_ram;
    int l = n >> 1;
    const uint16_t hs = t[0x5000 + l], vs = t[0x5004 + l], ctrl = t[0x5004 + (l & 2)];
    if (vs & 0x8000) return;
    const int ext = p.s.wide && opaque ? 84 : 0;  // (what the wider picture shows at the sides: the sky goes on)
    const auto part = [&](int map, rect c, int sx, int sy) {
        if (c.x0 <= 0) c.x0 = int16_t(-ext);
        if (c.x1 >= 496) c.x1 = int16_t(496 + ext);
        if (ext && map == SKY_MAP && sky >= 0 && side_tex[1]) {
            const int from = sx & 511;  // the map's dot at the screen's left
            // (joined a tile inside: the chip mixes each dot with the next, and the map has no more than the screen's)
            if (c.x0 < 0) {
                rect s = c;
                s.x1 = 8;
                side_columns(m, 0, (from - ext) >> 3, ((from + 8) >> 3) - ((from - ext) >> 3) + 1);
                p.paint(4, true, whole, s, sx & 511, sy & 511);
                c.x0 = 8;
            }
            if (c.x1 > 496) {
                rect s = c;
                s.x0 = 488;
                side_columns(m, 1, (from + 487) >> 3, ((from + 496 + ext) >> 3) - ((from + 487) >> 3) + 1);
                p.paint(5, true, whole, s, sx & 511, sy & 511);
                c.x1 = 488;
            }
        }
        p.paint(map, opaque, opaque ? whole : runs[map][n & 1], c, sx & 511, sy & 511);
    };
    if (ctrl & 0x6000) {  // two maps as one
        if (l & 1) return;
        const int sx = -(hs & 0x1ff), sy = vs & 0x1ff;
        if (((ctrl & 0x6000) >> 13) == 1) {  // one above the other
            const int v = -vs & 0x1ff;
            if (!(-vs & 0x200)) l ^= 1;
            part(l, {0, 0, 496, int16_t(std::min(v, 384))}, sx, sy),
                part(l ^ 1, {0, int16_t(std::min(v, 384)), 496, 384}, sx, sy);
        } else {
            const int h = std::min(hs & 0x1ff, 496);
            if (!(hs & 0x200)) l ^= 1;
            part(l, {0, 0, int16_t(h), 384}, sx, sy), part(l ^ 1, {int16_t(h), 0, 496, 384}, sx, sy);
        }
        return;
    }
    const rects& w = window[l >> 1][l & 1];
    for (int i = 0; i < w.n; i++) part(l, w.r[i], -hs, vs);
}

}  // namespace

void start(model1& m) {
    for (int l = 0; l < 4; l++) {
        tex[l] = static_cast<uint8_t*>(memalign(64, 512 * 512));
        for (band& b : bands[l]) memset(&b, 0, sizeof b), memset(b.slot, 0xff, sizeof b.slot);
    }
    for (uint8_t*& t : side_tex) t = static_cast<uint8_t*>(memalign(64, 512 * 512));
    memset(side_has, 0xff, sizeof side_has);
    read_skies(m);
    for (whole.n = 0; whole.n < BANDS; whole.n++)
        whole.r[whole.n] = {0, int16_t(whole.n * 4), 64, int16_t(whole.n * 4 + 4)};
    m.m_all_dirty = true;
}

void update(model1& m) {
    if (m.m_all_dirty)
        memset(m.m_char_dirty, 1, sizeof m.m_char_dirty), memset(m.m_entry_dirty, 1, sizeof m.m_entry_dirty),
            m.m_chars_dirty = m.m_entries_dirty = m.m_mask_dirty = true, m.m_all_dirty = false;
    if (m.m_pal_gen != pal_seen) {
        pal_seen = m.m_pal_gen;
        for (int l = 0; l < 4; l++)
            for (int b = 0; b < BANDS; b++) {
                for (int s = 0; s < 16; s++)
                    if (bands[l][b].used[s]) colours(m, l, b, s);
            }
    }
    if (m.m_mask_dirty) m.m_mask_dirty = false, find_windows(m);
    if (m.m_chars_dirty) {
        bool sides = false;
        for (int c = 0; c < 0x4000; c += 4)
            if (*reinterpret_cast<uint32_t*>(m.m_char_dirty + c))
                for (int k = c; k < c + 4; k++)
                    if (m.m_char_dirty[k]) {
                        const uint32_t* p = reinterpret_cast<const uint32_t*>(m.m_char_ram + k * 16);
                        uint32_t o = 0;
                        for (int i = 0; i < 8; i++) o |= p[i];
                        blank[k] = !o, sides |= in_sky[k];
                    }
        if (sides) memset(side_has, 0xff, sizeof side_has);
        for (int e = 0; e < 0x4000; e++)
            if (m.m_char_dirty[m.m_tile_ram[e] & 0x3fff]) m.m_entry_dirty[e] = 1;
        memset(m.m_char_dirty, 0, sizeof m.m_char_dirty);
        m.m_entries_dirty = true, m.m_chars_dirty = false;
    }
    if (m.m_entries_dirty) {
        for (int l = 0; l < 4; l++) {
            int y0 = 64, y1 = -1;
            for (int e = l << 12; e < (l + 1) << 12; e += 4)
                if (*reinterpret_cast<uint32_t*>(m.m_entry_dirty + e)) {
                    for (int k = e; k < e + 4; k++)
                        if (m.m_entry_dirty[k]) tile(m, tex[l], l, k & 63, k >> 6 & 63, m.m_tile_ram[k]);
                    *reinterpret_cast<uint32_t*>(m.m_entry_dirty + e) = 0;
                    const int y = e >> 6 & 63;
                    y0 = std::min(y0, y), y1 = std::max(y1, y);
                }
            if (y1 < 0) continue;
            map_gen[l]++;
            find_runs(m, l);
#ifdef __PSP__
            sceKernelDcacheWritebackRange(tex[l] + y0 * 4096, unsigned(y1 + 1 - y0) * 4096);
#endif
        }
        m.m_entries_dirty = false;
    }
    find_sky(m);
#ifdef __PSP__
    sceKernelDcacheWritebackRange(clut, sizeof clut);
#endif
}

tvert* draw(const model1& m, const video::screen& s, tvert* v, bool below) {
    cmd(TME, 1), cmd(TMODE, 1), cmd(TPSM, 5), cmd(TSIZE, 9 | 9 << 8), cmd(TFILTER, 1 | 1 << 8), cmd(TWRAP, 1 << 8),
        cmd(TFUNC, 3 | 1 << 8), cmd(CMODE, 1 | 0xff << 8), cmd(ALPHA, 2 | 3 << 4);
    painter p{s, v};
    if (below)
        layer(m, p, 6, true), layer(m, p, 4, true), layer(m, p, 2, false), layer(m, p, 0, false);
    else
        layer(m, p, 7, false), layer(m, p, 5, false), layer(m, p, 3, false), layer(m, p, 1, false);
    cmd(ABE, 0);
    return p.v;
}

}  // namespace layers
