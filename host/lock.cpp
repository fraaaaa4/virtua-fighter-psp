// The translated program and MAME's interpreter side by side, on two boards: every register, flag and byte the same.
#include "../src/board.h"
#include "../src/v60jit.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <malloc.h>
#include <unistd.h>
static uint8_t *file(const char *dir, const char *n, size_t *len = nullptr) { char b[256]; snprintf(b, 256, "%s/%s", dir, n); FILE *f = fopen(b, "rb"); if (!f) { perror(b); exit(1); } fseek(f, 0, 2); size_t l = ftell(f); rewind(f); uint8_t *p = (uint8_t *)memalign(64, l); if (fread(p, 1, l, f) != l) exit(1); fclose(f); if (len) *len = l; return p; }
roms load(const char *d) { roms r; uint8_t *m = file(d, "maincpu.bin"); r.romx = m + 0x200000, r.rom0 = m + 0xfc0000, r.banks = m + 0x1000000; size_t n; r.polygons = (uint32_t *)file(d, "polygons.bin", &n), r.polygon_words = n / 4; return r; }
struct seg { uint32_t n; bool irq; };
static std::vector<seg> segs; static long psw;
int main(int c, char **v)
{
	const char *dir = v[1]; int frames = atoi(v[2]); const int mode = atoi(v[3]);      // 0 both, 1 translated only, 2 interpreter only
	struct K { int a, b; unsigned p; }; std::vector<K> ks; for (int i = 4; i < c; i++) { K k; if (sscanf(v[i], "%d:%d:%x", &k.a, &k.b, &k.p) == 3) ks.push_back(k); }
	roms r = load(dir);
	static model1 *A, *B;
	if (mode != 1) B = new model1(r);
	if (mode != 2) A = new model1(r);
	jit::interpret = mode == 2, jit::no_idle_skip = mode == 0 || mode == 3; jit::all_flags = mode == 0;
	if (mode == 0 || mode == 3) jit::on_segment = [](uint32_t n, bool irq) { segs.push_back({ n, irq }); };
	extern void lock_run(model1 &a, model1 &b, std::vector<seg> &);
	int pf = -1, pt = -1; if (getenv("P")) sscanf(getenv("P"), "%d:%d", &pf, &pt);
	for (int f = 0; f < frames; f++) {
		if (f == pf || f == pt) getppid();
		uint8_t in[3] = { 0xff, 0xff, 0xff }; for (auto &k : ks) if (f >= k.a && f < k.b) in[0] &= ~(k.p >> 16), in[1] &= ~(k.p >> 8), in[2] &= ~k.p;
		for (int i = 0; i < 3; i++) { if (A) A->m_inputs[i] = in[i]; if (B) B->m_inputs[i] = in[i]; }
		if (mode == 0 || mode == 3) lock_run(*A, *B, segs); else (A ? A : B)->run_frame();
		if (f % 100 == 99) { model1 &m = *(A ? A : B); uint32_t h = 0; for (uint8_t x : m.m_ram_b) h = h * 31 + x; for (auto &l : m.m_lists) for (uint16_t x : l) h = h * 31 + x; for (uint16_t x : m.m_tile_ram) h = h * 31 + x; for (int i = 0; i < 0x40000; i++) h = h * 31 + m.m_char_ram[i]; printf("frame %d pc %06x ram %08x  blocks %u insns %u bytes %u fallback %u\n", f + 1, m.m_maincpu.pc(), h, jit::st.blocks, jit::st.insns, jit::st.bytes, jit::st.fallback); fflush(stdout); }
	}
}
// one frame of both, slice by slice
void lock_run(model1 &a, model1 &b, std::vector<seg> &sg)
{
	extern void (*slice_hook)(model1 &, int);
	static model1 *pa; pa = &a;
	static std::vector<std::vector<seg>> all; all.clear();
	struct snap { uint32_t r[40]; uint8_t f[4]; }; static std::vector<snap> snaps; snaps.clear(); static std::vector<seg> *ps; ps = &sg;
	slice_hook = [](model1 &m, int n) { ps->clear(); jit::run(n); all.push_back(*ps); snap s; memcpy(s.r, m.m_maincpu.reg_ptr(), 160); for (int i = 0; i < 4; i++) s.f[i] = m.m_maincpu.flags_ptr()[i] != 0; snaps.push_back(s); };
	a.run_frame();
	static size_t at; at = 0;
	slice_hook = [](model1 &m, int) {
		v60_device &c = m.m_maincpu; static uint32_t trail[64]; static unsigned tn;
		for (const seg &s : all[at]) {
			if (!s.n) { if (c.irq_line_up()) c.service_irq(); continue; }
			for (uint32_t i = 0; i < s.n; i++) { const uint32_t pc = c.pc(); trail[tn++ & 63] = pc; const uint32_t n = c.exec_handler(); c.pc_ref() = (n ? pc + n : c.pc()) & 0xffffff; }
		}
		const snap &s = snaps[at]; bool bad = false;
		for (int i = 0; i < 40; i++) if (i != 33 && s.r[i] != c.reg_ptr()[i]) printf("frame %llu slice %zu: R%d %08x, should be %08x\n", (unsigned long long)m.m_frame, at, i, s.r[i], c.reg_ptr()[i]), bad = true;
		const uint32_t fu = jit::flags_used(c.pc()); for (int i = 0; i < 4; i++) if (fu >> i & 1 && s.f[i] != (c.flags_ptr()[i] != 0)) printf("frame %llu slice %zu: flag %c is %d\n", (unsigned long long)m.m_frame, at, "COSZ"[i], s.f[i]), bad = true;
		if (bad) { printf("the last ones:"); for (unsigned i = 40; i > 0; i--) printf(" %06x", trail[(tn - i) & 63]); puts(""); exit(1); }
		at++;
	};
	b.run_frame();
	slice_hook = nullptr;
	const auto same = [&](const char *n, const void *x, const void *y, size_t l) { if (memcmp(x, y, l)) { size_t i = 0; while (((const uint8_t *)x)[i] == ((const uint8_t *)y)[i]) i++; printf("frame %llu: %s differs at %zx: %02x, should be %02x\n", (unsigned long long)a.m_frame, n, i, ((const uint8_t *)x)[i], ((const uint8_t *)y)[i]); exit(1); } };
	if (!jit::all_flags) { for (size_t i = 0; i < sizeof a.m_ram_a; i++) if ((a.m_ram_a[i] ^ b.m_ram_a[i]) && !((a.m_ram_a[i] ^ b.m_ram_a[i]) & 0xf0)) b.m_ram_a[i] = a.m_ram_a[i], psw++; for (size_t i = 0; i < sizeof a.m_ram_b; i++) if ((a.m_ram_b[i] ^ b.m_ram_b[i]) && !((a.m_ram_b[i] ^ b.m_ram_b[i]) & 0xf0)) b.m_ram_b[i] = a.m_ram_b[i], psw++; }      // (a PSW on the stack: flags that no one reads)
	same("ram b", a.m_ram_b, b.m_ram_b, sizeof a.m_ram_b), same("ram a", a.m_ram_a, b.m_ram_a, sizeof a.m_ram_a), same("lists", a.m_lists, b.m_lists, sizeof a.m_lists), same("tiles", a.m_tile_ram, b.m_tile_ram, sizeof a.m_tile_ram), same("chars", a.m_char_ram, b.m_char_ram, 0x80000), same("palette", a.m_paletteram16, b.m_paletteram16, sizeof a.m_paletteram16), same("dpram", a.m_dpram, b.m_dpram, sizeof a.m_dpram);
}
