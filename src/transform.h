// A model's points turned, moved and seen from the eye: the VFPU's work on the console, plain C elsewhere (the tests).
#pragma once
#include <cstdint>
#include <cstring>
struct projection {
    float cx, cy, fx, fy;
};  // sixteenths of a pixel from the middle of the screen
struct spot {
    union {
        struct {
            int16_t x, y;
        };
        uint32_t xy;
    };
    union {
        float f;
        uint32_t u;
    } z;
};
struct seen_point {
    spot p[2];
    float dif, nz;
};  // a record's two points, its light, its normal's depth
static inline uint32_t f2u_raw(float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}
void set_transform(const float* m, const float* light, const projection& p);
void transform(const float* rec, int n, seen_point* out);  // records of 10 words: flags, normal, two points
