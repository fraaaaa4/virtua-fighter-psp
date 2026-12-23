// The sample chip of the sound board (Sega 315-5560, "MultiPCM": 28 voices)
#pragma once
#include <cstdint>
struct pcm_chip {
    enum { VOICES = 28 };
    struct voice {
        uint8_t regs[11];
        bool playing;
        uint32_t start;
        uint32_t loop, end;
        uint8_t format, ar, d1r, d2r, dl, rr, krs;
        uint32_t offset, step;
        int octave, pitch;
        int pan;
        int tl, tl_to, tl_step;  // the level now (12 bits below), where it goes
        int state, vol;
        int attack, decay1, decay2, release, decay_level;  // the envelope: 0 attack 1 decay 2 decay 3 release
        int lfo_f, vibrato, tremolo;
        uint32_t lfo_phase;
        int gl, gr;  // the gains at the end of the last piece
    };
    const uint8_t* rom;  // all of the samples, or with little memory only their list (the first 8 KB)
    int number = 0;      // which chip: for store.h
    int bank = 0;
    voice v[VOICES];
    int cur = -1, reg = 0;
    void start(const uint8_t* rom);
    void reset();
    void write(int offset, uint8_t data);
    void mix(int32_t* out, int n);  // adds n stereo samples at 44100 (n a multiple of 32, 64 at most)
    int active() const {
        int a = 0;
        for (const voice& x : v) a += x.playing;
        return a;
    }

  private:
    void write_slot(voice& x, int r, uint8_t d);
    void retrigger(voice& x);
    void rates(voice& x);
    uint8_t byte(uint32_t a) const {  // of the list of samples
        a &= 0x3fffff;
        return rom[a < 0x100000 ? a : uint32_t(bank) * 0x100000 + (a & 0xfffff)];
    }
};
