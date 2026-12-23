// The pause menu, see menu.h. Letters: strokes of our own (menu_font.h) drawn with a pen as a map of distances from the
// line, so one map gives the letter and its edge. Gold: brushed noise under a light.
#include "menu.h"
#include "menu_font.h"
#include <cmath>
#include <cstring>
#include <algorithm>
#ifdef __PSP__
#include <psputils.h>
#endif
using namespace ge;

namespace menu {
settings set;
bool changed;
namespace {

struct face {
    float sx, sy, slant, pen;
    int w, h, across;
    uint8_t* tex;
    uint8_t adv[128];
    int tw, th;
};
alignas(64) uint8_t small_tex[256 * 64], big_tex[512 * 128], gold[256 * 128];
alignas(64) uint32_t fill_clut[256], edge_clut[256], gold_clut[256];
face text{1.85f, 1.72f, 0.2f, 1.6f, 21, 16, 12, small_tex, {}, 256, 64},
    title{4.6f, 4.1f, 0.2f, 3.7f, 46, 42, 11, big_tex, {}, 512, 128};
constexpr const char* TITLE = "AEINOPSTU";  // the letters of the big words

void make(face& f, const char* only) {
    using namespace menu_font;
    int cell = 0;
    for (const letter& l : letters) {
        const char* const place = only ? strchr(only, l.c) : nullptr;
        if (only && !place) continue;
        const int k = only ? int(place - only) : cell;
        cell++;
        const bool wide = l.c == 'M' || l.c == 'W';
        const float sx = f.sx * (wide ? 1.2f : 1), pad = f.pen + 1;
        const float width = l.c == 'I' ? 0 : 6 * sx;
        f.adv[int(l.c)] = uint8_t(width + 2 * f.pen + f.pen * 0.75f + 0.5f);
        for (int y = 0; y < f.h; y++)
            for (int x = 0; x < f.w; x++) {
                float best = 1e9f;
                for (int s = l.at; s < l.at + l.n; s++)
                    for (int i = strokes[s].at; i + 1 < strokes[s].at + strokes[s].n; i++) {
                        const auto at = [&](int p, float& X, float& Y) {
                            const float px = points[p][0] / 16.0f - (l.c == 'I' ? 3 : 0), py = points[p][1] / 16.0f;
                            Y = py * f.sy + pad, X = px * sx + pad + (7 - py) * f.sy * f.slant;
                        };
                        float ax, ay, bx, by;
                        at(i, ax, ay), at(i + 1, bx, by);
                        const float dx = bx - ax, dy = by - ay, q = dx * dx + dy * dy, px = float(x) + 0.5f - ax,
                                    py = float(y) + 0.5f - ay;
                        const float t = q > 0 ? std::clamp((px * dx + py * dy) / q, 0.0f, 1.0f) : 0, ex = px - t * dx,
                                    ey = py - t * dy;
                        best = std::min(best, ex * ex + ey * ey);
                    }
                f.tex[(k / f.across * f.h + y) * f.tw + k % f.across * f.w + x] =
                    uint8_t(std::clamp(128 + (f.pen - sqrtf(best)) * 32, 0.0f, 255.0f));
            }
    }
}
int place(const face& f, char c) {
    if (&f == &title) {
        const char* p = strchr(TITLE, c);
        return p ? int(p - TITLE) : -1;
    }
    int k = 0;
    for (const menu_font::letter& l : menu_font::letters) {
        if (l.c == c) return k;
        k++;
    }
    return -1;
}

// ---- drawing: the screen's pixels, from its top left
tvert* v;
int16_t X(float x) { return int16_t((x - 240) * 16); }
int16_t Y(float y) { return int16_t((y - 136) * 16); }
void colour(uint32_t rgb, int a = 255) { cmd(AMC, rgb), cmd(AMA, uint32_t(a)); }  // (blue, green, red)
void box(float x0, float y0, float x1, float y1) {
    v[0] = {0, 0, X(x0), Y(y0), 0}, v[1] = {0, 0, X(x1), Y(y1), 0};
    vertices(v, V_UV16 | V_XYZ16), prim(SPRITES, 2), v += 2;
}
void frame(float x0, float y0, float x1, float y1, float t) {
    box(x0, y0, x1, y0 + t), box(x0, y1 - t, x1, y1), box(x0, y0 + t, x0 + t, y1 - t), box(x1 - t, y0 + t, x1, y1 - t);
}
void texture(const uint8_t* t, int w, int h, const uint32_t* clut) {
    const uint32_t a = uint32_t(uintptr_t(t)), c = uint32_t(uintptr_t(clut));
    const auto log = [](int n) {
        int l = 0;
        while (1 << l < n) l++;
        return uint32_t(l);
    };
    cmd(TME, 1), cmd(TMODE, 0), cmd(TPSM, 5), cmd(TSIZE, log(w) | log(h) << 8), cmd(TFILTER, 1 | 1 << 8),
        cmd(TWRAP, 1 | 1 << 8), cmd(TFUNC, 0 | 1 << 8), cmd(CMODE, 3 | 0xff << 8);
    cmd(TBP, a), cmd(TBW, uint32_t(w) | (a >> 8 & 0xf0000)), cmd(CBP, c), cmd(CBPH, c >> 8 & 0xf0000), cmd(CLOAD, 32),
        cmd(TFLUSH);
}
float width(const face& f, const char* s) {
    float w = 0;
    for (; *s; s++) w += *s == ' ' ? f.sx * 4.4f : float(f.adv[int(*s)]);
    return w;
}
void words(const face& f, const char* s, float x, float y, float from = 0,
           float to = 1)  // (from .. to: of the letters' height)
{
    tvert* const first = v;
    const float ku = 32768.0f / float(f.tw), kv = 32768.0f / float(f.th), a = from * float(f.h), b = to * float(f.h);
    for (; *s; s++) {
        if (*s == ' ') {
            x += f.sx * 4.4f;
            continue;
        }
        const int k = place(f, *s);
        if (k < 0) continue;
        const float cu = float(k % f.across * f.w), cv = float(k / f.across * f.h);
        v[0] = {uint16_t(cu * ku), uint16_t((cv + a) * kv), X(x), Y(y + a), 0};
        v[1] = {uint16_t((cu + float(f.w)) * ku), uint16_t((cv + b) * kv), X(x + float(f.w)), Y(y + b), 0};
        v += 2, x += float(f.adv[int(*s)]);
    }
    if (v != first) vertices(first, V_UV16 | V_XYZ16), prim(SPRITES, int(v - first));
}
void big(const char* s, float middle, float y)  // yellow, darker below, with a green edge: the game's READY
{
    const float x = middle - width(title, s) / 2;
    texture(title.tex, title.tw, title.th, edge_clut);
    colour(0x103808), words(title, s, x, y);
    texture(title.tex, title.tw, title.th, fill_clut);
    static const uint32_t tone[6] = {0x90ffff, 0x30f8ff, 0x08ecff, 0x00d8fc, 0x00c0f0, 0x009cdc};
    for (int i = 0; i < 6; i++) colour(tone[i]), words(title, s, x, y, float(i) / 6, float(i + 1) / 6);
}
void line(const char* s, float x, float y)  // black with a light edge: the game's PLAYER SELECT
{
    texture(text.tex, text.tw, text.th, fill_clut);
    colour(0xa8f4ff, 200), words(text, s, x + 1, y + 1);
    colour(0x000000), words(text, s, x, y);
}

int page, at, ticks;
bool restart_ok;
constexpr const char* kMain[4] = {"CONTINUE", "RESTART", "MAIN MENU", "OPTIONS"};
constexpr const char* kOptions[4] = {"CONTROLS", "SCREEN", "MOTION", "BACK"};
const char* value(int row) {
    switch (row) {
    case 0: return set.type ? "TYPE B" : "TYPE A";
    case 1: return set.wide ? "WIDE" : "ORIGINAL";
    case 2: return set.smooth ? "SMOOTH" : "ORIGINAL";
    }
    return nullptr;
}
}  // namespace

void start() {
    make(text, nullptr), make(title, TITLE);
    for (int i = 0; i < 256; i++) {
        const float d = float(i - 128) / 32, in = std::clamp(d + 0.5f, 0.0f, 1.0f),
                    out = std::clamp(d + 0.5f + 2.6f, 0.0f, 1.0f), l = float(i) / 255;
        fill_clut[i] = uint32_t(in * 255) << 24 | 0xffffff, edge_clut[i] = uint32_t(out * 255) << 24 | 0xffffff;
        const auto mix = [&](float a, float b, float c) {
            return uint32_t(l < 0.5f ? a + (b - a) * l * 2 : b + (c - b) * (l * 2 - 1));
        };
        gold_clut[i] = 0xff000000u | mix(34, 88, 186) << 16 | mix(88, 166, 250) << 8 | mix(118, 202, 255);
    }
    uint32_t r = 0x2545f491;
    for (int y = 0; y < 128; y++) {
        float n = 0;
        for (int x = -64; x < 256; x++) {
            r ^= r << 13, r ^= r >> 17, r ^= r << 5;
            n = n * 0.93f + (float(r & 0xffff) / 65535 - 0.5f) * 0.42f;  // (the brush went from left to right)
            if (x < 0) continue;
            const float dx = (float(x) - 120) / 150, dy = (float(y) - 92) / 78,
                        light = 0.93f - 0.52f * (dx * dx + dy * dy);
            gold[y * 256 + x] = uint8_t(std::clamp(light + n * 0.2f, 0.06f, 1.0f) * 255);
        }
    }
#ifdef __PSP__
    for (const auto& [p, n] : {std::pair<void*, unsigned>{small_tex, sizeof small_tex},
                               {big_tex, sizeof big_tex},
                               {gold, sizeof gold},
                               {fill_clut, sizeof fill_clut},
                               {edge_clut, sizeof edge_clut},
                               {gold_clut, sizeof gold_clut}})
        sceKernelDcacheWritebackRange(p, n);
#endif
}

void open(bool can_restart) { page = at = ticks = 0, restart_ok = can_restart; }

choice keys(unsigned k) {
    ticks++;
    const auto there = [](int i) { return page || i != 1 || restart_ok; };
    if (k & DOWN) do
            at = (at + 1) & 3;
        while (!there(at));
    if (k & UP) do
            at = (at + 3) & 3;
        while (!there(at));
    if (k & (UP | DOWN)) ticks = 0;
    if (page) {
        if (k & (LEFT | RIGHT | YES) && at < 3) {
            if (at == 0)
                set.type ^= 1;
            else if (at == 1)
                set.wide = !set.wide;
            else
                set.smooth = !set.smooth;
            changed = true;
        } else if (k & NO || (k & YES && at == 3))
            page = 0, at = 3;
        return NONE;
    }
    if (k & NO) return CONTINUE;
    if (!(k & YES)) return NONE;
    if (at == 3) {
        page = 1, at = 0;
        return NONE;
    }
    return at == 0 ? CONTINUE : at == 1 ? RESTART : MAIN_MENU;
}

tvert* draw(tvert* to) {
    v = to;
    cmd(ZTE, 0), cmd(STE, 0), cmd(LTE, 0), cmd(CULLE, 0), cmd(ABE, 1), cmd(ALPHA, 2 | 3 << 4), cmd(TME, 0);
    colour(0x100400, 120), box(0, 0, 480, 272);
    const float x0 = 64, x1 = 416, y0 = 40, y1 = 250;
    // the plate: a light rim that fades outwards, as round the game's row of faces
    for (int i = 0; i < 4; i++)
        colour(0xc8ffff, 70 + 60 * i),
            box(x0 - 8 + 2 * float(i), y0 - 8 + 2 * float(i), x1 + 8 - 2 * float(i), y1 + 8 - 2 * float(i));
    texture(gold, 256, 128, gold_clut), colour(0xffffff);
    v[0] = {0, 0, X(x0), Y(y0), 0}, v[1] = {32640, 32512, X(x1), Y(y1), 0};
    vertices(v, V_UV16 | V_XYZ16), prim(SPRITES, 2), v += 2;
    big(page ? "OPTIONS" : "PAUSE", 240, 22);
    const bool bright = (ticks & 31) < 20;
    const auto chosen = [&](float y) {
        cmd(TME, 0);
        colour(0x000000, 90), frame(100, y - 5, 382, y + 21, 3);
        colour(bright ? 0x00f0ff : 0x28b8d8), frame(98, y - 7, 380, y + 19, 3);
    };
    for (int i = 0; i < 4; i++) {
        const float y = page ? 74 + 28 * float(i) + (i == 3 ? 58 : 0) : 82 + 40 * float(i);
        if (i == at) chosen(y);
        const char *const name = (page ? kOptions : kMain)[i], *const val = page ? value(i) : nullptr;
        if (!page && i == 1 && !restart_ok) {
            texture(text.tex, text.tw, text.th, fill_clut), colour(0x000000, 80),
                words(text, name, 240 - width(text, name) / 2, y - 2);
            continue;
        }
        if (val)
            line(name, 108, y - 2), line(val, 370 - width(text, val), y - 2);
        else
            line(name, 240 - width(text, name) / 2, y - 2);
    }
    if (page) {  // what the buttons do
        static const char *const does[3] = {"PUNCH", "KICK", "GUARD"}, *const with[2][3] = {{"SQUARE", "CIRCLE", "X"},
                                                                                            {"X", "CIRCLE", "SQUARE"}};
        cmd(TME, 0), colour(0x204868, 150), box(98, 155, 382, 156);
        for (int i = 0; i < 3; i++) {
            const float mid = 128 + 112 * float(i);
            line(does[i], mid - width(text, does[i]) / 2, 162),
                line(with[set.type][i], mid - width(text, with[set.type][i]) / 2, 182);
        }
    }
    cmd(ABE, 0), cmd(TME, 0), cmd(AMC, 0xffffff), cmd(AMA, 0xff);
    return v;
}
}  // namespace menu
