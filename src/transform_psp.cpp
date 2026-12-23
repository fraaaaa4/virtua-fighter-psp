// transform.cpp's work on the VFPU: about forty instructions a record
#include "transform.h"
#ifdef __PSP__
// M000: the model's turn, for the normals (rows in columns).  M100: turn, place and view in one: x and y times the
// lens, plus its centre times the depth, so that a division is all that is left.  C200: the light
void set_transform(const float* m, const float* light, const projection& p) {
    alignas(16) static float n[12], v[16], l[4];  // (static: the stack is only kept to 8 bytes)
    l[0] = light[0], l[1] = light[1], l[2] = light[2], l[3] = 0;
    for (int c = 0; c < 4; c++) {
        const float x = m[c * 3], y = m[c * 3 + 1], z = m[c * 3 + 2];
        if (c < 3) n[c] = x, n[4 + c] = y, n[8 + c] = z;
        v[c] = p.fx * x + p.cx * z, v[4 + c] = p.fy * y + p.cy * z, v[8 + c] = z, v[12 + c] = 0;
    }
    n[3] = n[7] = n[11] = 0;
    __asm__ volatile(
        "lv.q C000, 0(%0)\n lv.q C010, 16(%0)\n lv.q C020, 32(%0)\n"
        "lv.q C100, 0(%1)\n lv.q C110, 16(%1)\n lv.q C120, 32(%1)\n lv.q C130, 48(%1)\n"
        "lv.q C200, 0(%2)\n"
        :
        : "r"(n), "r"(v), "r"(l), "m"(n), "m"(v), "m"(l));
}
void transform(const float* r, int n, seen_point* o) {
    if (n <= 0) return;
    const float* const e = r + n * 10;
    __asm__ volatile(
        ".set push\n .set noreorder\n"
        "vone.s S313\n vone.s S323\n"
        "1:\n"
        "lv.s S300, 4(%0)\n lv.s S301, 8(%0)\n lv.s S302, 12(%0)\n"
        "lv.s S310, 16(%0)\n lv.s S311, 20(%0)\n lv.s S312, 24(%0)\n"
        "lv.s S320, 28(%0)\n lv.s S321, 32(%0)\n lv.s S322, 36(%0)\n"
        "vtfm3.t C330, M000, C300\n"  // the normal
        "vtfm4.q C400, M100, C310\n"  // the two points: x y z 0
        "vtfm4.q C410, M100, C320\n"
        "vdot.t S420, C330, C330\n"
        "vdot.t S421, C330, C200\n"
        "vrcp.s S430, S402\n"
        "vrcp.s S431, S412\n"
        "vrsq.s S420, S420\n"
        "sv.s S402, 4(%1)\n"
        "sv.s S412, 12(%1)\n"
        "vscl.p C400, C400, S430\n"
        "vscl.p C410, C410, S431\n"
        "vmul.s S421, S421, S420\n"
        "vmul.s S422, S332, S420\n"
        "vf2iz.p C400, C400, 16\n"
        "vf2iz.p C410, C410, 16\n"
        "sv.s S421, 16(%1)\n"
        "sv.s S422, 20(%1)\n"
        "vi2s.p S400, C400\n"
        "vi2s.p S410, C410\n"
        "addiu %0, %0, 40\n"
        "sv.s S400, 0(%1)\n"
        "sv.s S410, 8(%1)\n"
        "bne %0, %2, 1b\n"
        "addiu %1, %1, 24\n"
        ".set pop\n"
        : "+r"(r), "+r"(o)
        : "r"(e)
        : "memory");
}
#endif
