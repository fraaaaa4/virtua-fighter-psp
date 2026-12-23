// The board's 2D: four maps of 512 x 512 (System 24 tiles), each kept as a texture of 256 colours.
#pragma once
#include "video.h"
#include "ge.h"
class model1;
namespace layers {
void start(model1& m);
void update(model1& m);  // what the game changed since the last picture
ge::tvert* draw(const model1& m, const video::screen& s, ge::tvert* v, bool below);  // under the 3D, or over it
}  // namespace layers
