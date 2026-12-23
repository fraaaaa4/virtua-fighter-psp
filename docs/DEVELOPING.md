# Working on the port

What you need to know before changing something: how the parts fit together, how a field of the game goes by, how the
picture is made, and how to test.

## The idea

The arcade board (Sega Model 1) has a V60 for the game, a coprocessor for 3D sums, a 3D chip, a tile chip and a sound
board with a 68000 of its own. The game's programs stay in the player's ROMs. At the start the V60's program is
translated into the PSP's own instructions, in memory; nothing made from it is stored or passed on. The 3D and tile
chips are not imitated dot by dot: their lists are drawn with the PSP's graphics chip.

| Where | What |
|---|---|
| `src/main.cpp` | everything that needs the PSP: threads, buttons, pause, saving, the pace |
| `src/board.cpp`, `board.h` | the main board: memory, interrupts, timers, the line to the sound board |
| `src/v60jit.cpp` | the V60 translator |
| `src/code_map.cpp` | at which addresses the program can be entered (addresses only) |
| `src/roms.cpp` | reads the player's zip; on a PSP 1000 makes `vf.dat` from it |
| `src/store.cpp` | the PSP 1000: pages of `vf.dat` |
| `src/tgp.cpp`, `tgp_list.inc` | the coprocessor's functions |
| `src/video.cpp` | reads the display lists, writes the graphics chip's commands |
| `src/mesh.cpp` | the game's models made ready for the graphics chip, once each |
| `src/transform.cpp`, `transform_psp.cpp` | points turned and projected: plain C, and the same on the vector unit |
| `src/layers.cpp` | the four tile maps |
| `src/sound.cpp`, `pcm.cpp` | the sound board and its sample chips |
| `src/menu.cpp`, `menu_font.h` | the pause menu |
| `up/` | other people's code as it is: MAME's V60, Musashi |
| `host/` | tests for a PC |

## A field

The main loop in `main.cpp` does this 60 times a second:

1. Reads the buttons. The byte at 0x501138 (`m_ram_b[0x1138]`) is the game's scene: 7 a fighter is chosen, 8 the two
   are shown, 9 the fight. In 8 and 9 Start is the pause's, in all others the game's; in 7 it also counts as a punch,
   so that it takes the fighter.
2. `run_frame()`: the V60 for one field.
3. `video::build()`: a list for the graphics chip. The game builds its 3D 30 times a second. A new list is first shown
   halfway between the last one and itself, every part moved and turned half the way, then as it is. That is where the
   60 pictures come from.
4. Hands the list to the chip. A thread shows the finished pictures, one a field, from three buffers. Fields take
   turns being long and short, and the short one makes up for the long one.

The sound board runs on a thread of its own and only gets bytes from the main board, as the real one did.

`back_then` in `main.cpp` keeps a copy of everything as a match begins, for RESTART.

## The translator

`v60jit.cpp` translates a run of instructions when the program first reaches it. V60 registers live in MIPS registers
inside a run. Flags are only worked out when something reads them. Instructions that are rare go to MAME's interpreter
(`up/v60`), which works on the same state, so a missing one is only slow.

If you change it: `host/lock.cpp` runs translated code and interpreter side by side and compares every register, flag
and byte of memory after each slice. Do not trust a fight that merely looks right.

## Trying a change without a PSP

`host/mk.sh` builds the tests for MIPS (needs `mipsel-linux-gnu-g++`); they run under `qemu-mipsel`, because the
translator writes MIPS code.

- `lock` the translator against the interpreter
- `pic` the display lists drawn into picture files
- `snd` the sound board into a sound file

They read the ROM regions that Virtua Fighter Recomp's tool makes from your files.

Switches for `make EXTRA=...`: `-DVF_LOG` prints the numbers and the late pictures, `-DVF_SLOW=150` makes all work
last longer (an emulator at about a real console's pace), `-DVF_CHECK` compares the vector unit's results with plain C
at the start.

## The PSP 1000

It leaves a program 24 MB; the game's data alone are 29.5. `load_roms()` tries whether there is room for everything. If not, `store::small` is set, and
three parts stay in `vf.dat`: the models' points, the banks of the V60's data (mostly the fighters' moves) and the samples.

- **Models**: `store::polygons()` waits until the piece is there. A model is read once and then kept, made ready, by `mesh.cpp`.
- **Banks**: the V60 finds no memory at a page that is not here (`rd[]` is 0) and asks the board, which fetches it: `bank_read()`. All the pages the
  game is known to use are read at the start (`used_banks`), so in practice this does not happen.
- **Samples**: the sound's thread never waits. `store::samples_here()` asks another thread for the page, and the voice begins a few milliseconds later. What
  a voice is going to need is asked for well before.

The other pools are smaller too: `POOL` in `mesh.cpp`, `CODE_BYTES_SMALL` in `v60jit.cpp`. About half a megabyte is left over. `host/small.cpp` plays the same
random game with and without all this and prints a line for each field: the two have to be equal, but for the pictures just after the pool of models was full.

In the emulator set MEMSIZE to 0 in `PARAM.SFO` to have a PSP 1000's memory, and build with `-DVF_SLOW_STICK=1500` for a memory stick that takes its time.

## What a real PSP does and an emulator does not

Each of these has cost somebody an evening. PPSSPP runs a program that breaks these rules; the console stops.

- **Sums without a result.** A new thread traps on division by zero, overflow and invalid floating point operations.
  `ctc1 $0, $31` at the beginning of `main` switches that off, in `main` and in every thread that calculates.
- **The vector unit** may only be used by threads made with `THREAD_ATTR_VFPU`.
- **Stacks.** The stack pointer has to stay inside the stack the thread was made with. A second stack for a coroutine
  is a piece of the thread's own (a local array in `main`), never memory from `malloc`.
- **Alignment.** A 32-bit read from an address that does not divide by 4 ends the program.
- **`-lpspuser` in LIBS.** psp-g++ adds it by itself at the end. Named twice, the table of system calls comes out
  overlapping, and the program may or may not start.
- **`-Wl,--gc-sections`** removes parts of that table too.
- **The caches.** The graphics chip and the sound read memory, not the processor's cache:
  `sceKernelDcacheWritebackRange` before they are given something. What the processor writes to the video memory goes
  through 0x44000000, past the cache.
- **Sleep.** After it the clock is back at its default speed (`main.cpp` looks every 64 fields), and files that were
  open have to be opened again (`store.cpp`).
- **Speed.** An emulator says nothing about it. Press Select on the console: `board`, `sound` and `picture` are
  milliseconds of the 16.7 a field has, `late` counts the pictures left out in the last second.
