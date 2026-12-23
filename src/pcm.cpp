// After MAME's gew.cpp and multipcm.cpp (BSD-3-Clause, copyright-holders: Miguel Angel Horna): the registers, the
// envelopes' rates, the level and pan curves. Mixed in pieces of 32 samples straight at 44100, gains gliding across
// each.
#include "pcm.h"
#include "store.h"
#include <cmath>
#include <cstring>
#include <algorithm>

namespace {
constexpr float CHIP_RATE = 10000000.0f / 224, OUT_RATE = 44100,
                K = CHIP_RATE / OUT_RATE;  // chip samples in one of ours
enum { PIECE = 32 };
const float BASE_TIMES[64] = {
    0,        0,        0,        0,        6222.95f, 4978.37f, 4148.66f, 3556.01f, 3111.47f, 2489.21f, 2074.33f,
    1778.00f, 1555.74f, 1244.63f, 1037.19f, 889.02f,  777.87f,  622.31f,  518.59f,  444.54f,  388.93f,  311.16f,
    259.32f,  222.27f,  194.47f,  155.60f,  129.66f,  111.16f,  97.23f,   77.82f,   64.85f,   55.60f,   48.62f,
    38.91f,   32.43f,   27.80f,   24.31f,   19.46f,   16.24f,   13.92f,   12.15f,   9.75f,    8.12f,    6.98f,
    6.08f,    4.90f,    4.08f,    3.49f,    3.04f,    2.49f,    2.13f,    1.90f,    1.72f,    1.41f,    1.18f,
    1.04f,    0.91f,    0.73f,    0.59f,    0.50f,    0.45f,    0.45f,    0.45f,    0.45f};
const float LFO_FREQ[8] = {0.168f, 2.019f, 3.196f, 4.206f, 5.215f, 5.888f, 6.224f, 7.066f};
const float PHASE_LIMIT[8] = {0, 3.378f, 5.065f, 6.750f, 10.114f, 20.170f, 40.180f, 79.307f},
            AMP_LIMIT[8] = {0, 0.4f, 0.8f, 1.5f, 3, 6, 12, 24};
int attack_step[64], decay_step[64];                    // a piece's worth
uint16_t level[128], pan_l[16], pan_r[16], expo[1024];  // 12 bits
bool made;

void tables() {
    made = true;
    for (int i = 4; i < 64; i++) {
        attack_step[i] =
            int(float(0x400 << 16) / (BASE_TIMES[i] * 44.1f) * K);  // (one sample's: the attack is a curve)
        decay_step[i] = int(float(0x400 << 16) / (BASE_TIMES[i] * 14.32833f * 44.1f) * K * PIECE);
    }
    attack_step[63] = 0x400 << 16;
    for (int i = 0; i < 128; i++) level[i] = uint16_t(powf(10, float(i) * (-24.0f / 64) / 20) / 4 * 4096);
    for (int p = 0; p < 16; p++) {
        float l = 1, r = 1;
        if (p == 8)
            l = r = 0;
        else if (p > 8) {
            const int q = 16 - p;
            r = (q & 7) == 7 ? 0 : powf(10, float(q) * -3 / 20);
        } else if (p)
            l = p == 7 ? 0 : powf(10, float(p) * -3 / 20);
        pan_l[p] = uint16_t(l * 4096), pan_r[p] = uint16_t(r * 4096);
    }
    for (int i = 0; i < 1024; i++) expo[i] = uint16_t(powf(10, -(96 - 96 * float(i) / 1024) / 20) * 4096);
}
}  // namespace

void pcm_chip::start(const uint8_t* r) {
    if (!made) tables();
    rom = r;
    memset(v, 0, sizeof v);
    reset();
}
void pcm_chip::reset() {
    for (voice& x : v) x.playing = false;
    bank = 0;
}

void pcm_chip::rates(voice& x) {
    const int oct = x.octave & 8 ? x.octave - 16 : x.octave,
              rate = x.krs != 15 ? (oct + x.krs) * 2 + (x.pitch >> 9 & 1) : 0;
    const auto get = [&](const int* t, int val) {
        return val == 0 ? 0 : val == 15 ? t[63] : t[std::clamp(4 * val + rate, 0, 63)];
    };
    x.attack = get(attack_step, x.ar), x.decay1 = get(decay_step, x.d1r), x.decay2 = get(decay_step, x.d2r),
    x.release = get(decay_step, x.rr);
    x.decay_level = 15 - x.dl;
}

void pcm_chip::retrigger(voice& x) {
    x.offset = 0, x.tl = x.tl_to << 12;
    rates(x);
    x.state = 0, x.vol = (0x3ff - 0x2a0) << 16, x.gl = x.gr = 0;
}

void pcm_chip::write_slot(voice& x, int r, uint8_t d) {
    x.regs[r] = d;
    switch (r) {
    case 0: x.pan = d >> 4; break;
    case 1: {
        const uint32_t a = (x.regs[1] | uint32_t(x.regs[2] & 1) << 8) * 12;
        const uint32_t s = uint32_t(byte(a)) << 16 | uint32_t(byte(a + 1)) << 8 | byte(a + 2);
        x.format = uint8_t(s >> 20 & 0xfe), x.start = s & 0x3fffff;
        x.loop = uint32_t(byte(a + 3)) << 8 | byte(a + 4), x.end = 0x10000 - (uint32_t(byte(a + 5)) << 8 | byte(a + 6));
        x.regs[7] = byte(a + 8), x.regs[8] = byte(a + 9), x.regs[9] = byte(a + 10);
        x.ar = x.regs[7] >> 4, x.d1r = x.regs[7] & 15, x.dl = x.regs[8] >> 4, x.d2r = x.regs[8] & 15,
        x.krs = x.regs[9] >> 4, x.rr = x.regs[9] & 15;
        write_slot(x, 6, byte(a + 7)), write_slot(x, 10, byte(a + 11) & 15);
        if (x.playing) retrigger(x);
        break;
    }
    case 2:
    case 3: {
        x.octave = x.regs[3] >> 4, x.pitch = (x.regs[3] & 15) << 6 | x.regs[2] >> 2;
        const int oct = (x.octave - 1) & 15;
        const float f = (1024.0f + float(x.pitch)) / 1024 * 4096 * K;
        x.step = uint32_t(oct & 8 ? f / float(1 << (16 - oct)) : f * float(1 << oct));
        break;
    }
    case 4:
        if (d & 0x80)
            x.playing = true, retrigger(x);
        else if (x.playing) {
            if (x.rr != 15)
                x.state = 3;
            else
                x.playing = false;
        }
        break;
    case 5:
        x.tl_to = d >> 1 & 0x7f;
        if (d & 1)
            x.tl = x.tl_to << 12;
        else
            x.tl_step = int((x.tl >> 12) > x.tl_to ? -(128 * 4096.0f) / (78.2f * 44.1f) * K
                                                   : (128 * 4096.0f) / (78.2f * 2 * 44.1f) * K);
        break;
    case 6:
    case 10: x.lfo_f = x.regs[6] >> 3 & 7, x.vibrato = x.regs[6] & 7, x.tremolo = x.regs[10] & 7; break;
    case 7:
    case 8:
    case 9:
        x.ar = x.regs[7] >> 4, x.d1r = x.regs[7] & 15, x.dl = x.regs[8] >> 4, x.d2r = x.regs[8] & 15,
        x.krs = x.regs[9] >> 4, x.rr = x.regs[9] & 15;
        rates(x);
        break;
    }
}

void pcm_chip::write(int o, uint8_t d) {
    if (o == 0) {
        if (reg < 11 && cur >= 0) write_slot(v[cur], reg, d);
    } else if (o == 1)
        d &= 31, cur = (d & 7) == 7 ? -1 : (d >> 3) * 7 + (d & 7);
    else if (o == 2)
        reg = d;
}

void pcm_chip::mix(int32_t* out, int total) {
    alignas(64) static int32_t middle[64];  // the voices that are as loud on both sides: most
    bool any_middle = false;
    memset(middle, 0, sizeof middle);
    for (voice& x : v) {
        if (!x.playing) continue;
        const uint32_t a = x.start;
        const uint32_t from = a < 0x100000 ? a : uint32_t(bank) * 0x100000 + (a & 0xfffff);
        const uint8_t* base = rom + from;
        int32_t* o = out;
        for (int done = 0; done < total && x.playing; done += PIECE, o += 2 * PIECE) {
            // With little memory: is what this piece plays here? If not the voice waits, a few ms at a sample's
            // beginning. Later it does not come to that: what follows is asked for well before.
            const auto bytes = [&](uint32_t i) { return x.format & 4 ? (i >> 1) * 3 : i; };
            if (store::small) {
                const uint32_t i = x.offset >> 12, k = ((x.step * PIECE) >> 12) * 5 / 4 + 4, lo = i ? i - 1 : 0,
                               hi = std::min(i + k, x.end + 1);
                bool here = store::samples_here(number, from + bytes(lo), bytes(hi) - bytes(lo) + 3);
                if (i + k >= x.end && x.loop < x.end)
                    here &= store::samples_here(number, from + bytes(x.loop ? x.loop - 1 : 0), bytes(k) + 6);
                if (!here) break;
                if (i + 4096 < x.end) store::samples_here(number, from + bytes(i + 4096), 1);
            }
            // ---- the envelope and the level at the end of the piece
            switch (x.state) {
            case 0:
                for (int i = 0; i < PIECE; i++) x.vol += int((int64_t((0x817 << 15) - x.vol) * x.attack) >> 24);
                if (x.vol >= 0x3ff << 16) x.vol = 0x3ff << 16, x.state = x.decay1 >= (0x400 << 16) ? 2 : 1;
                break;
            case 1:
                x.vol = std::max(x.vol - x.decay1, 0);
                if (x.vol >> 22 <= x.decay_level) x.state = 2;
                break;
            case 2: x.vol = std::max(x.vol - x.decay2, 0); break;
            case 3:
                x.vol -= x.release;
                if (x.vol <= 0) x.vol = 0, x.playing = false;
                break;
            }
            if (x.tl >> 12 != x.tl_to) {
                const int to = x.tl_to << 12, n = x.tl + x.tl_step * PIECE;
                x.tl = x.tl_step < 0 ? std::max(n, to) : std::min(n, to);
            }
            uint32_t step = x.step;
            int g = expo[x.vol >> 16] * level[x.tl >> 12] >> 8;  // 12 + 12 - 8 = 16 bits of 1/4 (the curve's top)
            if (x.vibrato | x.tremolo) {
                x.lfo_phase += uint32_t(LFO_FREQ[x.lfo_f] * 65536 * (PIECE / OUT_RATE));
                const int p = int(x.lfo_phase >> 8 & 255);
                if (x.vibrato) {
                    const float t = float(p < 64    ? p * 2
                                          : p < 128 ? 255 - p * 2
                                          : p < 192 ? 256 - p * 2
                                                    : p * 2 - 511) /
                                    128;
                    step = uint32_t(float(step) * (1 + t * PHASE_LIMIT[x.vibrato] * (0.69314718f / 1200)));
                }
                if (x.tremolo) {
                    const float t =
                        float(p < 128 ? 255 - p * 2 : p * 2 - 256) / 256 * AMP_LIMIT[x.tremolo] * (2.302585f / 20);
                    g = int(float(g) * (1 - t + t * t * 0.5f - t * t * t * (1.0f / 6)));
                }
            }
            const int gl1 = g * pan_l[x.pan] >> 12, gr1 = g * pan_r[x.pan] >> 12;
            int gl = x.gl, gr = x.gr;
            const int dl = (gl1 - gl) / PIECE, dr = (gr1 - gr) / PIECE;
            x.gl = gl1, x.gr = gr1;
            const uint32_t end = x.end << 12;
            uint32_t off = x.offset;
            if (gl < 8 && gr < 8 && gl1 < 8 && gr1 < 8) {  // as good as silent (66 dB down): it only moves on
                off += step * PIECE;
                if (off >= end) {
                    const uint32_t len = (x.end - x.loop) << 12;
                    off = len && x.loop < x.end ? off - ((off - end) / len + 1) * len : 0;
                }
                x.offset = off;
                continue;
            }
            int32_t* q = o;
            int left = PIECE;
            const bool mono = gl == gr && dl == dr && !(x.format & 4);
            if (mono) any_middle = true, q = middle + done;
            while (left) {
                if (off >= end) {
                    off -= (x.end - x.loop) << 12;
                    if (off >= end) off = x.loop << 12;
                    if (off >= end) {
                        x.playing = false;
                        break;
                    }
                }
                int n = step ? int(std::min<uint32_t>((end - off + step - 1) / step, uint32_t(left))) : left;
                left -= n;
                if (store::small) {
                    const uint32_t i = off >> 12, lo = i ? (i - 1) & ~1u : 0,
                                   hi = ((off + uint32_t(n) * step) >> 12) + 2;
                    base = store::samples(number, from + bytes(lo), bytes(hi) - bytes(lo) + 3) - bytes(lo);
                }
                if (mono) {
                    const int8_t* const b = reinterpret_cast<const int8_t*>(base) - 1;
                    for (; n > 0 && off < 4096; n--, q++, off += step, gl += dl)
                        *q += (b[1] * int(off) >> 6) * gl >> 12;  // (from silence to the first sample)
                    gr = gl;
                    if (n > 0) {
                        int32_t* const e = q + n;
                        if (dl)
                            for (; q < e; q++, off += step, gl += dl) {
                                const int8_t* const p = b + (off >> 12);
                                const int s0 = p[0];
                                *q += (((s0 << 12) + (p[1] - s0) * int(off & 4095)) >> 6) * gl >> 12;
                            }
                        else
                            for (; q < e; q++, off += step) {
                                const int8_t* const p = b + (off >> 12);
                                const int s0 = p[0];
                                *q += (((s0 << 12) + (p[1] - s0) * int(off & 4095)) >> 6) * gl >> 12;
                            }
                    }
                    n = 0;
                } else if (x.format & 4) {  // 12 bits
                    for (; n > 0; n--, q += 2, off += step, gl += dl, gr += dr) {
                        const uint32_t p = off >> 12;
                        const auto at = [&](uint32_t i) {
                            const uint8_t* b = base + (i >> 1) * 3;
                            return i & 1 ? int(int16_t(b[2] << 8 | (b[1] & 0xf0)))
                                         : int(int16_t(b[0] << 8 | (b[1] & 15) << 4));
                        };
                        const int s1 = at(p), s0 = p ? at(p - 1) : 0, f = off & 4095, s = s0 + ((s1 - s0) * f >> 12);
                        q[0] += (s >> 2) * gl >> 12, q[1] += (s >> 2) * gr >> 12;
                    }
                } else {
                    const int8_t* const b = reinterpret_cast<const int8_t*>(base) - 1;
                    if (off < 4096)
                        for (; n > 0 && off < 4096; n--, q += 2, off += step, gl += dl, gr += dr) {
                            const int s = b[1] * int(off) >> 6;
                            q[0] += s * gl >> 12, q[1] += s * gr >> 12;
                        }  // (from silence to the first sample)
                    for (; n > 0; n--, q += 2, off += step, gl += dl, gr += dr) {
                        const int8_t* const p = b + (off >> 12);
                        const int s0 = p[0],
                                  s = ((s0 << 12) + (p[1] - s0) * int(off & 4095)) >> 6;  // 8 bits and 6 more
                        q[0] += s * gl >> 12, q[1] += s * gr >> 12;
                    }
                }
            }
            x.offset = off;
        }
    }
    if (any_middle)
        for (int i = 0; i < total; i++) out[2 * i] += middle[i], out[2 * i + 1] += middle[i];
}
