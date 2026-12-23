// The V60's program turned into MIPS code on the console, from the player's own ROM files: nothing made from them ships.
#pragma once
#include <cstdint>
#include <cstddef>
class model1;
namespace jit {
void attach(model1 &m);                 // the board whose program runs
void reset();                           // forget the code made so far
void run(int cycles);                   // a slice
void look();                            // an interrupt was raised: stop at the end of the block
void hint(uint32_t addr);               // code starts here: make it now rather than when it is first reached
struct stats { uint32_t blocks, insns, fallback, bytes; };
extern stats st;
extern bool interpret;                  // run MAME's interpreter instead
extern bool no_idle_skip, all_flags;    // (the tests)
uint32_t flags_used(uint32_t addr);     // (the tests: which of CY OV S Z the code there reads)
extern void (*on_segment)(uint32_t insns, bool irq);   // (the tests: what ran since the last call)
}
