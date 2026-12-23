// The graphics chip's commands, written straight into a list
#pragma once
#include <cstdint>
#include <cstring>
namespace ge {
extern uint32_t* gl;  // where the next one goes
enum {
    VADDR = 0x01,
    PRIM = 0x04,
    CALL = 0x0a,
    FINISH = 0x0f,
    END = 0x0c,
    BASE = 0x10,
    VTYPE = 0x12,
    LTE = 0x17,
    CULLE = 0x1d,
    TME = 0x1e,
    ABE = 0x21,
    ATE = 0x22,
    ZTE = 0x23,
    STE = 0x24,
    WMS = 0x3a,
    WORLD = 0x3b,
    VMS = 0x3c,
    VIEW = 0x3d,
    PMS = 0x3e,
    PROJ = 0x3f,
    XSCALE = 0x42,
    YSCALE = 0x43,
    ZSCALE = 0x44,
    XPOS = 0x45,
    YPOS = 0x46,
    ZPOS = 0x47,
    USCALE = 0x48,
    VSCALE = 0x49,
    UOFF = 0x4a,
    VOFF = 0x4b,
    OFFX = 0x4c,
    OFFY = 0x4d,
    SHADE = 0x50,
    AMC = 0x55,
    AMA = 0x58,
    LX = 0x63,
    LAC = 0x8f,
    LDC = 0x90,
    FBP = 0x9c,
    FBW = 0x9d,
    TBP = 0xa0,
    TBW = 0xa8,
    CBP = 0xb0,
    CBPH = 0xb1,
    TSIZE = 0xb8,
    TMAP = 0xc0,
    TMODE = 0xc2,
    TPSM = 0xc3,
    CLOAD = 0xc4,
    CMODE = 0xc5,
    TFILTER = 0xc6,
    TWRAP = 0xc7,
    TBIAS = 0xc8,
    TFUNC = 0xc9,
    TFLUSH = 0xcb,
    PSM = 0xd2,
    CLEAR = 0xd3,
    SCISSOR1 = 0xd4,
    SCISSOR2 = 0xd5,
    ATST = 0xdb,
    ALPHA = 0xdf,
    SFIX = 0xe0,
    DFIX = 0xe1,
    ZTST = 0xde,
    ZMSK = 0xe7
};
enum { TRIANGLES = 3, STRIP = 4, FAN = 5, SPRITES = 6 };
enum {
    V_UV8 = 1,
    V_UV16 = 2,
    V_N8 = 1 << 5,
    V_C5650 = 4 << 2,
    V_C8888 = 7 << 2,
    V_XYZ16 = 2 << 7,
    V_THROUGH = 1 << 23
};
inline void cmd(unsigned op, uint32_t v = 0) { *gl++ = op << 24 | (v & 0xffffff); }
inline void cmdf(unsigned op, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    *gl++ = op << 24 | u >> 8;
}
inline void vertices(const void* p, uint32_t type) {
    const uint32_t a = uint32_t(uintptr_t(p));
    cmd(BASE, a >> 8 & 0xf0000), cmd(VADDR, a), cmd(VTYPE, type);
}
inline void prim(int kind, int n) { cmd(PRIM, uint32_t(kind) << 16 | uint32_t(n)); }
// Vertices are s16, 16 to a pixel, from the middle of the screen
struct tvert {
    uint16_t u, v;
    int16_t x, y, z;
};
}  // namespace ge
