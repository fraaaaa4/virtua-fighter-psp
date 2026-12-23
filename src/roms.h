#pragma once
#include "board.h"
// Reads the player's own vf.zip into the board's memories. 0 when all is there; otherwise what is missing, in words.
const char* load_roms(const char* folder, roms& r, void (*progress)(int percent));
