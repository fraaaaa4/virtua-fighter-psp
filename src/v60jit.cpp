// A V60 to MIPS32r2 (Allegrex) translator. What each instruction does follows MAME's V60 core (BSD-3-Clause,
// copyright-holders: Farfetch'd, R. Belmont), which also runs, unchanged, the rare ones that are not translated here.
//
// Registers of the made code:  s0 the V60's registers (flags after them)  s1 ctx  s2/s3 the board's read/write pages
//                              s4 cycles left  s5 first operand  s6 second operand's address  s7 spare  fp a slow access's way back
// A block is a run of instructions with exits on its taken branches. 8 cycles an instruction (as MAME) are counted at the
// exits; every block starts by looking whether any are left, and an interrupt is taken between blocks. The code is kept small
// (memory is read and written through six shared pieces): what costs most on this machine is fetching it.
#include "board.h"
#include "v60jit.h"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <malloc.h>
#include "store.h"
#ifdef __PSP__
#include <psputils.h>
#endif
#ifdef VF_LOCKSTEP
#include <sys/mman.h>
#endif

namespace jit {

stats st;
bool interpret = false, no_idle_skip = false, all_flags = false;
void (*on_segment)(uint32_t, bool) = nullptr;

namespace {

enum { HASH = 2048, CODE_BYTES = 3 << 20, CODE_BYTES_SMALL = 3 << 19 };  // (an hour of play makes about 1 MB)
struct entry { uint32_t pc; uint32_t *code; };
struct context {
	int cyc; int stolen; int force; int inside; int pad[4];
	entry hash[HASH];
};
alignas(64) context ctx;
model1 *board;
v60_device *cpu;
uint32_t *R;
uint8_t *F;                              // CY OV S Z
#ifdef __PSP__
uint32_t *room;                          // (all of the console's memory is within a jump's reach)
#else
alignas(64) uint32_t room[CODE_BYTES / 4];  // (in the program: its jumps reach only their own 256 MB)
#endif
uint32_t code_bytes = CODE_BYTES;
uint32_t *buf, *p, *buf_end;
uint32_t *code_exit, *code_disp, *code_exec, *code_rd[3], *code_wr[3];
uint32_t *safe;                           // instructions from here on may be moved into a delay slot
void (*code_enter)(uint32_t *);

inline unsigned slot(uint32_t pc) { return (pc ^ pc >> 11) & (HASH - 1); }

// ---- which address has which code. Two spans of ROM hold all of it: 200000-2fffff and f80000-ffffff ----
struct map_node { uint32_t pc; uint32_t *code; map_node *next; };
struct link_node { uint32_t pc; uint32_t *at; link_node *next; };
enum { NB = 4096 };
map_node *blocks[NB]; link_node *links[NB];
template <class T> T *make() { static uint8_t *pool; static size_t left; if (left < sizeof(T)) pool = static_cast<uint8_t *>(malloc(65536)), left = 65536; T *r = reinterpret_cast<T *>(pool); pool += sizeof(T), left -= sizeof(T); return r; }
uint32_t *find(uint32_t pc) { for (map_node *n = blocks[pc & (NB - 1)]; n; n = n->next) if (n->pc == pc) return n->code; return nullptr; }
bool in_rom(uint32_t pc) { return (pc >= 0x200000 && pc < 0x300000) || (pc >= 0xfc0000 && pc < 0x1000000); }

// ---- assembler ----
enum { zero, at, v0, v1, a0, a1, a2, a3, t0, t1, t2, t3, t4, t5, t6, t7, s0, s1, s2, s3, s4, s5, s6, s7, t8, t9, k0, k1, gp, sp, fp, ra };
inline void w(uint32_t v) { *p++ = v; }
inline void rr(int f, int d, int s, int t, int sh = 0) { w(s << 21 | t << 16 | d << 11 | sh << 6 | f); }
inline void ri(int o, int t, int s, int i) { w(uint32_t(o) << 26 | s << 21 | t << 16 | (i & 0xffff)); }
inline void addu(int d, int s, int t) { rr(0x21, d, s, t); }
inline void subu(int d, int s, int t) { rr(0x23, d, s, t); }
inline void and_(int d, int s, int t) { rr(0x24, d, s, t); }
inline void or_(int d, int s, int t) { rr(0x25, d, s, t); }
inline void xor_(int d, int s, int t) { rr(0x26, d, s, t); }
inline void nor(int d, int s, int t) { rr(0x27, d, s, t); }
inline void sltu(int d, int s, int t) { rr(0x2b, d, s, t); }
inline void sll(int d, int t, int n) { rr(0, d, 0, t, n); }
inline void srl(int d, int t, int n) { rr(2, d, 0, t, n); }
inline void sra(int d, int t, int n) { rr(3, d, 0, t, n); }
inline void sllv(int d, int t, int s) { rr(4, d, s, t); }
inline void srlv(int d, int t, int s) { rr(6, d, s, t); }
inline void addiu(int t, int s, int i) { ri(9, t, s, i); }
inline void sltiu(int t, int s, int i) { ri(11, t, s, i); }
inline void andi(int t, int s, int i) { ri(12, t, s, i); }
inline void ori(int t, int s, int i) { ri(13, t, s, i); }
inline void xori(int t, int s, int i) { ri(14, t, s, i); }
inline void lui(int t, int i) { ri(15, t, 0, i); }
inline void lbu(int t, int i, int b) { ri(36, t, b, i); }
inline void lhu(int t, int i, int b) { ri(37, t, b, i); }
inline void lw(int t, int i, int b) { ri(35, t, b, i); }
inline void lwl(int t, int i, int b) { ri(34, t, b, i); }
inline void lwr(int t, int i, int b) { ri(38, t, b, i); }
inline void sb(int t, int i, int b) { ri(40, t, b, i); }
inline void sh(int t, int i, int b) { ri(41, t, b, i); }
inline void sw(int t, int i, int b) { ri(43, t, b, i); }
inline void swl(int t, int i, int b) { ri(42, t, b, i); }
inline void swr(int t, int i, int b) { ri(46, t, b, i); }
inline void ext(int t, int s, int pos, int size) { w(0x7c000000u | s << 21 | t << 16 | (size - 1) << 11 | pos << 6); }
inline void ins(int t, int s, int pos, int size) { w(0x7c000004u | s << 21 | t << 16 | (pos + size - 1) << 11 | pos << 6); }
inline void seb(int d, int t) { w(0x7c000420u | t << 16 | d << 11); }
inline void seh(int d, int t) { w(0x7c000620u | t << 16 | d << 11); }
inline void mult(int s, int t) { rr(0x18, 0, s, t); }
inline void multu(int s, int t) { rr(0x19, 0, s, t); }
inline void mfhi(int d) { rr(0x10, d, 0, 0); }
inline void mflo(int d) { rr(0x12, d, 0, 0); }
inline void move(int d, int s) { if (d != s) addu(d, s, zero); }
inline void nop() { w(0); }
inline void j(const uint32_t *to) { w(0x08000000u | (uint32_t(uintptr_t(to)) >> 2 & 0x3ffffff)); }
inline void jal(const void *to) { w(0x0c000000u | (uint32_t(uintptr_t(to)) >> 2 & 0x3ffffff)); }
inline void done() { nop(); safe = p; }     // the delay slot, empty
inline void call(const void *to) { if (p > safe) { const uint32_t last = *--p; jal(to), w(last); } else jal(to), nop(); safe = p; }     // the instruction before goes into the delay slot
inline void jr(int s) { rr(8, 0, s, 0); }
void li(int t, uint32_t v)
{
	if (int32_t(v) >= -32768 && int32_t(v) < 32768) addiu(t, zero, int(v));
	else if (v < 65536) ori(t, zero, int(v));
	else { lui(t, int(v >> 16)); if (v & 0xffff) ori(t, t, int(v & 0xffff)); }
}
inline uint32_t *beq(int s, int t) { ri(4, t, s, 0); return p - 1; }
inline uint32_t *bne(int s, int t) { ri(5, t, s, 0); return p - 1; }
inline uint32_t *beql(int s, int t) { ri(20, t, s, 0); return p - 1; }
inline uint32_t *bnel(int s, int t) { ri(21, t, s, 0); return p - 1; }
inline uint32_t *blez(int s) { ri(6, 0, s, 0); return p - 1; }
inline void here(uint32_t *b) { *b = (*b & 0xffff0000u) | (uint32_t(p - b - 1) & 0xffff); }
inline void back_to(uint32_t *b, const uint32_t *to) { *b = (*b & 0xffff0000u) | (uint32_t(to - b - 1) & 0xffff); }

enum { FL = 68 * 4, CY = FL, OV = FL + 1, S = FL + 2, Z = FL + 3 };
enum { fCY = 1, fOV = 2, fS = 4, fZ = 8, ALL = 15 };
inline int rg(int n) { return n * 4; }

// ---- what the made code calls ----
extern "C" {
uint32_t jr8(uint32_t a) { return board->read8(a); }
uint32_t jr16(uint32_t a) { return board->read16(a); }
uint32_t jr32(uint32_t a) { if ((a & 0xfe0003) == 0xd80000) return board->copro_take(); return board->read32(a); }
void jw8(uint32_t a, uint32_t v) { board->write8(a, uint8_t(v)); }
void jw16(uint32_t a, uint32_t v) { board->write16(a, uint16_t(v)); }
void jw32(uint32_t a, uint32_t v) { if ((a & 0xfe0003) == 0xd80000) { board->copro_push(v); return; } board->write32(a, v); }
uint32_t jexec(uint32_t pc)              // MAME's handler; the address to go on at
{
	R[32] = pc;
	const uint32_t n = cpu->exec_handler();
	for (int i = 0; i < 4; i++) F[i] = F[i] ? 1 : 0;
	return n ? pc + n : R[32];
}
}
#define FLAG_CY F[0]
#define FLAG_OV F[1]
#define FLAG_S F[2]
#define FLAG_Z F[3]
template <int B> inline uint32_t szf(uint32_t v) { v &= uint32_t((1ull << B) - 1); FLAG_Z = v == 0; FLAG_S = v >> (B - 1) & 1; return v; }
template <int B> uint32_t h_shl(uint32_t v, uint32_t c)
{
	const int n = int8_t(c);
	FLAG_OV = 0;
	if (n > 0) { const uint64_t t = n < 64 ? uint64_t(v) << n : 0; FLAG_CY = t >> B & 1; return szf<B>(uint32_t(t)); }
	if (!n) { FLAG_CY = 0; return szf<B>(v); }
	FLAG_CY = -n - 1 < 32 ? v >> (-n - 1) & 1 : 0;
	return szf<B>(-n < 32 ? v >> -n : 0);
}
template <int B> uint32_t h_fallback_shift(uint32_t v, uint32_t c);
template <int B> uint32_t h_mul(uint32_t d, uint32_t s) { const uint32_t t = B == 8 ? uint32_t(int32_t(int8_t(d)) * int32_t(int8_t(s))) : uint32_t(int32_t(int16_t(d)) * int32_t(int16_t(s))); FLAG_OV = (t >> B) != 0; return szf<B>(t); }
template <int B> uint32_t h_mulu(uint32_t d, uint32_t s) { const uint32_t t = d * s; FLAG_OV = (t >> B) != 0; return szf<B>(t); }
template <int B> inline int32_t sx(uint32_t v) { return B == 32 ? int32_t(v) : B == 16 ? int16_t(v) : int8_t(v); }
template <int B> uint32_t h_div(uint32_t d, uint32_t s) { const bool o = d == uint32_t(1u << (B - 1)) && s == uint32_t((1ull << B) - 1); FLAG_OV = o; if (s && !o) d = uint32_t(sx<B>(d) / sx<B>(s)); return szf<B>(d); }
template <int B> uint32_t h_divu(uint32_t d, uint32_t s) { FLAG_OV = 0; if (s) d /= s; return szf<B>(d); }
template <int B> uint32_t h_rem(uint32_t d, uint32_t s) { FLAG_OV = 0; if (s) d = sx<B>(s) == -1 ? 0 : uint32_t(sx<B>(d) % sx<B>(s)); return szf<B>(d); }
template <int B> uint32_t h_remu(uint32_t d, uint32_t s) { FLAG_OV = 0; if (s) d %= s; return szf<B>(d); }
template <int B> uint32_t h_addc(uint32_t d, uint32_t s) { const uint64_t r = uint64_t(d) + s + (FLAG_CY ? 1 : 0); FLAG_CY = r >> B & 1; FLAG_OV = ((uint32_t(r) ^ s) & (uint32_t(r) ^ d)) >> (B - 1) & 1; return szf<B>(uint32_t(r)); }
template <int B> uint32_t h_subc(uint32_t d, uint32_t s) { const uint64_t r = uint64_t(d) - s - (FLAG_CY ? 1 : 0); FLAG_CY = r >> B & 1; FLAG_OV = ((d ^ s) & (d ^ uint32_t(r))) >> (B - 1) & 1; return szf<B>(uint32_t(r)); }
inline uint32_t fres(float f) { const uint32_t r = f2u(f); FLAG_OV = FLAG_CY = 0; FLAG_S = r >> 31; FLAG_Z = r == 0; return r; }
uint32_t h_addf(uint32_t d, uint32_t s) { return fres(u2f(d) + u2f(s)); }
uint32_t h_subf(uint32_t d, uint32_t s) { return fres(u2f(d) - u2f(s)); }
uint32_t h_mulf(uint32_t d, uint32_t s) { return fres(u2f(d) * u2f(s)); }
uint32_t h_divf(uint32_t d, uint32_t s) { return fres(u2f(d) / u2f(s)); }
uint32_t h_cmpf(uint32_t d, uint32_t s) { const float r = u2f(d) - u2f(s); FLAG_Z = r == 0; FLAG_S = r < 0; FLAG_OV = FLAG_CY = 0; return 0; }
uint32_t h_cvtws(uint32_t, uint32_t s) { const float f = float(int32_t(s)); const uint32_t r = f2u(f); FLAG_OV = 0; FLAG_CY = f < 0; FLAG_S = r >> 31; FLAG_Z = f == 0; return r; }
uint32_t h_cvtsw(uint32_t, uint32_t s)
{
	float f = u2f(s);
	if (!(fabsf(f) < 8388608.0f)) ;       // (whole already, or not a number)
	else {
		const float t = float(int32_t(f));
		switch (R[44] & 7) {
		case 0: f = fabsf(f - t) >= 0.5f ? t + (f < 0 ? -1.0f : 1.0f) : t; break;
		case 1: f = t > f ? t - 1 : t; break;
		case 2: f = t < f ? t + 1 : t; break;
		default: f = t;
		}
	}
	const uint32_t r = f >= -2147483648.0f && f < 2147483648.0f ? uint32_t(int32_t(f)) : f >= -9223372036854775808.0f && f < 9223372036854775808.0f ? uint32_t(int64_t(f)) : 0;
	FLAG_S = r >> 31;
	FLAG_OV = (FLAG_S && f >= 0.0f) || (!FLAG_S && f <= -1.0f);
	FLAG_Z = r == 0;
	return r;
}
typedef uint32_t (*helper)(uint32_t d, uint32_t s);

// ---- decoding ----
struct am { uint8_t kind; uint8_t len; int8_t base, index; int8_t step; bool deref; uint32_t disp, disp2; };
enum { REG, IMM, MEM, BAD };
uint8_t c8(uint32_t a) { a &= 0xffffff; const uint8_t *q = board->rd[a >> 16]; return q ? q[a] : 0xff; }
uint32_t c16(uint32_t a) { return c8(a) | uint32_t(c8(a + 1)) << 8; }
uint32_t c32(uint32_t a) { return c16(a) | c16(a + 2) << 16; }
uint32_t csx(uint32_t a, int n) { return n == 0 ? uint32_t(int32_t(int8_t(c8(a)))) : n == 1 ? uint32_t(int32_t(int16_t(c16(a)))) : c32(a); }

am decode_am(uint32_t pc, uint32_t a, bool m, int dim)
{
	am r{ BAD, 0, -1, -1, 0, false, 0, 0 };
	const uint8_t b = c8(a);
	const int n = b & 31, g = b >> 5;
	static const uint8_t bytes[3] = { 1, 2, 4 };
	const auto wide = [&](uint8_t v2, uint32_t at, int head) {    // the parts of group 7 (no base: PC or an address), for an index or without
		switch (v2 & 31) {
		case 16: case 17: case 18: r.kind = MEM, r.disp = pc + csx(at, v2 & 3), r.len = uint8_t(head + bytes[v2 & 3]); break;
		case 19: r.kind = MEM, r.disp = c32(at), r.len = uint8_t(head + 4); break;
		case 24: case 25: case 26: r.kind = MEM, r.deref = true, r.disp = pc + csx(at, v2 & 3), r.len = uint8_t(head + bytes[v2 & 3]); break;
		case 27: r.kind = MEM, r.deref = true, r.disp = c32(at), r.len = uint8_t(head + 4); break;
		case 28: case 29: case 30: r.kind = MEM, r.deref = true, r.disp = pc + csx(at, v2 & 3), r.disp2 = csx(at + bytes[v2 & 3], v2 & 3), r.len = uint8_t(head + 2 * bytes[v2 & 3]); break;
		}
	};
	if (!m) {
		if (g < 3) r.kind = MEM, r.base = int8_t(n), r.disp = csx(a + 1, g), r.len = uint8_t(1 + bytes[g]);
		else if (g == 3) r.kind = MEM, r.base = int8_t(n), r.len = 1;
		else if (g < 7) r.kind = MEM, r.base = int8_t(n), r.disp = csx(a + 1, g - 4), r.deref = true, r.len = uint8_t(1 + bytes[g - 4]);
		else if (n < 16) r.kind = IMM, r.disp = n & 15, r.len = 1;
		else if (n == 20) { if (dim < 3) r.kind = IMM, r.disp = dim == 0 ? c8(a + 1) : dim == 1 ? c16(a + 1) : c32(a + 1), r.len = uint8_t(1 + bytes[dim]); }
		else wide(uint8_t(n), a + 1, 1);
	} else if (g < 3) r.kind = MEM, r.base = int8_t(n), r.disp = csx(a + 1, g), r.deref = true, r.disp2 = csx(a + 1 + bytes[g], g), r.len = uint8_t(1 + 2 * bytes[g]);
	else if (g == 3) r.kind = REG, r.base = int8_t(n), r.len = 1;
	else if (g == 4) r.kind = MEM, r.base = int8_t(n), r.step = 1, r.len = 1;
	else if (g == 5) r.kind = MEM, r.base = int8_t(n), r.step = -1, r.len = 1;
	else if (g == 6) {
		const uint8_t b2 = c8(a + 1);
		const int n2 = b2 & 31, g2 = b2 >> 5;
		if (g2 < 3) r.kind = MEM, r.base = int8_t(n2), r.disp = csx(a + 2, g2), r.len = uint8_t(2 + bytes[g2]);
		else if (g2 == 3) r.kind = MEM, r.base = int8_t(n2), r.len = 2;
		else if (g2 < 7) r.kind = MEM, r.base = int8_t(n2), r.disp = csx(a + 2, g2 - 4), r.deref = true, r.len = uint8_t(2 + bytes[g2 - 4]);
		else if ((n2 & 16) && n2 < 28) wide(uint8_t(n2), a + 2, 2);
		r.index = int8_t(n);
	}
	return r;
}

enum kind : uint8_t {
	FALL, MOV, MOVEA, ADD, SUB, AND, OR, XOR, CMP, NOT, NEG, HELP, HELP1, TEST1, SET1, CLR1, NOT1, IN, OUT,
	INC, DEC, TEST, PUSH, POP, PREPARE, DISPOSE, NOP, JMP, JSR, BSR, RSR, RET, BCC, BR, DBCC, TB, FLOW, PSWOP, MULWS, MULWU
};
struct insn {
	uint32_t pc, len, target;
	kind k; uint8_t d1, d2;                // operand sizes 0-2
	bool sx, same;                         // MOV: sign-extend.  same: the first operand's register is read before the second's address
	uint8_t cc, reg;
	am a, b;
	helper h;
	uint8_t rd, wr;                        // flags read, written
};

struct opdesc { uint8_t op; kind k; uint8_t d1, d2; bool sx; helper h; uint8_t rd, wr; };
const opdesc table12[] = {
	{ 0x09, MOV, 0, 0 }, { 0x0a, MOV, 0, 1, true }, { 0x0b, MOV, 0, 1 }, { 0x0c, MOV, 0, 2, true }, { 0x0d, MOV, 0, 2 }, { 0x1b, MOV, 1, 1 }, { 0x1c, MOV, 1, 2, true }, { 0x1d, MOV, 1, 2 }, { 0x2d, MOV, 2, 2 },
	{ 0x40, MOVEA, 0, 2 }, { 0x42, MOVEA, 1, 2 }, { 0x44, MOVEA, 2, 2 },
	{ 0x20, IN, 0, 0 }, { 0x22, IN, 1, 1 }, { 0x24, IN, 2, 2 }, { 0x21, OUT, 0, 2 }, { 0x23, OUT, 1, 2 }, { 0x25, OUT, 2, 2 },
	{ 0x38, NOT, 0, 0, false, nullptr, 0, fOV | fS | fZ }, { 0x3a, NOT, 1, 1, false, nullptr, 0, fOV | fS | fZ }, { 0x3c, NOT, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0x39, NEG, 0, 0, false, nullptr, 0, ALL }, { 0x3b, NEG, 1, 1, false, nullptr, 0, ALL }, { 0x3d, NEG, 2, 2, false, nullptr, 0, ALL },
	{ 0x80, ADD, 0, 0, false, nullptr, 0, ALL }, { 0x82, ADD, 1, 1, false, nullptr, 0, ALL }, { 0x84, ADD, 2, 2, false, nullptr, 0, ALL },
	{ 0xa8, SUB, 0, 0, false, nullptr, 0, ALL }, { 0xaa, SUB, 1, 1, false, nullptr, 0, ALL }, { 0xac, SUB, 2, 2, false, nullptr, 0, ALL },
	{ 0xb8, CMP, 0, 0, false, nullptr, 0, ALL }, { 0xba, CMP, 1, 1, false, nullptr, 0, ALL }, { 0xbc, CMP, 2, 2, false, nullptr, 0, ALL },
	{ 0x88, OR, 0, 0, false, nullptr, 0, fOV | fS | fZ }, { 0x8a, OR, 1, 1, false, nullptr, 0, fOV | fS | fZ }, { 0x8c, OR, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0xa0, AND, 0, 0, false, nullptr, 0, fOV | fS | fZ }, { 0xa2, AND, 1, 1, false, nullptr, 0, fOV | fS | fZ }, { 0xa4, AND, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0xb0, XOR, 0, 0, false, nullptr, 0, fOV | fS | fZ }, { 0xb2, XOR, 1, 1, false, nullptr, 0, fOV | fS | fZ }, { 0xb4, XOR, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0x81, HELP, 0, 0, false, h_mul<8>, 0, fOV | fS | fZ }, { 0x83, HELP, 1, 1, false, h_mul<16>, 0, fOV | fS | fZ }, { 0x85, MULWS, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0x91, HELP, 0, 0, false, h_mulu<8>, 0, fOV | fS | fZ }, { 0x93, HELP, 1, 1, false, h_mulu<16>, 0, fOV | fS | fZ }, { 0x95, MULWU, 2, 2, false, nullptr, 0, fOV | fS | fZ },
	{ 0xa1, HELP, 0, 0, false, h_div<8>, 0, fOV | fS | fZ }, { 0xa3, HELP, 1, 1, false, h_div<16>, 0, fOV | fS | fZ }, { 0xa5, HELP, 2, 2, false, h_div<32>, 0, fOV | fS | fZ },
	{ 0xb1, HELP, 0, 0, false, h_divu<8>, 0, fOV | fS | fZ }, { 0xb3, HELP, 1, 1, false, h_divu<16>, 0, fOV | fS | fZ }, { 0xb5, HELP, 2, 2, false, h_divu<32>, 0, fOV | fS | fZ },
	{ 0x50, HELP, 0, 0, false, h_rem<8>, 0, fOV | fS | fZ }, { 0x52, HELP, 1, 1, false, h_rem<16>, 0, fOV | fS | fZ }, { 0x54, HELP, 2, 2, false, h_rem<32>, 0, fOV | fS | fZ },
	{ 0x51, HELP, 0, 0, false, h_remu<8>, 0, fOV | fS | fZ }, { 0x53, HELP, 1, 1, false, h_remu<16>, 0, fOV | fS | fZ }, { 0x55, HELP, 2, 2, false, h_remu<32>, 0, fOV | fS | fZ },
	{ 0x90, HELP, 0, 0, false, h_addc<8>, fCY, ALL }, { 0x92, HELP, 1, 1, false, h_addc<16>, fCY, ALL }, { 0x94, HELP, 2, 2, false, h_addc<32>, fCY, ALL },
	{ 0x98, HELP, 0, 0, false, h_subc<8>, fCY, ALL }, { 0x9a, HELP, 1, 1, false, h_subc<16>, fCY, ALL }, { 0x9c, HELP, 2, 2, false, h_subc<32>, fCY, ALL },
	{ 0xa9, HELP, 0, 0, false, h_shl<8>, 0, ALL }, { 0xab, HELP, 0, 1, false, h_shl<16>, 0, ALL }, { 0xad, HELP, 0, 2, false, h_shl<32>, 0, ALL },
	{ 0x87, TEST1, 2, 2, false, nullptr, 0, fCY | fZ }, { 0x97, SET1, 2, 2, false, nullptr, 0, fCY | fZ }, { 0xa7, CLR1, 2, 2, false, nullptr, 0, fCY | fZ }, { 0xb7, NOT1, 2, 2, false, nullptr, 0, fCY | fZ },
};
const opdesc *by_op[256];

// flags each condition reads: V NV L NL E NE NH H N P R - LT GE LE GT
const uint8_t cc_reads[16] = { fOV, fOV, fCY, fCY, fZ, fZ, fCY | fZ, fCY | fZ, fS, fS, 0, 0, fS | fOV, fS | fOV, fS | fOV | fZ, fS | fOV | fZ };

bool flow_op(uint8_t o) { return o == 0x49 || o == 0xc9 || o == 0xf8 || o == 0xf9 || o == 0x4b; }
bool psw_op(uint8_t o) { return o == 0x13 || o == 0x4a || o == 0xea || o == 0xeb || o == 0xfa || o == 0xfb || o == 0x01 || o == 0xfc || o == 0xfd || o == 0x12; }

insn decode(uint32_t pc)
{
	insn i{};
	i.pc = pc, i.len = 0, i.k = FLOW, i.rd = ALL, i.wr = 0;       // FLOW: MAME's handler, which also says where to go on
	const uint8_t o = c8(pc), f = c8(pc + 1);
	const auto set = [&](kind k, int len, uint8_t rd, uint8_t wr) { i.k = k, i.len = uint32_t(len), i.rd = rd, i.wr = wr; };
	if (psw_op(o)) { i.k = PSWOP; return i; }
	if (flow_op(o)) return i;
	if (const opdesc *d = by_op[o]) {
		i.d1 = d->d1, i.d2 = d->d2, i.sx = d->sx, i.h = d->h;
		const int s1 = d->d1, s2 = d->d2;
		am r{ REG, 0, int8_t(f & 31), -1, 0, false, 0, 0 };
		if (f & 0x80) i.a = decode_am(pc, pc + 2, f & 0x40, s1), i.b = decode_am(pc, pc + 2 + i.a.len, f & 0x20, s2);
		else if (f & 0x20) i.a = decode_am(pc, pc + 2, f & 0x40, s1), i.b = r;
		else i.a = r, i.b = decode_am(pc, pc + 2, f & 0x40, s2);
		if (i.a.kind == BAD || i.b.kind == BAD) return i;
		if ((d->k == MOVEA || d->k == IN) && i.a.kind != MEM) return i;
		if (d->k == OUT && i.b.kind != MEM) return i;
		if (i.b.kind == IMM && d->k != CMP && d->k != TEST1) return i;
		// (MAME reads a register second operand before the first one's address is worked out: it matters only when that steps the same register)
		if ((d->k == CMP || d->k == TEST1) && !(f & 0x80) && (f & 0x20) && i.a.step && i.a.base == (f & 31)) return i;
		set(d->k, 2 + i.a.len + i.b.len, d->rd, d->wr);
		return i;
	}
	if (o == 0x5c || o == 0x5f) {
		static const struct { uint8_t o, s; helper h; kind k; uint8_t wr; } fl[] = { { 0x5c, 0x18, h_addf, HELP, ALL }, { 0x5c, 0x19, h_subf, HELP, ALL }, { 0x5c, 0x1a, h_mulf, HELP, ALL }, { 0x5c, 0x1b, h_divf, HELP, ALL },
			{ 0x5c, 0x00, h_cmpf, CMP, ALL }, { 0x5c, 0x08, nullptr, MOV, 0 }, { 0x5f, 0x00, h_cvtws, HELP1, ALL }, { 0x5f, 0x01, h_cvtsw, HELP1, fOV | fS | fZ } };
		for (const auto &e : fl)
			if (e.o == o && e.s == (f & 31)) {
				i.a = decode_am(pc, pc + 2, f & 0x40, 2), i.b = decode_am(pc, pc + 2 + i.a.len, f & 0x20, 2);
				if (i.a.kind == BAD || i.b.kind == BAD || (i.b.kind == IMM && e.k != CMP)) return i;
				i.d1 = i.d2 = 2, i.sx = false, i.h = e.h;
				set(e.k, 2 + i.a.len + i.b.len, 0, e.wr);
				return i;
			}
		return i;
	}
	if (o >= 0x60 && o < 0x80) {
		const bool l = o >= 0x70;
		i.target = (pc + csx(pc + 1, l ? 1 : 0)) & 0xffffff, i.cc = o & 15;
		if (i.cc == 11) return i;
		set(i.cc == 10 ? BR : BCC, l ? 3 : 2, cc_reads[i.cc], 0);
		return i;
	}
	if (o == 0xc6 || o == 0xc7) {
		// DBcc's conditions in the numbering above; f>>5 = 5: C6 always, C7 TB
		static const uint8_t c6[8] = { 0, 2, 4, 6, 8, 10, 12, 14 }, c7[8] = { 1, 3, 5, 7, 9, 0, 13, 15 };
		i.reg = f & 31, i.target = (pc + csx(pc + 2, 1)) & 0xffffff;
		if (o == 0xc7 && f >> 5 == 5) { set(TB, 4, 0, 0); return i; }
		i.cc = o == 0xc6 ? c6[f >> 5] : c7[f >> 5];
		set(DBCC, 4, cc_reads[i.cc], 0);
		return i;
	}
	switch (o) {
	case 0x48: i.target = (pc + csx(pc + 1, 1)) & 0xffffff; set(BSR, 3, 0, 0); return i;
	case 0xca: set(RSR, 1, 0, 0); return i;
	case 0xcd: case 0x00: set(NOP, 1, 0, 0); return i;
	case 0xcc: set(DISPOSE, 1, 0, 0); return i;
	}
	if (o >= 0xd0) {
		const bool m = o & 1;
		static const kind ks[24] = { DEC, DEC, DEC, JMP, INC, INC, INC, PREPARE, FALL, RET, FALL, POP, JSR, FLOW, FALL, PUSH, TEST, TEST, TEST, FALL, FLOW, FLOW, FLOW, FLOW };
		static const uint8_t ds[24] = { 0, 1, 2, 0, 0, 1, 2, 2, 0, 2, 2, 2, 0, 1, 2, 2, 0, 1, 2, 2, 0, 1, 2, 2 };
		const int q = (o - 0xd0) >> 1;
		const kind k = ks[q];
		if (k == FLOW) return i;
		i.d1 = i.d2 = ds[q], i.a = decode_am(pc, pc + 1, m, i.d1);
		if (i.a.kind == BAD) return i;
		if ((k == DEC || k == INC || k == POP) && i.a.kind == IMM) return i;
		if ((k == JMP || k == JSR) && i.a.kind != MEM) return i;
		set(k, 1 + i.a.len, k == FALL ? ALL : 0, k == DEC || k == INC || k == TEST ? ALL : 0);
		return i;
	}
	return i;
}

// Which flags the code at pc reads before writing them
uint8_t needed(uint32_t pc, int depth)
{
	if (all_flags) return ALL;
	uint8_t live = ALL, need = 0;
	for (int n = 0; n < 8 && live; n++) {
		const insn i = decode(pc);
		need |= i.rd & live;
		live &= uint8_t(~i.rd);
		live &= uint8_t(~i.wr);
		if (!live) break;
		if (i.k == FLOW || i.k == PSWOP || i.k == JMP || i.k == JSR || i.k == RSR || i.k == RET || !i.len) return need | live;
		if (i.k == BCC || i.k == DBCC || i.k == TB) { if (depth <= 0) return need | live; need |= needed(i.target, depth - 1) & live; }
		if (i.k == BR || i.k == BSR) { pc = i.target; continue; }
		pc += i.len;
	}
	return need | live;
}

// ---- making the code ----
struct side { uint32_t *from; uint32_t target; int count; bool idle; };
side sides[128]; int n_side;
uint8_t need;                             // of the instruction being made

bool fixed_page(uint32_t a) { const unsigned g = a >> 16 & 0xff; return (g >= 0x20 && g < 0x30) || g >= 0xfc || g == 0x40 || (g >= 0x50 && g < 0x54) || g == 0x70 || (g >= 0x78 && g < 0x80); }

struct where { bool k; uint32_t v; };    // an address: known, or in a0

void load(int size, where e)              // v0 = the value there
{
	if (e.k && fixed_page(e.v) && board->rd[e.v >> 16 & 0xff]) {
		const uint32_t h = uint32_t(uintptr_t(board->rd[e.v >> 16 & 0xff])) + (e.v & 0xffffff), hi = (h + 0x8000) >> 16;
		const int lo = int16_t(h);
		lui(t0, int(hi));
		if (size == 0) lbu(v0, lo, t0);
		else if (size == 1 && !(h & 1)) lhu(v0, lo, t0);
		else if (size == 2 && !(h & 3)) lw(v0, lo, t0);
		else { addiu(t0, t0, lo); if (size == 1) lbu(v0, 0, t0), lbu(t1, 1, t0), ins(v0, t1, 8, 8); else lwr(v0, 0, t0), lwl(v0, 3, t0); }
		return;
	}
	if (e.k) li(a0, e.v & 0xffffff);
	call(code_rd[size]);
}

void store(int size, where e)              // a1 to there
{
	if (e.k && fixed_page(e.v) && board->wr[e.v >> 16 & 0xff]) {
		const uint32_t h = uint32_t(uintptr_t(board->wr[e.v >> 16 & 0xff])) + (e.v & 0xffffff), hi = (h + 0x8000) >> 16;
		const int lo = int16_t(h);
		lui(t0, int(hi));
		if (size == 0) sb(a1, lo, t0);
		else if (size == 1 && !(h & 1)) sh(a1, lo, t0);
		else if (size == 2 && !(h & 3)) sw(a1, lo, t0);
		else { addiu(t0, t0, lo); if (size == 1) sb(a1, 0, t0), srl(t1, a1, 8), sb(t1, 1, t0); else swr(a1, 0, t0), swl(a1, 3, t0); }
		return;
	}
	if (e.k) li(a0, e.v & 0xffffff);
	call(code_wr[size]);
}

void add_index(const am &m, int dim) { if (m.index >= 0) { lw(t0, rg(m.index), s0); if (dim) sll(t0, t0, dim); addu(a0, a0, t0); } }
void add_k(int r, uint32_t k) { if (!k) return; if (int32_t(k) >= -32768 && int32_t(k) < 32768) addiu(r, r, int(k)); else li(t0, k), addu(r, r, t0); }

where address(const am &m, int dim)        // steps the register too
{
	if (m.step) {
		lw(a0, rg(m.base), s0);
		if (m.step > 0) addiu(t0, a0, 1 << dim), sw(t0, rg(m.base), s0);
		else addiu(a0, a0, -(1 << dim)), sw(a0, rg(m.base), s0);
		return { false, 0 };
	}
	if (m.base < 0) {
		if (!m.deref) {
			if (m.index < 0) return { true, m.disp };
			li(a0, m.disp);
			add_index(m, dim);
			return { false, 0 };
		}
		load(2, { true, m.disp });
	} else {
		lw(a0, rg(m.base), s0);
		add_k(a0, m.disp);
		if (!m.deref) { add_index(m, dim); return { false, 0 }; }
		load(2, { false, 0 });
	}
	move(a0, v0);
	add_k(a0, m.disp2);
	add_index(m, dim);
	return { false, 0 };
}

struct val { bool k; uint32_t v; int r; };
void reg_load(int d, int n, int size) { if (size == 0) lbu(d, rg(n), s0); else if (size == 1) lhu(d, rg(n), s0); else lw(d, rg(n), s0); }
void reg_store(int v, int n, int size) { if (size == 0) sb(v, rg(n), s0); else if (size == 1) sh(v, rg(n), s0); else sw(v, rg(n), s0); }

val read(const am &m, int size, int dst)
{
	if (m.kind == IMM) return { true, m.disp, 0 };
	if (m.kind == REG) { reg_load(dst, m.base, size); return { false, 0, dst }; }
	load(size, address(m, size));
	move(dst, v0);
	return { false, 0, dst };
}
int inreg(val v, int r) { if (!v.k) return v.r; if (!v.v) return zero; li(r, v.v); return r; }

void write(const am &m, int size, val v)
{
	if (m.kind == REG) { reg_store(inreg(v, t2), m.base, size); return; }
	const where e = address(m, size);
	move(a1, inreg(v, a1));
	store(size, e);
}

void put(int r, int flag) { sb(r, flag, s0); }
void flags_sz(int r, int size)             // of the value in r (its upper bits may be anything)
{
	if (need & fS) {
		if (size == 2) srl(t0, r, 31); else ext(t0, r, size ? 15 : 7, 1);
		put(t0, S);
	}
	if (need & fZ) {
		if (size == 2) sltiu(t0, r, 1); else andi(t0, r, size ? 0xffff : 0xff), sltiu(t0, t0, 1);
		put(t0, Z);
	}
}

// v1 = v0 op b, with the flags
void alu(kind k, val b, int size)
{
	const int bits = 8 << size;
	const bool small = b.k && (k == ADD ? b.v < 32768 : k == SUB || k == CMP ? b.v <= 32768 : b.v < 65536) && !((k == ADD || k == SUB || k == CMP) && (need & fOV));
	int br = zero;
	if (!small) br = inreg(b, t2);
	switch (k) {
	case ADD:
		if (small) addiu(v1, v0, int(b.v)); else addu(v1, v0, br);
		if (need & fCY) { if (size == 2) sltu(t0, v1, v0); else ext(t0, v1, bits, 1); put(t0, CY); }
		if (need & fOV) { xor_(t0, v1, br), xor_(t1, v1, v0), and_(t0, t0, t1); if (size == 2) srl(t0, t0, 31); else ext(t0, t0, bits - 1, 1); put(t0, OV); }
		break;
	case SUB: case CMP:
		if (small) addiu(v1, v0, -int(b.v)); else subu(v1, v0, br);
		if (need & fCY) {
			if (size == 2) { if (small) { if (b.v < 32768) sltiu(t0, v0, int(b.v)); else ori(t0, zero, int(b.v)), sltu(t0, v0, t0); } else sltu(t0, v0, br); }
			else ext(t0, v1, bits, 1);
			put(t0, CY);
		}
		if (need & fOV) { xor_(t0, v0, br), xor_(t1, v0, v1), and_(t0, t0, t1); if (size == 2) srl(t0, t0, 31); else ext(t0, t0, bits - 1, 1); put(t0, OV); }
		break;
	case AND: if (small) andi(v1, v0, int(b.v)); else and_(v1, v0, br); if (need & fOV) put(zero, OV); break;
	case OR: if (small) ori(v1, v0, int(b.v)); else or_(v1, v0, br); if (need & fOV) put(zero, OV); break;
	case XOR: if (small) xori(v1, v0, int(b.v)); else xor_(v1, v0, br); if (need & fOV) put(zero, OV); break;
	default: break;
	}
	flags_sz(v1, size);
}

// A shift left or right by a known count
void shift(int n, int size)
{
	const int bits = 8 << size;
	if (need & fOV) put(zero, OV);
	if (!n) { if (need & fCY) put(zero, CY); move(v1, v0); }
	else if (n > 0) {
		if (need & fCY) { if (bits - n >= 0) ext(t0, v0, bits - n, 1), put(t0, CY); else put(zero, CY); }
		if (n < 32) sll(v1, v0, n); else move(v1, zero);
	} else {
		if (need & fCY) { if (-n - 1 < bits) ext(t0, v0, -n - 1, 1), put(t0, CY); else put(zero, CY); }
		if (-n < 32) srl(v1, v0, -n); else move(v1, zero);
	}
	flags_sz(v1, size);
}

void push(int r) { lw(a0, rg(31), s0), addiu(a0, a0, -4), sw(a0, rg(31), s0); move(a1, r); store(2, { false, 0 }); }
void pop() { lw(a0, rg(31), s0), addiu(t0, a0, 4), sw(t0, rg(31), s0); load(2, { false, 0 }); }      // to v0

int condition(int cc)                       // t0 != 0 (even) or == 0 (odd) when it holds
{
	switch (cc >> 1) {
	case 0: lbu(t0, OV, s0); break;
	case 1: lbu(t0, CY, s0); break;
	case 2: lbu(t0, Z, s0); break;
	case 3: lbu(t0, CY, s0), lbu(t1, Z, s0), or_(t0, t0, t1); break;
	case 4: lbu(t0, S, s0); break;
	case 6: lbu(t0, S, s0), lbu(t1, OV, s0), xor_(t0, t0, t1); break;
	case 7: lbu(t0, S, s0), lbu(t1, OV, s0), lbu(t2, Z, s0), xor_(t0, t0, t1), or_(t0, t0, t2); break;
	}
	return cc & 1;
}

void leave(uint32_t target, int count)      // to the target's code: now, or when it is made
{
	const uint32_t less = 0x24000000u | s4 << 21 | s4 << 16 | (uint32_t(-8 * count) & 0xffff);       // (addiu s4, s4, -8 * count)
	if (uint32_t *c = find(target)) { j(c), w(less), safe = p; return; }
	link_node *l = make<link_node>();
	l->pc = target, l->at = p, l->next = links[target & (NB - 1)], links[target & (NB - 1)] = l;
	uint32_t *stub = p + 2;
	j(stub), w(less);
	li(v0, target), j(code_exit), done();
}
void leave_dynamic(int count, bool look_first) { j(look_first ? code_exit : code_disp), addiu(s4, s4, -8 * count), safe = p; }   // to the address in v0
// a taken branch: straight to the target's code when that is near, or to a jump after the block
void side_exit(bool when_zero, int r, uint32_t target, int count, bool idle)
{
	uint32_t *c = idle ? nullptr : find(target);
	if (c && p - c < 32000 && c - p < 32000) { uint32_t *b = when_zero ? beql(r, zero) : bnel(r, zero); back_to(b, c); addiu(s4, s4, -8 * count); safe = p; return; }
	sides[n_side++] = { when_zero ? beq(r, zero) : bne(r, zero), target, count, idle };
	done();
}

insn list[64];
uint8_t want[64];

uint32_t *translate(uint32_t start)
{
	if (p + 16384 > buf_end) { fprintf(stderr, "jit: no room\n"); abort(); }
	// ---- the instructions
	int n = 0;
	uint32_t pc = start;
	bool ends = false;                      // the last one goes elsewhere by itself
	while (n < 60) {
		if (n && (find(pc) || pc == start)) break;
		bool seen = false;
		for (int i = 0; i < n; i++) seen |= list[i].pc == pc;
		if (seen) break;
		insn &i = list[n] = decode(pc);
		n++;
		if (i.k == FLOW || i.k == PSWOP || i.k == JMP || i.k == JSR || i.k == RSR || i.k == RET || i.k == BSR) { ends = true; break; }
		if (i.k == BR) { pc = i.target; continue; }
		pc += i.len;
	}
	// ---- the flags each must leave behind
	uint8_t live = ends ? ALL : needed(pc, 2);
	if (ends && list[n - 1].k == BSR) live = needed(list[n - 1].target, 2);
	for (int i = n - 1; i >= 0; i--) {
		const insn &q = list[i];
		if (q.k == BCC || q.k == DBCC || q.k == TB) live |= needed(q.target, 2);
		want[i] = live & q.wr;
		live = uint8_t((live & ~q.wr) | q.rd);
	}
	// ---- a loop that waits: only reads of RAM and tests, back to its start
	bool pure = !no_idle_skip;
	for (int i = 0; i < n; i++) {
		const insn &q = list[i];
		const auto quiet = [&](const am &m) { return m.kind != MEM || (m.base < 0 && m.index < 0 && !m.deref && fixed_page(m.disp)); };
		if (q.k == BCC && q.target == start) break;
		if (!((q.k == MOV && q.b.kind == REG && quiet(q.a)) || (q.k == TEST1 && quiet(q.a) && quiet(q.b)) || (q.k == TEST && quiet(q.a)) || (q.k == CMP && !q.h && quiet(q.a) && quiet(q.b)) || q.k == NOP)) { pure = false; break; }
		if (i == n - 1) pure = false;
	}
	if (pure) { // (a register the loop reads must be one it has set itself)
		uint32_t set = 0;
		for (int i = 0; i < n && list[i].k != BCC; i++) {
			const insn &q = list[i];
			if (q.a.kind == REG && !(set >> q.a.base & 1)) pure = false;
			if (q.k != TEST && q.k != NOP && q.b.kind == REG) { if (q.k == MOV) set |= 1u << q.b.base; else if (!(set >> q.b.base & 1)) pure = false; }
		}
	}

	uint32_t *code = p;
	map_node *mn = make<map_node>();
	mn->pc = start, mn->code = code, mn->next = blocks[start & (NB - 1)], blocks[start & (NB - 1)] = mn;
	n_side = 0;
	uint32_t *const stop = blez(s4);
	done();
	st.blocks++, st.insns += uint32_t(n);
	const val k0v = { true, 0, 0 }; (void)k0v;

	for (int x = 0; x < n; x++) {
		const insn &i = list[x];
		need = want[x];
		const int count = x + 1;
		switch (i.k) {
		case MOV: {
			// (the value waits in a1 when the way to its place calls nothing)
			const bool stay = i.b.kind == MEM && i.b.deref;
			val v = read(i.a, i.d1, i.b.kind == REG ? v0 : stay ? s5 : a1);
			if (i.sx) {
				if (v.k) v.v = i.d1 ? uint32_t(int32_t(int16_t(v.v))) : uint32_t(int32_t(int8_t(v.v)));
				else if (i.d1) seh(v.r, v.r); else seb(v.r, v.r);
			}
			write(i.b, i.d2, v);
			break;
		}
		case MOVEA: {
			const where e = address(i.a, i.d1);
			val v{ e.k, e.v, a0 };
			if (!e.k && i.b.kind == MEM) { const int r = i.b.deref ? int(s5) : int(a1); move(r, a0); v.r = r; }
			write(i.b, 2, v);
			break;
		}
		case IN: {
			load(i.d1, address(i.a, i.d1));
			val v{ false, 0, v0 };
			if (i.b.kind == MEM) { const int r = i.b.deref ? int(s5) : int(a1); move(r, v0); v.r = r; }
			write(i.b, i.d1, v);
			break;
		}
		case OUT: {
			val v = read(i.a, i.d1, i.b.deref ? int(s5) : int(a1));
			const where e = address(i.b, 2);
			move(a1, inreg(v, a1));
			store(i.d1, e);
			break;
		}
		case ADD: case SUB: case AND: case OR: case XOR: case HELP: case MULWS: case MULWU: case SET1: case CLR1: case NOT1: {
			val v = read(i.a, i.d1, s5);
			where e{ true, 0 };
			if (i.b.kind == REG) reg_load(v0, i.b.base, i.d2);
			else { e = address(i.b, i.d2); if (!e.k) move(s6, a0); load(i.d2, e); }
			int res = v1;
			if (i.k == HELP) {
				if (v.k && (i.h == h_shl<8> || i.h == h_shl<16> || i.h == h_shl<32>)) shift(int8_t(v.v), i.d2);
				else { move(a0, v0); move(a1, inreg(v, a1)); call((void *)i.h); res = v0; }
			} else if (i.k == MULWS || i.k == MULWU) {
				const int b = inreg(v, t2);
				if (i.k == MULWS) mult(v0, b); else multu(v0, b);
				mflo(v1);
				if (need & fOV) mfhi(t0), sltu(t0, zero, t0), put(t0, OV);
				flags_sz(v1, 2);
			} else if (i.k == SET1 || i.k == CLR1 || i.k == NOT1) {
				if (v.k) ext(t0, v0, int(v.v & 31), 1); else srlv(t0, v0, v.r), andi(t0, t0, 1);
				if (need & fCY) put(t0, CY);
				if (need & fZ) xori(t0, t0, 1), put(t0, Z);
				if (v.k) li(t1, 1u << (v.v & 31)); else addiu(t1, zero, 1), sllv(t1, t1, v.r);
				if (i.k == SET1) or_(v1, v0, t1); else if (i.k == NOT1) xor_(v1, v0, t1); else nor(t1, t1, zero), and_(v1, v0, t1);
			} else alu(i.k, v, i.d2);
			if (i.b.kind == REG) reg_store(res, i.b.base, i.d2);
			else { move(a1, res); if (!e.k) move(a0, s6); store(i.d2, e); }
			break;
		}
		case CMP: case TEST1: {
			val v = read(i.a, i.d1, s5);
			val u = read(i.b, i.d2, v0);
			if (u.k) li(v0, u.v);
			if (i.h) { move(a0, v0); move(a1, inreg(v, a1)); call((void *)i.h); }
			else if (i.k == CMP) alu(CMP, v, i.d2);
			else {
				if (v.k) ext(t0, v0, int(v.v & 31), 1); else srlv(t0, v0, v.r), andi(t0, t0, 1);
				if (need & fCY) put(t0, CY);
				if (need & fZ) xori(t0, t0, 1), put(t0, Z);
			}
			break;
		}
		case HELP1: {
			val v = read(i.a, i.d1, a1);
			move(a1, inreg(v, a1));
			call((void *)i.h);
			if (i.b.kind == MEM) move(s5, v0);
			write(i.b, i.d2, { false, 0, i.b.kind == MEM ? int(s5) : int(v0) });
			break;
		}
		case NOT: case NEG: {
			val v = read(i.a, i.d1, s7);
			if (i.k == NOT) { nor(v1, inreg(v, t2), zero); if (need & fOV) put(zero, OV); flags_sz(v1, i.d1); }
			else {
				// 0 - it; MAME then sets CY when the result is not 0
				move(v0, zero);
				const uint8_t all = need;
				need = all & ~fCY;
				alu(SUB, v, i.d1);
				need = all;
				if (need & fCY) { if (i.d1 == 2) sltu(t0, zero, v1); else andi(t0, v1, i.d1 ? 0xffff : 0xff), sltu(t0, zero, t0); put(t0, CY); }
			}
			move(s7, v1);
			write(i.b, i.d1, { false, 0, s7 });
			break;
		}
		case INC: case DEC: {
			where e{ true, 0 };
			if (i.a.kind == REG) reg_load(v0, i.a.base, i.d1);
			else { e = address(i.a, i.d1); if (!e.k) move(s6, a0); load(i.d1, e); }
			alu(i.k == INC ? ADD : SUB, { true, 1, 0 }, i.d1);
			if (i.a.kind == REG) reg_store(v1, i.a.base, i.d1);
			else { move(a1, v1); if (!e.k) move(a0, s6); store(i.d1, e); }
			break;
		}
		case TEST: {
			val v = read(i.a, i.d1, v0);
			if (v.k) li(v0, v.v);
			if (need & fCY) put(zero, CY);
			if (need & fOV) put(zero, OV);
			flags_sz(v0, i.d1);
			break;
		}
		case PUSH: { val v = read(i.a, 2, s5); push(inreg(v, s5)); break; }
		case POP: pop(); if (i.a.kind == MEM) move(s5, v0); write(i.a, 2, { false, 0, i.a.kind == MEM ? int(s5) : int(v0) }); break;
		case PREPARE: {
			val v = read(i.a, 2, s5);
			lw(a1, rg(30), s0), push(a1);
			lw(t0, rg(31), s0), sw(t0, rg(30), s0);
			const int r = inreg(v, s5);
			subu(t0, t0, r), sw(t0, rg(31), s0);
			break;
		}
		case DISPOSE: lw(t0, rg(30), s0), sw(t0, rg(31), s0), pop(), sw(v0, rg(30), s0); break;
		case NOP: break;
		case FALL: st.fallback++; li(a0, i.pc), call(code_exec); break;
		case FLOW: st.fallback++; li(a0, i.pc), call(code_exec); leave_dynamic(count, false); break;
		case PSWOP: li(a0, i.pc), call(code_exec); leave_dynamic(count, true); break;
		case JMP: { const where e = address(i.a, 0); if (e.k) leave(e.v & 0xffffff, count); else move(v0, a0), leave_dynamic(count, false); break; }
		case JSR: {
			const where e = address(i.a, 0);
			if (!e.k) move(s5, a0);
			li(a1, i.pc + i.len), push(a1);
			if (e.k) leave(e.v & 0xffffff, count); else move(v0, s5), leave_dynamic(count, false);
			break;
		}
		case BSR: li(a1, i.pc + 3), push(a1), leave(i.target, count); break;
		case RSR: pop(), leave_dynamic(count, false); break;
		case RET: {
			val v = read(i.a, 2, s5);
			pop(), move(s6, v0), pop(), sw(v0, rg(29), s0);
			lw(t0, rg(31), s0), addu(t0, t0, inreg(v, s5)), sw(t0, rg(31), s0);
			move(v0, s6), leave_dynamic(count, false);
			break;
		}
		case BR: break;
		case BCC: {
			const int odd = condition(i.cc);
			side_exit(odd, t0, i.target, count, pure && i.target == start);
			break;
		}
		case DBCC: {
			lw(t3, rg(i.reg), s0), addiu(t3, t3, -1), sw(t3, rg(i.reg), s0);
			if (i.cc != 10) {
				const int odd = condition(i.cc);
				if (odd) sltiu(t0, t0, 1); else sltu(t0, zero, t0);
				sltu(t3, zero, t3), and_(t3, t3, t0);
			}
			side_exit(false, t3, i.target, count, false);
			break;
		}
		case TB: lw(t0, rg(i.reg), s0); side_exit(true, t0, i.target, count, false); break;
		}
	}
	if (!ends) leave(pc, n);
	for (int i = 0; i < n_side; i++) {
		here(sides[i].from);
		safe = p;
		if (sides[i].idle) { li(v0, sides[i].target), j(code_exit), move(s4, zero); }
		else leave(sides[i].target, sides[i].count);
	}
	here(stop);
	li(v0, start), j(code_exit), done();
	// ---- the jumps that waited for it
	for (link_node **q = &links[start & (NB - 1)]; *q;) {
		link_node *l = *q;
		if (l->pc != start) { q = &l->next; continue; }
		*l->at = 0x08000000u | (uint32_t(uintptr_t(code)) >> 2 & 0x3ffffff);
#ifdef __PSP__
		sceKernelDcacheWritebackRange(l->at, 4), sceKernelIcacheInvalidateRange(l->at, 4);
#endif
		*q = l->next;
	}
	st.bytes = uint32_t(uintptr_t(p) - uintptr_t(buf));
#ifdef __PSP__
	{ const uint32_t a = uint32_t(code) & ~63u, e = (uint32_t(p) + 63) & ~63u; sceKernelDcacheWritebackRange((void *)a, e - a), sceKernelIcacheInvalidateRange((void *)a, e - a); }
#elif defined(__mips__)
	__builtin___clear_cache(reinterpret_cast<char *>(code), reinterpret_cast<char *>(p));
#endif
	return code;
}

void start_code()
{
	for (const opdesc &d : table12) by_op[d.op] = &d;
	code_bytes = store::small ? CODE_BYTES_SMALL : CODE_BYTES;
#ifdef __PSP__
	if (!room) room = static_cast<uint32_t *>(memalign(64, code_bytes));
#endif
	buf = room;
#ifdef VF_LOCKSTEP
	mprotect(reinterpret_cast<void *>(uintptr_t(room) & ~4095u), sizeof room + 8192, PROT_READ | PROT_WRITE | PROT_EXEC);
#endif
	p = buf, buf_end = buf + code_bytes / 4;
	memset(blocks, 0, sizeof blocks), memset(links, 0, sizeof links), memset(&ctx, 0, sizeof ctx);
	for (entry &e : ctx.hash) e.pc = ~0u;
	st = {};
	code_enter = reinterpret_cast<void (*)(uint32_t *)>(p);
	addiu(sp, sp, -72);
	for (int i = 0; i < 8; i++) sw(s0 + i, 24 + 4 * i, sp);
	sw(fp, 56, sp), sw(ra, 60, sp);
	li(s0, uint32_t(uintptr_t(R))), li(s1, uint32_t(uintptr_t(&ctx))), li(s2, uint32_t(uintptr_t(board->rd))), li(s3, uint32_t(uintptr_t(board->wr)));
	jr(a0), lw(s4, 0, s1);
	code_exit = p;                         // v0: where the V60 goes on
	sw(v0, rg(32), s0), sw(s4, 0, s1);
	for (int i = 0; i < 8; i++) lw(s0 + i, 24 + 4 * i, sp);
	lw(fp, 56, sp), lw(ra, 60, sp);
	jr(ra), addiu(sp, sp, 72);
	code_disp = p;                         // to the code of the address in v0, if it is at hand
	srl(t0, v0, 11), xor_(t0, t0, v0), andi(t0, t0, HASH - 1), sll(t0, t0, 3), addu(t0, t0, s1);
	lw(t1, int(offsetof(context, hash)), t0);
	{ uint32_t *b = bne(t1, v0); lw(t2, int(offsetof(context, hash)) + 4, t0); jr(t2), nop(); back_to(b, code_exit); }
	// ---- the shared pieces: a0 the address (v0 the value read, a1 the one to write). Memory at once, the rest by the board
	uint32_t *const after = p;             // back from the board: was an interrupt raised? Then stop at the end of the block
	{ lw(t0, 8, s1); uint32_t *b = beq(t0, zero); nop(); sw(s4, 4, s1), move(s4, zero), sw(zero, 8, s1); here(b); jr(fp), nop(); }
	const auto board_call = [&](const void *fn) { move(fp, ra), jal(fn), nop(), j(after), nop(); };
	static const void *const rf[3] = { (void *)jr8, (void *)jr16, (void *)jr32 }, *const wf[3] = { (void *)jw8, (void *)jw16, (void *)jw32 };
	const auto line = [&] { while (uintptr_t(p) & 63) nop(); };
	line();
	for (int n = 2; n >= 0; n--)
		for (int q = 0; q < 2; q++) {
			(q ? code_wr : code_rd)[n] = p;
			srl(t0, a0, 14), andi(t0, t0, 0x3fc), addu(t0, t0, q ? int(s3) : int(s2)), lw(t0, 0, t0), ext(t1, a0, 0, 24);
			uint32_t *b = beq(t0, zero);
			addu(t0, t0, t1);
			if (!q) {
				if (n == 2) lwr(v0, 0, t0), jr(ra), lwl(v0, 3, t0);
				else if (n == 1) lbu(v0, 0, t0), lbu(t1, 1, t0), jr(ra), ins(v0, t1, 8, 8);
				else jr(ra), lbu(v0, 0, t0);
			} else {
				if (n == 2) swr(a1, 0, t0), jr(ra), swl(a1, 3, t0);
				else if (n == 1) sb(a1, 0, t0), srl(t1, a1, 8), jr(ra), sb(t1, 1, t0);
				else jr(ra), sb(a1, 0, t0);
			}
			here(b);
			board_call((q ? wf : rf)[n]);
		}
	code_exec = p;
	board_call((void *)jexec);
	line();
#ifdef __PSP__
	sceKernelDcacheWritebackAll(), sceKernelIcacheInvalidateAll();
#elif defined(__mips__)
	__builtin___clear_cache(reinterpret_cast<char *>(buf), reinterpret_cast<char *>(p));
#endif
}

} // namespace

void attach(model1 &m) { board = &m, cpu = &m.m_maincpu, R = cpu->reg_ptr(), F = cpu->flags_ptr(); }
void reset() { start_code(); }

void look()
{
	if (interpret) return;
	if (ctx.inside) ctx.force = 1;
}

uint32_t flags_used(uint32_t pc) { return needed(pc, 2); }
void hint(uint32_t pc) { if (in_rom(pc) && !find(pc) && decode(pc).k != FLOW) translate(pc); }

void run(int n)
{
	if (interpret) { cpu->run(n); return; }
	ctx.cyc += n;
	while (ctx.cyc > 0) {
		if (p + 32768 > buf_end) {           // full: from the beginning again
			const int left = ctx.cyc;
			start_code(), ctx.cyc = left;
		}
		if (cpu->irq_line_up()) {
			R[32] &= 0xffffff;
			const bool t = cpu->service_irq();
			for (int i = 0; i < 4; i++) F[i] = F[i] ? 1 : 0;
			if (on_segment) on_segment(0, t);
		}
		const uint32_t pc = R[32] &= 0xffffff;
		if (!in_rom(pc)) {                  // (never seen: code elsewhere)
			R[32] = jexec(pc), ctx.cyc -= 8;
			if (on_segment) on_segment(1, false);
			continue;
		}
		entry &e = ctx.hash[slot(pc)];
		if (e.pc != pc) {
			uint32_t *c = find(pc);
			if (!c) c = translate(pc);
			e.pc = pc, e.code = c;
		}
		const int was = ctx.cyc;
		ctx.stolen = ctx.force = 0, ctx.inside = 1;
		code_enter(e.code);
		ctx.inside = 0, ctx.cyc += ctx.stolen;
		if (on_segment) on_segment(uint32_t(was - ctx.cyc) / 8, false);
	}
}

} // namespace jit
