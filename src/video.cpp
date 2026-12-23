// After Virtua Fighter Recomp (MIT) and MAME's Model 1 video (BSD-3-Clause, copyright-holders: Olivier Galibert): what
// the display list's commands mean, the lighting, which polygons are seen and in what order. Drawn here in the PSP's
// way: the chip turns the models, lights them, hides what is behind (mesh.cpp) and blends the shadows; the few that
// come close to the eye or go far out of the view (the ring's floor), which it cannot cut, are worked out here.
#include "board.h"
#include "video.h"
#include "layers.h"
#include "mesh.h"
#include "ge.h"
#include <cmath>
#include <cstdlib>
#include <malloc.h>
#include "store.h"
#include <algorithm>
#include "transform.h"
#ifdef __PSP__
#include <psputils.h>
#endif

namespace ge {
uint32_t* gl;
}
using namespace ge;

namespace video {

options opt;
counters now;
tvert* (*over)(tvert*);

namespace {

constexpr float CENTRE_X = 248, CENTRE_Y = 192;  // of the board's picture (496 x 384)
constexpr float NEAR_Z = 0.05f;
constexpr int GUARD = 1700 * 16;  // further from the middle than this the chip drops a triangle: cut by us

uint16_t* tgp_ram;  // colours of the models: 40000-9ffff
uint32_t* poly_ram;
size_t poly_ram_words;

// ---- a display list, read as 32-bit words from 16-bit ones
struct reader {
    const uint16_t* p;
    uint32_t i(int a) const { return p[a & 0x7fff] | uint32_t(p[(a + 1) & 0x7fff]) << 16; }
    float f(int a) const { return u2f(i(a)); }
    int s(int a) const { return int16_t(p[a & 0x7fff]); }
};

// Every matrix of a list and the first model drawn with it: what two lists are matched by
struct slot {
    uint32_t first;
    float m[12];
};
struct record {
    int n = 0;
    slot s[200];
    int frame = -100;
};
record recs[2];
int cur_rec;
float between[200][12];
bool has_between[200];

int shown = -1;
uint64_t shown_written = ~0ull;
bool fresh, want_between, have_list;
int last_list_frame = -100;
bool fight;

void index(const reader& l, record& r) {
    r.n = 1, r.s[0].first = 0;
    int o = 0;
    for (int guard = 0; guard < 20000 && o < 0x8000; guard++) {
        switch (l.i(o)) {
        case 0: o += 2; break;
        case 1:
        case 0x41:
            if (!r.s[r.n - 1].first) r.s[r.n - 1].first = l.i(o + 4);
            o += 8;
            break;
        case 2:
            o += 18;
            while (o < 0x8000) {
                const uint32_t t = l.i(o + 2) & 3;
                if (!t) break;
                o += t == 2 ? 12 : 20;
            }
            o += 4;
            break;
        case 3: o += 16; break;
        case 4: o += 6 + int(l.i(o + 4) + 1) * 2; break;
        case 5:
        case 6: o += 6 + int(l.i(o + 4)) * 2; break;
        case 7:
        case 8: o += 4; break;
        case 9:
        case 12: o += 6; break;
        case 10: o += 8; break;
        case 11:
            if (r.n < 200) {
                slot& s = r.s[r.n++];
                s.first = 0;
                for (int k = 0; k < 12; k++) s.m[k] = l.f(o + 2 + 2 * k);
            }
            o += 26;
            break;
        default: return;
        }
    }
}

// The place of every part halfway between two lists. False when the scene was cut.
bool halfway(const record& a, const record& b) {
    static int pair[200];
    std::fill(has_between, has_between + b.n, false);
    std::fill(pair, pair + b.n, -1);
    const auto dist = [&](int i, int j) {
        const float *p = a.s[i].m, *q = b.s[j].m;
        const float x = p[9] - q[9], y = p[10] - q[10], z = p[11] - q[11];
        return x * x + y * y + z * z;
    };
    int i = 1, j = 1;
    while (i < a.n && j < b.n) {
        const uint32_t f = b.s[j].first;
        if (a.s[i].first == f) {
            int ra = 1, rb = 1;  // runs of copies of one model: when one came or went, where the shorter lies nearest
            if (f) {
                while (i + ra < a.n && a.s[i + ra].first == f) ra++;
                while (j + rb < b.n && b.s[j + rb].first == f) rb++;
            }
            const int n = std::min(ra, rb), slack = std::max(ra, rb) - n;
            int best = 0;
            if (slack) {
                float bd = 1e30f;
                for (int o = 0; o <= slack; o++) {
                    float d = 0;
                    for (int k = 0; k < n; k++) d += ra > rb ? dist(i + o + k, j + k) : dist(i + k, j + o + k);
                    if (d < bd) bd = d, best = o;
                }
            }
            for (int k = 0; k < n; k++)
                if (ra > rb)
                    pair[j + k] = i + best + k;
                else
                    pair[j + best + k] = i + k;
            i += ra, j += rb;
            continue;
        }
        int ka = 1, kb = 1;
        while (i + ka < a.n && ka <= 8 && a.s[i + ka].first != f) ka++;
        while (j + kb < b.n && kb <= 8 && b.s[j + kb].first != a.s[i].first) kb++;
        const bool sa = i + ka < a.n && ka <= 8, sb = j + kb < b.n && kb <= 8;
        if (sa && (!sb || ka <= kb))
            i += ka;
        else if (sb)
            j += kb;
        else
            pair[j++] = i++;
    }
    int paired = 0, jumped = 0, missing = 0;
    for (int k = 1; k < b.n; k++) {
        if (!b.s[k].first) continue;
        if (pair[k] < 0) {
            missing++;
            continue;
        }
        const float *p = a.s[pair[k]].m, *q = b.s[k].m;
        float* o = between[k];
        paired++;
        for (int e = 0; e < 12; e++) o[e] = 0.5f * (p[e] + q[e]);
        bool turned = false;
        for (int c = 0; c < 9; c += 3) {
            const float lp = p[c] * p[c] + p[c + 1] * p[c + 1] + p[c + 2] * p[c + 2],
                        lq = q[c] * q[c] + q[c + 1] * q[c + 1] + q[c + 2] * q[c + 2];
            const float dot = p[c] * q[c] + p[c + 1] * q[c + 1] + p[c + 2] * q[c + 2];
            if (lp <= 0 || lq <= 0) continue;
            const float t = dot * fabsf(dot), l = lp * lq;  // (the angle, without its root)
            if (t < 0.593f * l) turned = true;              // over 40 degrees
            if (t < 0.95f * l) {  // over 13: the straight way between is shorter than the turn
                const float lo = o[c] * o[c] + o[c + 1] * o[c + 1] + o[c + 2] * o[c + 2];
                if (lo > 1e-12f) {
                    const float s = 0.5f * (sqrtf(lp) + sqrtf(lq)) / sqrtf(lo);
                    o[c] *= s, o[c + 1] *= s, o[c + 2] *= s;
                }
            }
        }
        const float x = p[9] - q[9], y = p[10] - q[10], z = p[11] - q[11],
                    d = std::max(std::max(fabsf(p[11]), fabsf(q[11])), 1.0f);
        if (turned || x * x + y * y + z * z > 0.09f * d * d) jumped++;
        has_between[k] = true;
    }
    return !(jumped * 2 > paired || missing * 8 > paired);
}

// ---- colours: the palette's 1024 for the models as a texture of 64 x 32, one dot each; its second half for those that
// flash (their channels change places every other field). The light doubles them at most, as the board's table does.
uint16_t* colours;
uint32_t seen_pal, seen_xlat;
int seen_flash = -1;
float gain[3];  // the table's steepness (1: as always; less in a fade)
inline uint16_t colour(uint16_t v, bool turned) {
    unsigned r = v & 31, g = v >> 5 & 31, b = v >> 10 & 31;
    if (turned) {
        const unsigned t = b;
        b = r, r = g, g = t;
    }
    return uint16_t(0x8000 | r | g << 5 | b << 10);
}
void find_colours(const model1& m, int flash) {
    if (m.m_pal_gen == seen_pal && m.m_xlat_gen == seen_xlat && flash == seen_flash) return;
    const bool pal = m.m_pal_gen != seen_pal;
    if (pal)
        for (int i = 0; i < 1024; i++) colours[i] = colour(m.m_paletteram16[0x1000 | i], false);
    if (pal || flash != seen_flash)
        for (int i = 0; i < 1024; i++) colours[1024 + i] = colour(m.m_paletteram16[0x1000 | i], flash);
    if (m.m_xlat_gen != seen_xlat)
        for (int k = 0; k < 3; k++)
            gain[k] = float((m.m_color_xlat[k * 0x2000 | 16 << 8 | 47] & 255) -
                            (m.m_color_xlat[k * 0x2000 | 16 << 8 | 15] & 255)) /
                      128;
    seen_pal = m.m_pal_gen, seen_xlat = m.m_xlat_gen, seen_flash = flash;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(colours, 4096);
#endif
}

// ---- how many polygons a model has: counted once
struct model_len {
    uint32_t at;
    int n;
} lens[1024];
int length_of(const uint32_t* poly, uint32_t at, uint32_t end) {
    model_len& m = lens[(at ^ at >> 10) & 1023];
    if (m.at == at) return m.n;
    int n = 0;
    for (uint32_t a = at; a + 10 <= end && ((poly ? poly[a] : *store::polygons(a, 1)) & 3) && n < 4000; a += 10) n++;
    m.at = at, m.n = n;
    return n;
}

// ---- the picture being made
struct lightmode {
    float d, a, s;
    int p;
} lights[256];
struct viewer {
    float m[12];
    float xc, yc, zoomx, zoomy, viewx, viewy;
    int x1, x2, y1, y2;  // here, in pixels
    float light[3];
    bool spec;
} view;
screen scr;
// ---- what a view shows: models for the chip, and polygons worked out here
struct inst {
    const mesh::model* m;
    const float* mat;
    uint8_t light, eye;
};
enum { MAX_INST = 600, MAX_DIRS = 64 };
inst insts[MAX_INST];
int n_inst;
float mats[MAX_INST][12];
int n_mats;  // (those of the list; the ones between two lists are kept where they are)
float dirs[MAX_DIRS][3];
int n_dirs;
projection eyes[MAX_DIRS];
int n_eyes;
struct flat {
    uint16_t c;
    int16_t x, y, z;
};
flat* f0;
int n_flat, first_flat;  // quads, one after the other
uint8_t*
    flat_kind;  // of each: 0 plain, 1 back, 2 shadow; +4 a cut one (its corners in the high bits, over several places)
constexpr float
    NEAR_DEPTH = 0.3f,
    BACK_BIAS = 0.985f;  // what lies this near is nearest of all; the floor is taken to be a little further than it is
uint32_t back_items[2048], back_items2[2048];
int n_back;  // the floor's, by depth: its pieces lie in one plane, and what lies over what goes by their order
int budget;
int seen_field;
bool new_colours;

uint32_t light_colour(float v)  // a light of `v` (the board's 0-1) for the doubled colours
{
    const auto ch = [&](float g) {
        const int c = int(v * g * 244 + 2.5f);
        return uint32_t(c > 255 ? 255 : c < 0 ? 0 : c);
    };
    return ch(gain[0]) | ch(gain[1]) << 8 | ch(gain[2]) << 16;
}

void project(const projection& p)  // sixteenths of a pixel from the middle; the depth is NEAR_DEPTH / z
{
    constexpr float k = 1.0f / (16 * 2048);
    const float m[16] = {p.fx * k, 0, 0, 0, 0, p.fy * k, 0, 0, p.cx * k, p.cy * k, 0, 1, 0, 0, NEAR_DEPTH, 0};
    cmd(PMS);
    for (float f : m) cmdf(PROJ, f);
}
void flat_view() {
    static const float one[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                       w[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    cmd(PMS);
    for (float f : one) cmdf(PROJ, f);
    cmd(WMS);
    for (float f : w) cmdf(WORLD, f);
}

void sort_back()  // the furthest first: 18 bits of depth, 14 of place
{
    static uint16_t c0[512], c1[512];
    memset(c0, 0, sizeof c0), memset(c1, 0, sizeof c1);
    const uint32_t *const e = back_items + n_back, *const e2 = back_items2 + n_back;
    for (const uint32_t* p = back_items; p < e; p++) c0[*p >> 14 & 511]++, c1[*p >> 23]++;
    unsigned s0 = 0, s1 = 0;
    for (int i = 0; i < 512; i++) {
        const unsigned a = c0[i], b = c1[i];
        c0[i] = uint16_t(s0), c1[i] = uint16_t(s1), s0 += a, s1 += b;
    }
    for (const uint32_t* p = back_items; p < e; p++) back_items2[c0[*p >> 14 & 511]++] = *p;
    for (const uint32_t* p = back_items2; p < e2; p++) back_items[c1[*p >> 23]++] = *p;
}
inline uint32_t back_item(float z, int place) {
    const int32_t k = (int32_t(f2u_raw(z)) - 0x3d800000) >> 9;  // from 1/16 up to 4096, 14 bits for each doubling
    return uint32_t(k < 0 ? 0x3ffff : k > 0x3ffff ? 0 : 0x3ffff - k) << 14 | uint32_t(place);
}

void flush_view()  // everything of a view: the floor, the rest, the shadows
{
    if (!n_inst && n_flat == first_flat) return;
    sort_back();
    cmd(SCISSOR1, uint32_t(view.y1) << 10 | uint32_t(view.x1)),
        cmd(SCISSOR2, uint32_t(view.y2) << 10 | uint32_t(view.x2));
    const uint32_t tx = uint32_t(uintptr_t(colours));
    cmd(TBP, tx), cmd(TBW, 64 | (tx >> 8 & 0xf0000)), cmd(TMODE, 0), cmd(TPSM, 1), cmd(TSIZE, 6 | 5 << 8),
        cmd(TFILTER, 0), cmd(TWRAP, 1 | 1 << 8), cmd(TFUNC, 0x10000), cmd(TFLUSH);
    cmd(ZTE, 1), cmd(ZMSK, 0), cmd(ABE, 0), cmd(ALPHA, 10 | 10 << 4), cmd(SFIX, 0x808080), cmd(DFIX, 0x808080);
    static const uint8_t order[3] = {mesh::BACK, 0, mesh::SHADOW};
    for (const int pass : order) {
        if (pass == mesh::SHADOW) cmd(ABE, 1), cmd(ZMSK, 1), cmd(STE, 1);
        cmdf(ZSCALE, pass == mesh::BACK ? 65535 * BACK_BIAS : 65535);
        if (pass == mesh::BACK) {
            if (!n_back) continue;
            const uint32_t a = uint32_t(uintptr_t(f0));
            flat_view(), cmd(ZTST, 1), cmd(BASE, a >> 8 & 0xf0000), cmd(VTYPE, V_C5650 | V_XYZ16);
            for (int i = 0; i < n_back; i++) {
                const uint32_t n = back_items[i] & 0x3fff, k = flat_kind[n];
                cmd(VADDR, a + n * 32);
                if (k & 4)
                    prim(FAN, int(k >> 4));
                else
                    prim(STRIP, 4);
            }
            cmd(ZTST, 7), n_back = 0;
            continue;
        }
        // ---- the chip's
        int eye = -1, dir = -1, light = -1, lit = -1, both = -1;
        bool any = false;
        for (const inst *i = insts, *e = insts + n_inst; i < e; i++) {
            const mesh::model& m = *i->m;
            if (!(m.kinds >> pass & 1)) continue;
            if (!any) any = true, cmd(VTYPE, V_UV8 | V_N8 | V_XYZ16), cmd(TME, 1);
            if (i->eye != eye) eye = i->eye, project(eyes[eye]);
            if (i->light != dir) {
                dir = i->light;
                const float* d = dirs[dir];
                cmdf(LX, d[0]), cmdf(LX + 1, d[1]), cmdf(LX + 2, d[2]), light = -1;
            }
            const float *t = i->mat, q = m.scale;
            uint32_t* g = gl;
            const auto put = [&](float f) {
                uint32_t u;
                memcpy(&u, &f, 4);
                *g++ = uint32_t(WORLD) << 24 | u >> 8;
            };
            *g++ = uint32_t(WMS) << 24;
            put(t[0] * q), put(t[1] * q), put(t[2] * q), put(t[3] * q), put(t[4] * q), put(t[5] * q), put(t[6] * q),
                put(t[7] * q), put(t[8] * q), put(t[9]), put(t[10]), put(t[11]);
            gl = g;
            for (int k = 0; k < m.parts; k++) {
                const mesh::part& p = m.p[k];
                if ((p.kind & 3) != pass) continue;
                const int l = !(p.kind & mesh::UNLIT), b = (p.kind & mesh::BOTH_SIDES) != 0;
                if (l != lit) {
                    lit = l, cmd(LTE, uint32_t(l));
                    if (!l)
                        cmd(AMC, light_colour(1));
                    else
                        cmd(AMC, 0xffffff);
                }
                if (b != both) both = b, cmd(CULLE, !b);
                if (l && p.light != light) {
                    light = p.light;
                    const lightmode& lm = lights[light];
                    const float *d = dirs[dir], len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    cmd(LAC, light_colour(lm.a)), cmd(LDC, light_colour(lm.d * len));
                }
                const uint32_t a = uint32_t(uintptr_t(p.list));
                cmd(BASE, a >> 8 & 0xf0000), cmd(CALL, a);
            }
        }
        if (any) cmd(LTE, 0), cmd(CULLE, 0), cmd(TME, 0);
        // ---- ours
        bool ours = false;
        for (int n = first_flat; n < n_flat;) {
            const int k = flat_kind[n];
            if ((k & 3) != pass) {
                n += k & 4 ? ((k >> 4) + 3) / 4 : 1;
                continue;
            }
            if (!ours) ours = true, flat_view();
            const uint32_t a = uint32_t(uintptr_t(f0 + n * 4));
            cmd(BASE, a >> 8 & 0xf0000), cmd(VADDR, a), cmd(VTYPE, V_C5650 | V_XYZ16);
            while (n < n_flat && (flat_kind[n] & 3) == pass) {
                const int c = flat_kind[n];
                if (!(c & 4)) {
                    prim(STRIP, 4), n++;
                    continue;
                }
                prim(FAN, c >> 4), n += ((c >> 4) + 3) / 4;
                if (c >> 4 & 3) break;  // (the next one does not follow at once)
            }
        }
    }
    cmd(ABE, 0), cmd(ZTE, 0), cmd(STE, 0), cmdf(ZSCALE, 65535), cmd(AMC, 0xffffff);
    n_inst = 0, first_flat = n_flat;
}

// The floor's pieces meet at corners that are not each other's, and single dots of the sky came through: a quarter of a
// dot more on every side closes them
void grow(flat* v, int n) {
    int cx = 0, cy = 0;
    for (int i = 0; i < n; i++) cx += v[i].x, cy += v[i].y;
    for (int i = 0; i < n; i++) {
        const int x = v[i].x * n - cx, y = v[i].y * n - cy;
        v[i].x = int16_t(v[i].x + ((x > 0) - (x < 0)) * 4), v[i].y = int16_t(v[i].y + ((y > 0) - (y < 0)) * 4);
    }
}

inline int16_t depth_of(float z) {
    const float d = 32767 * NEAR_DEPTH / z;
    return d > 32767 ? 32767 : int16_t(d);
}

// A polygon that comes near the eye or goes far out of the view: cut in the eye's space
struct pt {
    float x, y, z;
};
pt eye(const float* t, const uint32_t* src) {
    const float* p = reinterpret_cast<const float*>(src);
    return {t[0] * p[0] + t[3] * p[1] + t[6] * p[2] + t[9], t[1] * p[0] + t[4] * p[1] + t[7] * p[2] + t[10],
            t[2] * p[0] + t[5] * p[1] + t[8] * p[2] + t[11]};
}
void cut_polygon(const pt* in, uint16_t c, int kind, const projection& pr) {
    pt a[12], b[12];
    int n = 4;
    for (int i = 0; i < 4; i++) a[i] = in[i];
    // the planes: near, and the edges of a view somewhat wider than the screen
    const float ex = 600 * 16, ey = 400 * 16;
    const auto side = [&](int plane, const pt& q) {
        switch (plane) {
        case 0: return q.z - NEAR_Z;
        case 1: return q.x * pr.fx + (pr.cx + ex) * q.z;
        case 2: return (ex - pr.cx) * q.z - q.x * pr.fx;
        case 3: return q.y * pr.fy + (pr.cy + ey) * q.z;
        default: return (ey - pr.cy) * q.z - q.y * pr.fy;
        }
    };
    for (int plane = 0; plane < 5; plane++) {
        int o = 0;
        float d0 = side(plane, a[n - 1]);
        pt p0 = a[n - 1];
        for (int i = 0; i < n; i++) {
            const pt p1 = a[i];
            const float d1 = side(plane, p1);
            if ((d0 < 0) != (d1 < 0)) {
                const float t = d0 / (d0 - d1);
                b[o++] = {p0.x + (p1.x - p0.x) * t, p0.y + (p1.y - p0.y) * t, p0.z + (p1.z - p0.z) * t};
            }
            if (d1 >= 0) b[o++] = p1;
            d0 = d1, p0 = p1;
        }
        n = o;
        if (n < 3) return;
        for (int i = 0; i < n; i++) a[i] = b[i];
    }
    flat* v = f0 + n_flat * 4;
    for (int i = 0; i < n; i++) {
        const float iz = 1 / a[i].z;
        v[i] = {c, int16_t(pr.cx + pr.fx * a[i].x * iz), int16_t(pr.cy + pr.fy * a[i].y * iz), depth_of(a[i].z)};
    }
    flat_kind[n_flat] = uint8_t(n << 4 | 4 | kind);
    if (kind == mesh::BACK) grow(v, n);
    if (kind == mesh::BACK && n_back < 2048) {
        float z = in[0].z;
        for (int i = 1; i < 4; i++) z = std::max(z, in[i].z);
        back_items[n_back++] = back_item(z, n_flat);
    }
    n_flat += (n + 3) / 4, now.clipped++;
}

// A model worked out here, polygon by polygon
void object(uint32_t tex, const uint32_t* poly, uint32_t at, int n, const float* mat, const projection& pr,
            bool only_back) {
    set_transform(mat, view.light, pr);
    const int left = (view.x1 - 240) * 16, right = (view.x2 + 1 - 240) * 16, top = (view.y1 - 136) * 16,
              bottom = (view.y2 + 1 - 136) * 16;
    constexpr int NEAR_BITS = 0x3d4ccccd;  // (NEAR_Z)
    // 0 on the screen; else which sides it is off, 16 behind the eye, 32 further than the chip takes
    const auto out = [&](const spot& q) {
        const int x = q.x, y = q.y, z = int(q.z.u);
        if (__builtin_expect(((x - left) | (right - x) | (y - top) | (bottom - y) | (z - NEAR_BITS)) >= 0, 1)) return 0;
        if (z < NEAR_BITS) return 16;
        return (x < left ? 1 : 0) | (x > right ? 2 : 0) | (y < top ? 4 : 0) | (y > bottom ? 8 : 0) |
               (x < -GUARD || x > GUARD || y < -GUARD || y > GUARD ? 32 : 0);
    };
    enum { AT_ONCE = 128 };
    static struct {
        seen_point first;
        seen_point p[AT_ONCE];
    } seen;
    const uint32_t* r = poly + at + 6;
    {
        static float first[10];  // (the first edge as a record of its own)
        memcpy(first + 4, poly + at, 24);
        transform(first, 1, &seen.first);
    }
    const spot *p0 = &seen.first.p[0], *p1 = &seen.first.p[1];
    int o0 = out(*p0), o1 = out(*p1);
    const uint32_t *p0r = poly + at, *p1r = poly + at + 3;  // where they come from, for the polygons that are cut
    const uint16_t* tp = tgp_ram + (int(tex) - 0x40000);

    for (int done = 0; done < n;) {
        const int k = std::min<int>(AT_ONCE, n - done);
        if (done) {  // (a long model goes on: its last edge is kept)
            static seen_point keep;
            keep.p[0] = *p0, keep.p[1] = *p1;
            seen.first = keep, p0 = &seen.first.p[0], p1 = &seen.first.p[1];
        }
        transform(reinterpret_cast<const float*>(r), k, seen.p);
        done += k;
        if (n_flat + k * 3 >= MAX_FLAT) return;
        for (const seen_point *s = seen.p, *se = seen.p + k; s < se; s++, r += 10) {
            const uint32_t f = r[0];
            tp += f >> 12 & 1;
            const bool tri = (f & 3) == 2;
            const spot *const q0 = &s->p[0], *const q1 = tri ? q0 : &s->p[1];
            const int a0 = out(*q0), a1 = tri ? a0 : out(*q1);
            const unsigned link = f >> 8 & 3;
            if (link && !(o0 & o1 & a0 & a1 & 31) && !(only_back && (f & 0x2c00) != 0x800)) {
                const bool cut = (o0 | o1 | a0 | a1) & 48;
                if (!(f & 0x4000)) {
                    if (!cut) {
                        const int ax = p1->x, ay = p1->y;
                        if (int64_t(p0->x - ax) * (q0->y - ay) - int64_t(q0->x - ax) * (p0->y - ay) < 0)
                            goto next;  // its back (y goes down here)
                    } else {
                        const pt a = eye(mat, p1r), b = eye(mat, p0r), c = eye(mat, r + 4);
                        const float x1 = b.x - a.x, y1 = b.y - a.y, z1 = b.z - a.z, x2 = c.x - a.x, y2 = c.y - a.y,
                                    z2 = c.z - a.z;
                        if (a.x * (y1 * z2 - y2 * z1) + a.y * (z1 * x2 - z2 * x1) + a.z * (x1 * y2 - x2 * y1) > 0)
                            goto next;
                    }
                }
                const unsigned td = *tp;
                unsigned lum = 64;
                if (!(td & 0x400)) {
                    const lightmode& lm = lights[(f >> 17 & 15) | (f >> 15 & 0x80)];
                    const int l = int(64 * (s->dif > 0 ? lm.a + lm.d * s->dif : lm.a)) + 1;
                    lum = l > 64 ? 64 : unsigned(l);
                }
                const uint16_t v = colours[(td & 0x3ff) | ((td & 0xc00) == 0x400 ? 1024 : 0)];
                const auto shade = [&](unsigned x, float g) {
                    const unsigned y = unsigned(float(x * lum) * g) >> 5;
                    return y > 31 ? 31u : y;
                };
                const uint32_t rr = shade(v & 31, gain[0]), gg = shade(v >> 5 & 31, gain[1]),
                               bb = shade(v >> 10 & 31, gain[2]);
                const uint16_t c = uint16_t(rr | gg << 6 | bb << 11);
                const int kind = f & 0x2000 ? mesh::SHADOW : (f >> 10 & 3) == 2 ? mesh::BACK : 0;
                if (cut) {
                    const pt e[4] = {eye(mat, p1r), eye(mat, p0r), eye(mat, r + 4), eye(mat, tri ? r + 4 : r + 7)};
                    cut_polygon(e, c, kind, pr);
                } else {
                    flat* w = f0 + n_flat * 4;
                    const spot* const q[4] = {p1, p0, q1, q0};
                    for (int i = 0; i < 4; i++) w[i] = {c, q[i]->x, q[i]->y, depth_of(q[i]->z.f)};
                    if (kind == mesh::BACK) grow(w, 4);
                    if (kind == mesh::BACK && n_back < 2048)
                        back_items[n_back++] =
                            back_item(std::max(std::max(p1->z.f, p0->z.f), std::max(q0->z.f, q1->z.f)), n_flat);
                    flat_kind[n_flat++] = uint8_t(kind);
                }
                now.quads++;
            }
        next:
            switch (link) {
            case 0:
            case 2: p0 = q0, p1 = q1, o0 = a0, o1 = a1, p0r = r + 4, p1r = tri ? r + 4 : r + 7; break;
            case 1: p1 = q0, o1 = a0, p1r = r + 4; break;
            case 3: p0 = q1, o0 = a1, p0r = tri ? r + 4 : r + 7; break;
            }
        }
    }
}

// A model of the list: to the chip when all of it is in front of the eye and within the chip's reach
void place(const model1& m, uint32_t tex, uint32_t at, uint32_t size, const float* mat) {
    if (tex < 0x3f800 || tex >= 0xa0000 || size >= 0x1000000)
        return;  // (a model's first polygon often steps from one before the start)
    const bool rom = !(at & 0x800000);
    const uint32_t* poly = rom ? m.m_rom.polygons : poly_ram;  // (0: they are on the memory stick)
    const uint32_t end = uint32_t(rom ? m.m_rom.polygon_words : poly_ram_words);
    at &= 0x7fffff;
    if (at + 6 > end) return;
    int n = length_of(poly, at + 6, end);
    if (size && int(size) < n) n = int(size);
    if (!n) return;
    now.polygons += n;
    projection pr;
    pr.cx = 16 * scr.ax * (view.xc + view.viewx - CENTRE_X), pr.fx = 16 * scr.ax * view.zoomx;
    pr.cy = 16 * scr.ay * (view.yc - view.viewy - CENTRE_Y), pr.fy = -16 * scr.ay * view.zoomy;
    const mesh::model* g = rom && n_inst < MAX_INST ? mesh::find(at, n, tex) : nullptr;
    const auto shape = [&] { return poly ? poly : store::polygons(at, uint32_t(6 + n * 10)) - at; };
    if (!g && rom && n_inst < MAX_INST) g = mesh::get(shape(), at, n, tex, tgp_ram + (int(tex) - 0x40000), budget);
    if (g) {
        const float x = mat[0] * g->cx + mat[3] * g->cy + mat[6] * g->cz + mat[9],
                    y = mat[1] * g->cx + mat[4] * g->cy + mat[7] * g->cz + mat[10],
                    z = mat[2] * g->cx + mat[5] * g->cy + mat[8] * g->cz + mat[11];
        float big = 0;
        for (int k = 0; k < 9; k += 3)
            big = std::max(big, mat[k] * mat[k] + mat[k + 1] * mat[k + 1] + mat[k + 2] * mat[k + 2]);
        const float r = g->r * sqrtf(big), zn = z - r;
        if (z + r < NEAR_Z) return;
        if (zn > NEAR_DEPTH) {
            const float iz = 1 / zn, iz1 = 1 / (z + r), sy = -y;  // (y goes down here)
            const float x0 = pr.fx * (x - r), x1 = pr.fx * (x + r), y0 = -pr.fy * (sy - r), y1 = -pr.fy * (sy + r);
            const float xl = pr.cx + x0 * (x0 < 0 ? iz : iz1), xr = pr.cx + x1 * (x1 > 0 ? iz : iz1),
                        yt = pr.cy + y0 * (y0 < 0 ? iz : iz1), yb = pr.cy + y1 * (y1 > 0 ? iz : iz1);
            if (xr < float((view.x1 - 240) * 16) || xl > float((view.x2 - 239) * 16) ||
                yb < float((view.y1 - 136) * 16) || yt > float((view.y2 - 135) * 16))
                return;  // off the screen altogether
            if (xl > -GUARD && xr < GUARD && yt > -GUARD && yb < GUARD) {
                if (!n_dirs || memcmp(dirs[n_dirs - 1], view.light, 12)) {
                    if (n_dirs == MAX_DIRS) n_dirs = 0;
                    memcpy(dirs[n_dirs++], view.light, 12);
                }
                if (!n_eyes || memcmp(&eyes[n_eyes - 1], &pr, sizeof pr)) {
                    if (n_eyes == MAX_DIRS) n_eyes = 0;
                    eyes[n_eyes++] = pr;
                }
                insts[n_inst++] = {g, mat, uint8_t(n_dirs - 1), uint8_t(n_eyes - 1)};
                now.quads += n;
                if (g->kinds & 2) object(tex, shape(), at, n, mat, pr, true);
                return;
            }
        }
    }
    object(tex, shape(), at, n, mat, pr, false);
}

void set_window(int x1, int x2, int y1, int y2)  // in the board's pixels
{
    const bool full = x1 <= 1 && x2 >= 494;
    view.x1 = full ? 0 : std::clamp(int(240 + (x1 - CENTRE_X) * scr.ax), 0, 479),
    view.x2 = full ? 479 : std::clamp(int(240 + (x2 + 1 - CENTRE_X) * scr.ax) - 1, 0, 479);
    view.y1 = std::clamp(int(136 + (y1 - CENTRE_Y) * scr.ay), 0, 271),
    view.y2 = std::clamp(int(136 + (y2 + 1 - CENTRE_Y) * scr.ay + 0.5f) - 1, 0, 271);
    if (y2 >= 382) view.y2 = 271;
    if (y1 <= 1) view.y1 = 0;
}

// The colours and lights a list loads
void loads(const reader& l) {
    int o = 0;
    for (int guard = 0; guard < 20000 && o < 0x8000; guard++) {
        switch (l.i(o)) {
        case 0: o += 2; break;
        case 1:
        case 0x41: o += 8; break;
        case 2:
            o += 18;
            while (o < 0x8000) {
                const uint32_t t = l.i(o + 2) & 3;
                if (!t) break;
                o += t == 2 ? 12 : 20;
            }
            o += 4;
            break;
        case 3: o += 16; break;
        case 4: {
            const uint32_t a = l.i(o + 2) - 0x40000, n = l.i(o + 4) + 1;
            for (uint32_t i = 0; i < n && i < 0x4000; i++)
                if (a + i < 0x60000) {
                    const uint16_t v = uint16_t(l.i(o + 6 + int(2 * i)));
                    if (tgp_ram[a + i] != v) tgp_ram[a + i] = v, new_colours = true;
                }
            o += 6 + int(n) * 2;
            break;
        }
        case 5: {
            const uint32_t a = l.i(o + 2) - 0x800000, n = l.i(o + 4);
            if (a + n <= 0x40000) {  // (the game never does; 1 MB of it, if it comes to it)
                if (!poly_ram) poly_ram = static_cast<uint32_t*>(calloc(0x40000, 4)), poly_ram_words = 0x40000;
                for (uint32_t i = 0; poly_ram && i < n; i++) poly_ram[a + i] = l.i(o + 6 + int(2 * i));
            }
            o += 6 + int(n) * 2;
            break;
        }
        case 6: {
            const uint32_t a = l.i(o + 2), n = l.i(o + 4);
            for (uint32_t i = 0; i < n && a + i < 256; i++) {
                const uint32_t v = l.i(o + 6 + int(2 * i));
                lights[a + i] = {float(v & 255) / 255, float(v >> 8 & 255) / 255, float(v >> 16 & 255) / 255,
                                 int(v >> 24)};
            }
            o += 6 + int(n) * 2;
            break;
        }
        case 7:
        case 8: o += 4; break;
        case 9:
        case 12: o += 6; break;
        case 10: o += 8; break;
        case 11: o += 26; break;
        default: return;
        }
    }
}

void clear_depth()  // and what the shadows have covered, not the picture
{
    static const int16_t __attribute__((aligned(64))) v[16][3] = {
        {0, 0, 0},   {64, 272, 0},  {64, 0, 0},  {128, 272, 0}, {128, 0, 0}, {192, 272, 0}, {192, 0, 0}, {256, 272, 0},
        {256, 0, 0}, {320, 272, 0}, {320, 0, 0}, {384, 272, 0}, {384, 0, 0}, {448, 272, 0}, {448, 0, 0}, {480, 272, 0}};
    cmd(TME, 0), cmd(ABE, 0), cmd(AMC, 0), cmd(AMA, 0), cmd(ZMSK, 0), cmd(CLEAR, 0x601);
    vertices(v, V_XYZ16 | V_THROUGH), prim(SPRITES, 16);
    cmd(CLEAR, 0), cmd(AMC, 0xffffff), cmd(AMA, 0xff);
}

void draw_list(const model1& m, const reader& l, bool mid) {
    static const float one[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    memcpy(view.m, one, sizeof one);
    int o = 0, sl = 0;
    n_mats = n_dirs = n_eyes = 0;
    const float* mat = view.m;
    for (int guard = 0; guard < 20000 && o < 0x8000; guard++) {
        switch (l.i(o)) {
        case 0: o += 2; break;
        case 1:
        case 0x41:
            place(m, l.i(o + 2), l.i(o + 4), l.i(o + 6), mat);
            o += 8;
            break;
        case 2:
            o += 18;
            while (o < 0x8000) {
                const uint32_t t = l.i(o + 2) & 3;
                if (!t) break;
                o += t == 2 ? 12 : 20;
            }
            o += 4;
            break;
        case 3:
            flush_view();
            view.xc = float(l.s(o + 4)), view.yc = float(383 - (l.s(o + 6) - 39));
            set_window(l.s(o + 8), l.s(o + 12), 383 - (l.s(o + 14) - 39), 383 - (l.s(o + 10) - 39));
            o += 16;
            break;
        case 4: o += 6 + int(l.i(o + 4) + 1) * 2; break;
        case 5:
        case 6: o += 6 + int(l.i(o + 4)) * 2; break;
        case 7:
            view.spec = l.i(o + 2) & 1;
            o += 4;
            break;
        case 8: o += 4; break;
        case 9:
            view.zoomx = l.f(o + 2) * 4, view.zoomy = l.f(o + 4) * 4;
            o += 6;
            break;
        case 10: {
            float x = l.f(o + 2), y = l.f(o + 4), z = l.f(o + 6);
            if (!(y > 0)) {
                const float n = sqrtf(x * x + y * y + z * z);
                if (n > 0) x /= n, y /= n, z /= n;
            }
            view.light[0] = x, view.light[1] = y, view.light[2] = z;
            o += 8;
            break;
        }
        case 11:
            sl++;
            if (mid && sl < 200 && has_between[sl])
                mat = between[sl];
            else if (n_mats < MAX_INST) {
                float* t = mats[n_mats++];
                for (int k = 0; k < 12; k++) t[k] = l.f(o + 2 + 2 * k);
                mat = t;
            }
            o += 26;
            break;
        case 12:
            view.viewx = l.f(o + 2), view.viewy = l.f(o + 4);
            o += 6;
            break;
        default: goto end;
        }
    }
end:
    flush_view();
}

}  // namespace

void start(model1& m) {
    tgp_ram = static_cast<uint16_t*>(memalign(64, 0x62000 * 2)), memset(tgp_ram, 0, 0x62000 * 2),
    tgp_ram += 0x800;  // (and room round it)
    colours = static_cast<uint16_t*>(memalign(64, 4096)), memset(colours, 0, 4096);
    flat_kind = static_cast<uint8_t*>(memalign(64, MAX_FLAT + 8));
    mesh::start();
    layers::start(m);
    m.on_vblank = vblank;
}

enum { COLOURS = 0x62000 };
struct memory {
    uint16_t* colours;
    uint32_t* shapes;
};
memory* remember(memory* m) {
    if (!m) {
        m = static_cast<memory*>(calloc(1, sizeof *m));
        if (m) m->colours = static_cast<uint16_t*>(memalign(64, COLOURS * 2));
        if (!m || !m->colours) {
            free(m);
            return nullptr;
        }
    }
    memcpy(m->colours, tgp_ram - 0x800, COLOURS * 2);
    if (poly_ram && !m->shapes) m->shapes = static_cast<uint32_t*>(memalign(64, poly_ram_words * 4));
    if (poly_ram && m->shapes) memcpy(m->shapes, poly_ram, poly_ram_words * 4);
    return m;
}
void recall(const memory& m) {
    if (memcmp(tgp_ram - 0x800, m.colours, COLOURS * 2))
        memcpy(tgp_ram - 0x800, m.colours, COLOURS * 2), new_colours = true;
    if (poly_ram && m.shapes && memcmp(poly_ram, m.shapes, poly_ram_words * 4))
        memcpy(poly_ram, m.shapes, poly_ram_words * 4), new_colours = true;
    shown = -1, shown_written = ~0ull, have_list = want_between = false, recs[0].n = recs[1].n = 0;
}

// At the start of the vertical blank: a new list to show?
void vblank(model1& m) {
    fresh = false;
    have_list = (m.m_listctl[1] & 0x1f) == 0x1f;
    const uint8_t* c = &m.m_ram_b[0x17f0];
    const uint32_t cam = c[0] | c[1] << 8 | c[2] << 16 | uint32_t(c[3]) << 24;
    if (cam) fight = cam == 0x5020f0 && m.m_ram_b[0x1138] != 7;
    want_between = false;
    if (!have_list) {
        recs[cur_rec].n = 0;
        return;
    }
    const int l = m.picture_list();
    if (l == shown && m.m_list_written[l] == shown_written) return;
    shown = l, shown_written = m.m_list_written[l], fresh = true;
    const reader rd{m.m_lists[l]};
    loads(rd);
    const int frame = int(m.m_frame);
    record& before = recs[cur_rec];
    cur_rec ^= 1;
    record& r = recs[cur_rec];
    index(rd, r);
    r.frame = frame;
    now.slots = r.n;
    const int gap = frame - before.frame;
    if (opt.smooth && before.n > 1 && gap == 2) want_between = halfway(before, r), now.cut = !want_between;
}

int build(model1& m, uint32_t* list, uint8_t* verts, int* vert_bytes) {
    seen_field++;
    find_colours(m, seen_field & 1);
    if (new_colours) new_colours = false, mesh::forget();
    budget = 900;  // polygons of new models made ready in one picture
    scr.wide = opt.wide && fight;
    scr.ay = 272.0f / 384, scr.ax = scr.wide ? scr.ay * (4.0f / 3) / (496.0f / 384) : 480.0f / 496;
    now.polygons = now.quads = now.clipped = 0, now.between = want_between;
    gl = list, n_inst = n_flat = first_flat = n_back = 0;

    layers::update(m);
    cmd(SCISSOR1, 0), cmd(SCISSOR2, 271 << 10 | 479);
    tvert* tv = reinterpret_cast<tvert*>(verts);
    tv = layers::draw(m, scr, tv, true);
    f0 = reinterpret_cast<flat*>((uintptr_t(tv) + 63) & ~uintptr_t(63));
    if (have_list && shown >= 0) {
        clear_depth();
        cmd(TME, 0), cmd(ABE, 0);
        set_window(0, 495, 0, 383);
        view.xc = CENTRE_X, view.yc = CENTRE_Y, view.zoomx = view.zoomy = 1, view.viewx = view.viewy = 0;
        draw_list(m, {m.m_lists[shown]}, want_between);
        cmd(SCISSOR1, 0), cmd(SCISSOR2, 271 << 10 | 479);
    }
    flat_view();  // (the last model's place may still be set)
    tv = layers::draw(m, scr, reinterpret_cast<tvert*>((uintptr_t(f0 + n_flat * 4) + 63) & ~uintptr_t(63)), false);
    if (over) tv = over(tv);
    cmd(FINISH), cmd(END);
    *vert_bytes = int(reinterpret_cast<uint8_t*>(tv) - verts);
    return int(gl - list);
}

}  // namespace video
