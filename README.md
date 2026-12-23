# Virtua Fighter for the PSP

Sega's 1993 Virtua Fighter (Model 1) for the PSP from https://github.com/mr-finster/vf1-recomp.

**No game data is here.** You need your own `vf.zip` (MAME's `vf` ROM set) and a console with 64 MB: PSP-2000, 3000, Go or Street, with custom firmware.

## Installing

Copy the `VirtuaFighterPSP` folder to `ms0:/PSP/GAME/` and put your `vf.zip` inside it, next to `EBOOT.PBP`. The files are found by their
checksums, so their names do not matter. What is needed (26 files): the program (`epr-16080`-`16083`, `mpr-16084`-`16091`), the sound board
(`epr-16120`, `16121`, `mpr-16122`-`16125`) and the models (`mpr-16096`-`16103`). The coprocessor's files (`opr-147xx`, `315-5724`) are not used.

## Controls

| Button | |
|---|---|
| D-pad or stick | move |
| Square | punch |
| Circle | kick |
| Cross or L | guard |
| Triangle | punch + kick |
| R | punch + guard |
| Start | start |
| Select | shows debug numbers |

The ranking and the board's settings are kept in `vf.sav`, written when you leave with HOME.

## How it works

| File | |
|---|---|
| `src/v60jit.cpp` | The NEC V60's program turned into MIPS code on the console, from your files, when the game starts. Rare instructions run MAME's interpreter. |
| `src/board.cpp` | The main board: memory, interrupts, timers, the serial line, the I/O board's stand-in. |
| `src/tgp.cpp` | The geometry coprocessor, as MAME's simulation of its functions. |
| `src/video.cpp`, `mesh.cpp` | The display lists. Models are made ready once for the graphics chip, which turns, lights and hides them. The ring's floor, which comes close to the eye, is worked out here (`transform_psp.cpp`: VFPU). |
| `src/layers.cpp` | The four tile maps as 8-bit textures, and the skies beyond the arcade's 4:3 picture. |
| `src/sound.cpp`, `pcm.cpp` | The sound board on a thread of its own: its 68000 (Musashi) and its two sample chips. |
| `src/menu.cpp`, `menu_font.h` | The pause menu. Its letters are strokes of our own (`tools/menu_font.py`). RESTART goes back to a copy of the board made as the match began. |
| `src/main.cpp` | The console's side. A thread of its own shows the pictures, one a field, from three buffers: the board's fields are one long, one short, and the short one makes up for the long one. |

The game builds its 3D 30 times a second; each new list is first shown halfway from the one before (every part moved and turned), then as it is.
The board's 57.5 fields a second run at the screen's 59.94: about 4% faster than the cabinet. Music keeps its pitch.

## Building

`make` with [pspdev](https://github.com/pspdev/pspdev) (its zlib is used). `EXTRA=-DVF_LOG` prints the numbers and the late pictures, `EXTRA=-DVF_SLOW=150` makes every piece of work last longer (in an emulator, about a real console's pace), `EXTRA=-DVF_CHECK` compares the
VFPU's work with plain C at the start. `host/` holds the tests that run on a PC under qemu: `lock.cpp` runs the translated program beside MAME's
interpreter and compares every register, flag and byte of memory after each slice. They need the ROM regions made by Virtua Fighter Recomp's tool.

`docs/DEVELOPING.md` explains how the program is put together and how to try a change on a PC.

## Credits and licences

- [Virtua Fighter Recomp](https://github.com/mr-finster/vf1-recomp) (MIT, `LICENSE-vf1-recomp`): this port follows its board, display list and sky code, and uses its map of the program's addresses.
- MAME (BSD-3-Clause): the V60 core (`up/v60`: Farfetch'd, R. Belmont), the Model 1 driver and coprocessor (Olivier Galibert), the MultiPCM (Miguel Angel Horna), the sound board (R. Belmont).
- Musashi, the 68000 (`up/musashi`, MIT: Karl Stenerud).
- The rest: MIT.

Virtua Fighter is a trademark of Sega. This project is not connected with Sega.

## AI usage

This port was made by Claude, but with heavy guidance by me. Everything in terms of style and suggestions was made by me, and I playtested it a lot.