// The big parts of the game's data on a console with little memory (PSP 1000). There they stay on the memory stick, in
// vf.dat, made once from vf.zip; pages of them are read when they are needed and kept as long as there is room. The
// other consoles hold everything in memory and use none of this.
#pragma once
#include <cstdint>

namespace store {
enum part { ROMX, ROM0, SOUND, BANKS, PCM1, PCM2, POLYGONS, PARTS };
constexpr uint32_t size[PARTS] = {0x100000, 0x40000, 0x40000, 0x400000, 0x400000, 0x400000, 0x1000000};
uint32_t place(part p);  // where it begins in the file

extern bool small;  // this console has little memory: the functions below are in use

const char* open(const char* folder);          // vf.dat: 0, or what is wrong with it
bool read(uint32_t at, void* to, uint32_t n);  // from the file
bool start();                                  // the room for the pages, and the thread that reads samples

// ---- the main thread's; the data are there when these come back
const uint32_t* polygons(uint32_t at, uint32_t words);  // until the next call
uint8_t* bank_page(uint32_t page);                      // 64 KB
uint8_t* bank_here(uint32_t page);                      // the same if it is at hand and was used lately, or 0
void bank_age();                                        // now and then: which pages are still used?

// ---- the sound's: never waits
bool samples_here(int chip, uint32_t at, uint32_t n);       // if not, they are being fetched
const uint8_t* samples(int chip, uint32_t at, uint32_t n);  // n at most 4096, and here; until the next call

extern int reads, longest_us, waited_us;  // for the numbers; the last: the main thread's, all together
}  // namespace store
