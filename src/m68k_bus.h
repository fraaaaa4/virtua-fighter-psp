/* The sound board's memory, as Musashi reads it */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern const uint8_t* snd_rom;
extern uint8_t* snd_ram;
unsigned int snd_in8(unsigned int a);
void snd_out8(unsigned int a, unsigned int v);
void snd_out16(unsigned int a, unsigned int v);
#ifdef __cplusplus
}
#endif
static inline const uint8_t* snd_mem(unsigned int a) {
    return a < 0x40000               ? snd_rom + a
           : a - 0xf00000u < 0x10000 ? snd_ram + (a & 0xffff)
           : a - 0x80000u < 0x20000  ? snd_rom + 0x20000 + (a - 0x80000)
                                     : 0;
}
static inline unsigned int m68k_read_memory_8(unsigned int a) {
    const uint8_t* p = snd_mem(a &= 0xffffff);
    return p ? *p : snd_in8(a);
}
static inline unsigned int m68k_read_memory_16(unsigned int a) {
    const uint8_t* p = snd_mem(a &= 0xfffffe);
    return p ? (unsigned)p[0] << 8 | p[1] : 0xff00 | snd_in8(a + 1);
}
static inline unsigned int m68k_read_memory_32(unsigned int a) {
    return m68k_read_memory_16(a) << 16 | m68k_read_memory_16(a + 2);
}
static inline void m68k_write_memory_8(unsigned int a, unsigned int v) {
    a &= 0xffffff;
    if (a - 0xf00000u < 0x10000)
        snd_ram[a & 0xffff] = (uint8_t)v;
    else
        snd_out8(a, v & 0xff);
}
static inline void m68k_write_memory_16(unsigned int a, unsigned int v) {
    a &= 0xfffffe;
    if (a - 0xf00000u < 0x10000) {
        uint8_t* p = snd_ram + (a & 0xffff);
        p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v;
    } else
        snd_out16(a, v & 0xffff);
}
static inline void m68k_write_memory_32(unsigned int a, unsigned int v) {
    m68k_write_memory_16(a, v >> 16), m68k_write_memory_16(a + 2, v);
}
