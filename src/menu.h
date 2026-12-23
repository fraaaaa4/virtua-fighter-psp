// The pause menu: a gold plate as the game's own selection screen has, black slanted words, the yellow frame of its
// choice
#pragma once
#include <cstdint>
#include "ge.h"
namespace menu {
struct settings {
    int type = 0;
    bool wide = true, smooth = true;
};  // the buttons: 0 TYPE A, 1 TYPE B
extern settings set;
enum choice { NONE, CONTINUE, RESTART, MAIN_MENU };
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, YES = 16, NO = 32 };
void start();  // its letters and its gold, made here
void open(bool can_restart);
choice keys(unsigned pressed);  // new presses; what was chosen
ge::tvert* draw(ge::tvert* v);  // over the picture; returns where its vertices end
extern bool changed;            // a setting is not in the file yet
}  // namespace menu
