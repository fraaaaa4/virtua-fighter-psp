// The picture: the board's display lists (3D) and its tile layers, as commands for the PSP's graphics chip.
#pragma once
#include <cstdint>
#include "ge.h"
class model1;
namespace video {
enum { MAX_FLAT = 6000, VERT_BYTES = MAX_FLAT * 32 + 65536, LIST_WORDS = 40000 };
struct screen {
    float ax, ay;
    int wide;
};  // pixels here for one of the board's
struct options {
    bool wide = true, smooth = true;
};
extern options opt;
struct counters {
    int polygons, quads, clipped, slots;
    bool between, cut;
};
extern counters now;
void start(model1& m);
void vblank(model1& m);  // called by the board: which list is shown, the colours it loads
// One picture's commands to `list`, its vertices to `verts`; the number of words
int build(model1& m, uint32_t* list, uint8_t* verts, int* vert_bytes);
extern ge::tvert* (*over)(ge::tvert*);  // drawn over it all (the pause menu)
// What a board's state does not hold: the colours and the shapes its lists have brought
struct memory;
memory* remember(memory* m);  // into m, or a new one; null: no room
void recall(const memory& m);
}  // namespace video
