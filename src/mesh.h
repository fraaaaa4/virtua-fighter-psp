// The game's models made ready for the graphics chip, once each: it turns them, lights them and hides what is behind.
#pragma once
#include <cstdint>
namespace mesh {
enum {
    BACK = 1,
    SHADOW = 2,
    BOTH_SIDES = 4,
    UNLIT = 8
};  // drawn first and a little further; half seen through; no hidden back; its own colour
struct part {
    uint32_t* list;
    uint16_t kind, light;
};
struct model {
    uint32_t at, tex, key;
    int n;                       // where it is, where its colours are
    float scale, cx, cy, cz, r;  // of its corners; the ball round it
    uint32_t kinds;              // the passes it has something for (1 << kind & 3)
    int parts;
    part p[1];
};
void start();
// null: not made yet, and no more time for it in this picture
const model* find(uint32_t at, int n, uint32_t tex);  // one that is ready, or 0
const model* get(const uint32_t* poly, uint32_t at, int n, uint32_t tex, const uint16_t* colour, int& budget);
void forget();  // its colours changed
extern int bytes, made;
}  // namespace mesh
