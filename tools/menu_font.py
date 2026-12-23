#!/usr/bin/env python3
# menu_font.py > src/menu_font.h : the strokes of the pause menu's letters, drawn here (nothing of the game's is in them): lines
# on a box 6 wide and 7 high, in sixteenths. The console draws them with a pen (src/menu.cpp).
import math

P = lambda *a: list(zip(a[::2], a[1::2]))


def arc(cx, cy, rx, ry, a0, a1, n=10):
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


O = arc(3, 3.5, 3, 3.5, 0, 360, 24)
G = {
    "A": [P(0, 7, 2.6, 0, 3.4, 0, 6, 7), P(1.1, 4.6, 4.9, 4.6)],
    "B": [P(0, 7, 0, 0, 3.6, 0) + arc(3.6, 1.7, 1.9, 1.7, -90, 90) + P(0, 3.4), P(3.6, 3.4) + arc(3.8, 5.2, 2.1, 1.8, -90, 90) + P(0, 7)],
    "C": [arc(3.2, 3.5, 3.1, 3.5, -50, -310, 18)],
    "D": [P(0, 0, 2.6, 0) + arc(2.6, 3.5, 3.3, 3.5, -90, 90, 14) + P(0, 7, 0, 0)],
    "E": [P(6, 0, 0, 0, 0, 7, 6, 7), P(0, 3.4, 5, 3.4)],
    "F": [P(6, 0, 0, 0, 0, 7), P(0, 3.4, 5, 3.4)],
    "G": [arc(3.2, 3.5, 3.1, 3.5, -50, -345, 18) + P(6.1, 3.9, 3.6, 3.9)],
    "H": [P(0, 0, 0, 7), P(6, 0, 6, 7), P(0, 3.4, 6, 3.4)],
    "I": [P(3, 0, 3, 7)],
    "J": [P(5, 0, 5, 5) + arc(2.8, 5, 2.2, 2, 0, 160)],
    "K": [P(0, 0, 0, 7), P(5.8, 0, 0, 4.4), P(2.2, 2.9, 6, 7)],
    "L": [P(0, 0, 0, 7, 5.6, 7)],
    "M": [P(0, 7, 0, 0, 3, 4.6, 6, 0, 6, 7)],
    "N": [P(0, 7, 0, 0, 6, 7, 6, 0)],
    "O": [O],
    "P": [P(0, 7, 0, 0, 3.8, 0) + arc(3.8, 2, 2.1, 2, -90, 90) + P(0, 4)],
    "Q": [O, P(3.6, 4.6, 6, 7.2)],
    "R": [P(0, 7, 0, 0, 3.8, 0) + arc(3.8, 1.9, 2, 1.9, -90, 90) + P(0, 3.8), P(3, 3.8, 6, 7)],
    "S": [arc(3, 1.8, 2.7, 1.8, -20, -200, 10) + P(1, 3, 5, 4) + arc(3, 5.2, 2.8, 1.8, 0, 160, 10)],
    "T": [P(0, 0, 6, 0), P(3, 0, 3, 7)],
    "U": [P(0, 0, 0, 4.6) + arc(3, 4.6, 3, 2.4, 180, 0, 10) + P(6, 0)],
    "V": [P(0, 0, 3, 7, 6, 0)],
    "W": [P(0, 0, 1.3, 7, 3, 2, 4.7, 7, 6, 0)],
    "X": [P(0, 0, 6, 7), P(6, 0, 0, 7)],
    "Y": [P(0, 0, 3, 3.6, 6, 0), P(3, 3.6, 3, 7)],
    "Z": [P(0, 0, 6, 0, 0, 7, 6, 7)],
    "0": [O],
    "1": [P(1.4, 1.4, 3.4, 0, 3.4, 7)],
    "2": [arc(3, 2.1, 2.8, 2.1, -165, 25, 10) + P(0, 7, 6, 7)],
    "3": [arc(2.8, 1.8, 2.5, 1.8, -160, 90, 10) + arc(2.8, 5.2, 2.9, 1.8, -90, 160, 10)],
    "4": [P(4.4, 7, 4.4, 0, 0, 4.8, 6, 4.8)],
    "5": [P(5.6, 0, 0.8, 0, 0.4, 3) + arc(2.9, 4.8, 2.9, 2.2, -110, 150, 12)],
    "6": [P(4.8, 0, 1, 3.2) + arc(3, 4.8, 2.8, 2.2, 200, 560, 18)],
    "7": [P(0, 0, 6, 0, 2.2, 7)],
    "8": [arc(3, 1.8, 2.4, 1.8, 0, 360, 16), arc(3, 5.2, 2.8, 1.8, 0, 360, 16)],
    "9": [P(1.2, 7, 5, 3.8) + arc(3, 2.2, 2.8, 2.2, 20, 380, 18)],
    "/": [P(0.6, 7.6, 5.4, -0.6)],
    "-": [P(1, 3.6, 5, 3.6)],
    ".": [P(2.6, 6.8, 3.2, 6.8)],
    ":": [P(2.8, 1.8, 3.2, 1.8), P(2.8, 6, 3.2, 6)],
    "<": [P(5, 0.4, 1, 3.5, 5, 6.6)],
    ">": [P(1, 0.4, 5, 3.5, 1, 6.6)],
}

pts, strokes, letters = [], [], []
for ch, lines in G.items():
    first = len(strokes)
    for line in lines:
        strokes.append((len(pts), len(line)))
        pts += [(round(x * 16), round(y * 16)) for x, y in line]
    letters.append((ch, first, len(strokes) - first))
print("// Made by tools/menu_font.py")
print("#pragma once\n#include <cstdint>\nnamespace menu_font {")
print("struct stroke { uint16_t at; uint8_t n; };")
print("struct letter { char c; uint8_t at, n; };")
print("inline constexpr int8_t points[][2] = {")
for k in range(0, len(pts), 16): print("\t" + " ".join("{ %d, %d }," % p for p in pts[k:k + 16]))
print("};\ninline constexpr stroke strokes[] = {")
for k in range(0, len(strokes), 16): print("\t" + " ".join("{ %d, %d }," % p for p in strokes[k:k + 16]))
print("};\ninline constexpr letter letters[] = {")
print("\t" + " ".join("{ '%s', %d, %d }," % p for p in letters))
print("};\n}")
