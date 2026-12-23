// The sound board
#pragma once
#include <cstdint>
class model1;
namespace sound {
extern uint32_t cost_us;  // of a field's sound, on average
void board_start(model1& m);
void block(int16_t* out, int n);  // n stereo samples of it at 44100, a multiple of 64
void start();                     // on its own from here
void stop();
int voices();
void hold(bool on);      // nothing is heard, and it goes on from there
unsigned state_bytes();  // the whole of it: for going back
void save_state(void* to);
void load_state(const void* from);
}  // namespace sound
