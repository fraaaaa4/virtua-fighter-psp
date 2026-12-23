// The sound board: its 68000 runs the game's own sound program (Musashi, Karl Stenerud), its two sample chips are
// pcm.cpp. The FM chip plays nothing in this game, only its timers count. After MAME's segam1audio (BSD-3-Clause, R.
// Belmont).
#include "board.h"
#include "sound.h"
#include "pcm.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <algorithm>
extern "C" {
#include "../up/musashi/m68k.h"
const uint8_t* snd_rom;
uint8_t* snd_ram;
}
#ifdef __PSP__
#include <pspkernel.h>
#include <pspaudio.h>
#endif

namespace sound {
uint32_t cost_us;
namespace {

enum { PIECE = 64, BLOCK = 512, CYCLES = 14512 };  // 64 samples: the 68000's 10 MHz over 44100
pcm_chip chip[2];
alignas(64) uint8_t ram[0x10000];

// bytes from the main board, and to it (one side writes, the other reads)
struct pipe {
    volatile uint8_t q[1024];
    volatile uint32_t in, out;
    void put(uint8_t v) {
        if (in - out < 1024) q[in & 1023] = v, in = in + 1;
    }
    int get() {
        if (in == out) return -1;
        const int v = q[out & 1023];
        out = out + 1;
        return v;
    }
};
pipe to_us, from_us;
int latch = -1;
bool mode_next = true;

// the FM chip's two timers: 144 of its clocks a count of A, 2304 of B, at 8 MHz
struct {
    uint8_t addr, regs[256];
    int left[2];
    uint8_t status;
} fm;
int period(int t) {
    return t ? (256 - fm.regs[0x26]) * 2304 : (1024 - (fm.regs[0x24] << 2 | (fm.regs[0x25] & 3))) * 144;
}
void fm_write(int o, uint8_t v) {
    if (o == 0) {
        fm.addr = v;
        return;
    }
    if (o != 1) return;
    const uint8_t was = fm.regs[fm.addr];
    fm.regs[fm.addr] = v;
    if (fm.addr != 0x27) return;
    for (int t = 0; t < 2; t++) {
        if (v >> (4 + t) & 1) fm.status &= uint8_t(~(1 << t));
        if (!(v >> t & 1))
            fm.left[t] = -1;
        else if (!(was >> t & 1) || fm.left[t] < 0)
            fm.left[t] = period(t);
    }
}
void fm_time(int clocks) {
    for (int t = 0; t < 2; t++)
        if (fm.left[t] >= 0 && (fm.left[t] -= clocks) <= 0) {
            if (fm.regs[0x27] >> (2 + t) & 1) fm.status |= uint8_t(1 << t);
            fm.left[t] += period(t);
            if (fm.left[t] < 0) fm.left[t] = 0;
        }
}

void take_byte() {
    if (latch < 0) latch = to_us.get();
    m68k_set_irq(latch >= 0 ? 2 : 0);
}

// The program's main loop looks at the timer, then at 28 + 28 voices' flags, then at a flag of its own: with none of
// them set, going round changes nothing until the next interrupt or tick: it waits at the look
bool nothing_to_do() {
    if (m68k_get_reg(nullptr, M68K_REG_PPC) != 0x3f0 || ram[0x1007]) return false;
    for (int i = 0; i < 28; i++)
        if ((ram[0x1500 + 10 * i] | ram[0x1618 + 10 * i]) & 1) return false;
    return true;
}

void piece(int32_t* out) {
    if (latch < 0) take_byte();
    fm_time(11610);  // 64 samples of its 8 MHz
    m68k_execute(CYCLES);
    chip[0].mix(out, PIECE), chip[1].mix(out, PIECE);
}

}  // namespace

void block(int16_t* out, int n)  // n stereo samples, a multiple of 64
{
    alignas(64) static int32_t mix[PIECE * 2];
    for (; n > 0; n -= PIECE, out += PIECE * 2) {
        memset(mix, 0, sizeof mix);
        piece(mix);
        for (int i = 0; i < PIECE * 2; i++) {
            int v = mix[i] >> 1;
            if (v > 24576)
                v = std::min(24576 + ((v - 24576) >> 2), 32767);
            else if (v < -24576)
                v = std::max(-24576 + ((v + 24576) >> 2), -32768);  // (the loudest blows bend instead of breaking)
            out[i] = int16_t(v);
        }
    }
}
int voices() { return chip[0].active() + chip[1].active(); }

namespace {
struct whole {
    pcm_chip chip[2];
    uint8_t memory[0x10000];
    pipe to, from;
    int held_byte;
    bool mode;
    decltype(fm) timers;
};
#ifdef __PSP__
struct alone {
    const int was = sceKernelSuspendDispatchThread();
    ~alone() { sceKernelResumeDispatchThread(was); }
};  // (between two blocks of the sound's thread)
#else
struct alone {};
#endif
}  // namespace
unsigned state_bytes() { return sizeof(whole) + m68k_context_size(); }
void save_state(void* to) {
    const alone us;
    (void)us;
    whole& w = *static_cast<whole*>(to);
    memcpy(w.chip, chip, sizeof chip), memcpy(w.memory, ram, sizeof ram),
        memcpy((void*)&w.to, (void*)&to_us, sizeof to_us), memcpy((void*)&w.from, (void*)&from_us, sizeof from_us);
    w.held_byte = latch, w.mode = mode_next, memcpy(&w.timers, &fm, sizeof fm);
    m68k_get_context(&w + 1);
}
void load_state(const void* from) {
    const alone us;
    (void)us;
    const whole& w = *static_cast<const whole*>(from);
    memcpy(chip, w.chip, sizeof chip), memcpy(ram, w.memory, sizeof ram),
        memcpy((void*)&to_us, (const void*)&w.to, sizeof to_us),
        memcpy((void*)&from_us, (const void*)&w.from, sizeof from_us);
    latch = w.held_byte, mode_next = w.mode, memcpy(&fm, &w.timers, sizeof fm);
    m68k_set_context(const_cast<whole*>(&w + 1));
}

void board_start(model1& m) {
    snd_rom = m.m_rom.sndcpu, snd_ram = ram;
    chip[0].start(m.m_rom.pcm1), chip[1].start(m.m_rom.pcm2), chip[1].number = 1;
    fm.left[0] = fm.left[1] = -1;
    m68k_init(), m68k_set_cpu_type(M68K_CPU_TYPE_68000), m68k_pulse_reset();
    m.on_sound_byte = [](uint8_t v) { to_us.put(v); };
    m.sound_reply = [] { return from_us.get(); };
}

#ifdef __PSP__
namespace {
int channel = -1, thread = -1;
volatile bool running, held;
int play(SceSize, void*) {
    __asm__ volatile("ctc1 $0, $31");
    alignas(64) static int16_t buf[2][BLOCK * 2];
    uint32_t avg = 0;
    bool heard = true;
    for (int n = 0; running; n ^= 1) {
        const bool quiet = held;
        if (quiet && !heard) {
            memset(buf[n], 0, sizeof buf[n]), sceKernelDcacheWritebackRange(buf[n], sizeof buf[n]);
            sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, buf[n]);
            continue;
        }
        const uint32_t t = sceKernelGetSystemTimeLow();
        block(buf[n], BLOCK);
#ifdef VF_SLOW  // (the emulator at the pace of a real console, for tests)
        for (const uint32_t to = sceKernelGetSystemTimeLow() * 2 - t; int32_t(sceKernelGetSystemTimeLow() - to) < 0;) {}
#endif
        if (quiet || !heard)
            for (int i = 0; i < BLOCK * 2; i++)
                buf[n][i] = int16_t(buf[n][i] * (quiet ? BLOCK - 1 - (i >> 1) : i >> 1) / BLOCK);  // out, or in again
        heard = !quiet;
        sceKernelDcacheWritebackRange(buf[n], sizeof buf[n]);
        avg += (sceKernelGetSystemTimeLow() - t) - avg / 16;
        cost_us = uint32_t(avg / 16 * (44100.0f / 59.94f / BLOCK));
        sceAudioOutputPannedBlocking(channel, PSP_AUDIO_VOLUME_MAX, PSP_AUDIO_VOLUME_MAX, buf[n]);
    }
    return 0;
}
}  // namespace
#endif

void start() {
#ifdef __PSP__
    channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, BLOCK, PSP_AUDIO_FORMAT_STEREO);
    thread = sceKernelCreateThread("sound", play, 0x12, 0x8000, PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU, nullptr);
    running = true;
    if (channel >= 0 && thread >= 0) sceKernelStartThread(thread, 0, nullptr);
#endif
}
void hold(bool on) {
#ifdef __PSP__
    held = on;
#endif
    (void)on;
}
void stop() {
#ifdef __PSP__
    running = false;
    if (thread >= 0) sceKernelWaitThreadEnd(thread, nullptr);
    if (channel >= 0) sceAudioChRelease(channel);
#endif
}

}  // namespace sound

extern "C" {
unsigned int snd_in8(unsigned int a) {
    using namespace sound;
    if (!(a & 1)) return 0xff;
    if (a >= 0xc20000 && a < 0xc20004) {
        if (a & 2) return 0x85 | (latch >= 0 ? 2 : 0);
        const int v = latch >= 0 ? latch : 0;
        latch = -1, take_byte();
        return unsigned(v);
    }
    if (a >= 0xc40000 && a < 0xc40008) return 0;
    if (a >= 0xc60000 && a < 0xc60008) return 0;
    if (a >= 0xd00000 && a < 0xd00008) {
        if (!(fm.status & 2) && nothing_to_do()) m68k_set_reg(M68K_REG_PC, 0x3f0), m68k_end_timeslice();
        return fm.status;
    }
    return 0xff;
}
void snd_out8(unsigned int a, unsigned int v) {
    using namespace sound;
    if (!(a & 1)) return;
    if (a == 0xc50001) {
        chip[0].bank = int(v & 3);
        return;
    }
    if (a == 0xc70001) {
        chip[1].bank = int(v & 3);
        return;
    }
    if (a >= 0xc20000 && a < 0xc20004) {
        if (!(a & 2))
            from_us.put(uint8_t(v));
        else if (mode_next)
            mode_next = false;
        else if (v & 0x40)
            mode_next = true;
        return;
    }
    if (a >= 0xc40000 && a < 0xc40008) {
        chip[0].write(int(a >> 1 & 3), uint8_t(v));
        return;
    }
    if (a >= 0xc60000 && a < 0xc60008) {
        chip[1].write(int(a >> 1 & 3), uint8_t(v));
        return;
    }
    if (a >= 0xd00000 && a < 0xd00008) fm_write(int(a >> 1 & 3), uint8_t(v));
}
void snd_out16(unsigned int a, unsigned int v) { snd_out8(a + 1, v & 0xff); }
}
