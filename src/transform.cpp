#include "transform.h"
#include <cmath>
#if !defined(__PSP__) || defined(VF_CHECK)
#ifdef VF_CHECK
#define set_transform set_transform_c
#define transform transform_c
#endif
static float M[12], L[3];
static projection P;
void set_transform(const float* m, const float* light, const projection& p) {
    memcpy(M, m, sizeof M), memcpy(L, light, sizeof L), P = p;
}
static inline int16_t s16(float f) { return f >= 32767 ? 32767 : f <= -32768 ? -32768 : int16_t(f); }
void transform(const float* r, int n, seen_point* o) {
    for (; n > 0; n--, r += 10, o++) {
        const float a = r[1], b = r[2], c = r[3];
        const float nx = M[0] * a + M[3] * b + M[6] * c, ny = M[1] * a + M[4] * b + M[7] * c,
                    nz = M[2] * a + M[5] * b + M[8] * c;
        const float il = 1 / sqrtf(nx * nx + ny * ny + nz * nz);
        o->dif = (nx * L[0] + ny * L[1] + nz * L[2]) * il, o->nz = nz * il;
        for (int k = 0; k < 2; k++) {
            const float* p = r + 4 + 3 * k;
            const float x = M[0] * p[0] + M[3] * p[1] + M[6] * p[2] + M[9],
                        y = M[1] * p[0] + M[4] * p[1] + M[7] * p[2] + M[10],
                        z = M[2] * p[0] + M[5] * p[1] + M[8] * p[2] + M[11];
            const float iz = 1 / z;
            o->p[k].z.f = z, o->p[k].x = s16(P.cx + P.fx * x * iz), o->p[k].y = s16(P.cy + P.fy * y * iz);
        }
    }
}
#endif
