#include "mesh.h"
#include "ge.h"
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <malloc.h>
#include "store.h"
#include <algorithm>
#ifdef __PSP__
#include <psputils.h>
#include <pspge.h>
#endif

namespace mesh {
int bytes, made;
namespace {
enum { HASH = 2048 };
uint32_t POOL = 5 << 20;
uint8_t* pool;
uint32_t used;
struct link {
    const model* m;
    link* next;
}* table[HASH];
struct vertex {
    uint8_t u, v;
    int8_t nx, ny, nz, pad;
    int16_t x, y, z;
};
}  // namespace

void start() {
    if (store::small) POOL = 7 << 19;
    pool = static_cast<uint8_t*>(memalign(64, POOL));
}

void forget() {
#ifdef __PSP__
    sceGeDrawSync(0);  // (the chip may be reading them)
#endif
    used = 0, bytes = made = 0;
    memset(table, 0, sizeof table);
}

static unsigned slot(uint32_t at, uint32_t tex) {
    const uint32_t key = at * 31 + tex;
    return (key ^ key >> 11) & (HASH - 1);
}
const model* find(uint32_t at, int n, uint32_t tex) {
    for (link* l = table[slot(at, tex)]; l; l = l->next)
        if (l->m->at == at && l->m->tex == tex && l->m->n >= n) return l->m;
    return nullptr;
}
const model* get(const uint32_t* poly, uint32_t at, int n, uint32_t tex, const uint16_t* colour, int& budget) {
    const uint32_t key = at * 31 + tex;
    link*& head = table[slot(at, tex)];
    if (const model* m = find(at, n, tex)) return m;
    if (budget < n) return nullptr;
    if (used + 4096 + uint32_t(n) * 80 > POOL) forget();
    budget -= n + 8;

    const float* pf = reinterpret_cast<const float*>(poly);
    const uint32_t* r = poly + at + 6;
    // ---- its size
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const auto grow = [&](const float* p) {
        for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
    };
    grow(pf + at), grow(pf + at + 3);
    for (int i = 0; i < n; i++) grow(pf + at + 6 + i * 10 + 4), grow(pf + at + 6 + i * 10 + 7);
    float big = 1e-6f, half = 0;
    for (int k = 0; k < 3; k++)
        big = std::max(big, std::max(fabsf(lo[k]), fabsf(hi[k]))), half += (hi[k] - lo[k]) * (hi[k] - lo[k]);
    // ---- which kinds of polygon it has
    static uint16_t kind_of[4096];
    uint16_t seen[32];
    int kinds = 0;
    const uint16_t* c = colour;
    static uint16_t colour_of[4096];
    n = std::min(n, 4095);
    for (int i = 0; i < n; i++) {
        const uint32_t f = r[i * 10];
        c += f >> 12 & 1;
        const uint16_t td = *c;
        colour_of[i] = uint16_t((td & 0x3ff) | ((td & 0xc00) == 0x400 ? 0x400 : 0));
        const unsigned zm = f >> 10 & 3, lm = (f >> 17 & 15) | (f >> 15 & 0x80), un = td & 0x400 ? unsigned(UNLIT) : 0;
        const uint16_t k = uint16_t((f & 0x2000 ? unsigned(SHADOW)
                                     : zm == 2  ? unsigned(BACK)
                                                : 0) |
                                    (f & 0x4000 ? unsigned(BOTH_SIDES) : 0) | un | (un ? 0 : lm << 4));
        int j = 0;
        while (j < kinds && seen[j] != k) j++;
        if (j == kinds) {
            if (kinds < 32)
                seen[kinds++] = k;
            else
                j = 31;
        }
        kind_of[i] = uint16_t(j);
    }
    model* m = reinterpret_cast<model*>(pool + used);
    used += uint32_t(sizeof(model) + sizeof(part) * unsigned(kinds) + sizeof(link) + 15) & ~15u;
    link* l = reinterpret_cast<link*>(pool + used) - 1;  // (at the end of the same piece)
    m->at = at, m->tex = tex, m->key = key, m->n = n, m->scale = big * (32768.0f / 32767), m->kinds = 0;
    m->cx = (lo[0] + hi[0]) * 0.5f, m->cy = (lo[1] + hi[1]) * 0.5f, m->cz = (lo[2] + hi[2]) * 0.5f,
    m->r = sqrtf(half) * 0.5f;
    m->parts = kinds;
    const uint8_t* const from = pool + used;
    const float q = 32767 / big;
    const auto s16 = [&](float v) { return int16_t(v * q + (v < 0 ? -0.5f : 0.5f)); };
    for (int k = 0; k < kinds; k++) {
        vertex *const v0 = reinterpret_cast<vertex*>(pool + used), *v = v0;
        static uint16_t runs[4096];
        int nr = 0;
        unsigned last = 0;
        // Strips: a polygon of the same colour that starts from the last one's far edge goes on, the others start anew
        const float *e0 = pf + at, *e1 = pf + at + 3;  // the edge the next one starts from
        const float *l0 = nullptr, *l1 = nullptr;      // the strip's last two corners
        const auto put = [&](const float* p, const vertex& a) {
            *v = a, v->x = s16(p[0]), v->y = s16(p[1]), v->z = s16(p[2]), v++;
        };
        for (int i = 0; i < n; i++) {
            const uint32_t f = r[i * 10];
            const float *const q0 = pf + at + 6 + i * 10 + 4, *const q1 = (f & 3) == 2 ? q0 : q0 + 3;
            const unsigned link = f >> 8 & 3;
            if (link && kind_of[i] == k) {
                const float* nm = q0 - 3;
                const float len = sqrtf(nm[0] * nm[0] + nm[1] * nm[1] + nm[2] * nm[2]), s = len > 0 ? 127 / len : 0;
                vertex a{};
                a.u = uint8_t((colour_of[i] & 63) * 2 + 1), a.v = uint8_t((colour_of[i] >> 6) * 4 + 2);
                a.nx = int8_t(lrintf(nm[0] * s)), a.ny = int8_t(lrintf(nm[1] * s)), a.nz = int8_t(lrintf(nm[2] * s));
                if (nr && l0 == e1 && l1 == e0 && last == colour_of[i] && runs[nr - 1] < 60)
                    runs[nr - 1] += 2;
                else {
                    put(e1, a), put(e0, a);
                    if (nr < 4095) runs[nr++] = 4;
                }
                put(q1, a), put(q0, a);
                l0 = q1, l1 = q0, last = colour_of[i];
            }
            if (link == 0 || link == 2)
                e0 = q0, e1 = q1;
            else if (link == 1)
                e1 = q0;
            else
                e0 = q1;
        }
        used += uint32_t(uintptr_t(v) - uintptr_t(v0) + 15) & ~15u;
        uint32_t* g = reinterpret_cast<uint32_t*>(pool + used);
        m->p[k].list = g, m->p[k].kind = seen[k] & 15, m->p[k].light = uint16_t(seen[k] >> 4);
        if (nr) m->kinds |= 1u << (seen[k] & 3);
        const uint32_t a = uint32_t(uintptr_t(v0));
        *g++ = uint32_t(ge::BASE) << 24 | (a >> 8 & 0xf0000), *g++ = uint32_t(ge::VADDR) << 24 | (a & 0xffffff);
        for (int i = 0; i < nr; i++) *g++ = uint32_t(ge::PRIM) << 24 | ge::STRIP << 16 | runs[i];
        *g++ = 0x0b000000;  // back
        used = uint32_t(uintptr_t(g) - uintptr_t(pool) + 15) & ~15u;
    }
    l->m = m, l->next = head, head = l;
#ifdef __PSP__
    sceKernelDcacheWritebackRange(from, uint32_t(pool + used - from) + 64);
#endif
    (void)from;
    bytes = int(used), made++;
    return m;
}
}  // namespace mesh
