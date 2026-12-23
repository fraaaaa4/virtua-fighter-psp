#include "../src/board.h"
#include "../src/v60jit.h"
#include "../src/sound.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <malloc.h>
#include <unistd.h>
static uint8_t *file(const char *dir, const char *n, size_t *len = nullptr) { char b[256]; snprintf(b, 256, "%s/%s", dir, n); FILE *f = fopen(b, "rb"); if (!f) { perror(b); exit(1); } fseek(f, 0, 2); size_t l = ftell(f); rewind(f); uint8_t *p = (uint8_t *)memalign(64, l); if (fread(p, 1, l, f) != l) exit(1); fclose(f); if (len) *len = l; return p; }
int main(int c, char **v)
{
	const char *d = v[1]; const int frames = atoi(v[2]); roms r; uint8_t *m = file(d, "maincpu.bin"); r.romx = m + 0x200000, r.rom0 = m + 0xfc0000, r.banks = m + 0x1000000; size_t n; r.polygons = (uint32_t *)file(d, "polygons.bin", &n), r.polygon_words = n / 4;
	r.sndcpu = file(d, "sndcpu.bin"), r.pcm1 = file(d, "pcm1.bin"), r.pcm2 = file(d, "pcm2.bin");
	struct K { int a, b; unsigned p; }; std::vector<K> ks; for (int i = 4; i < c; i++) { K k; if (sscanf(v[i], "%d:%d:%x", &k.a, &k.b, &k.p) == 3) ks.push_back(k); }
	model1 *A = new model1(r); sound::board_start(*A); FILE *o = fopen(v[3], "wb"); double t = 0; long voices = 0, k = 0; int most = 0;
	int pf = -1, pt = -1; if (getenv("P")) sscanf(getenv("P"), "%d:%d", &pf, &pt);
	for (int f = 0; f < frames; f++) {
		if (f == pf || f == pt) getppid();
		uint8_t in[3] = { 0xff, 0xff, 0xff }; for (auto &k : ks) if (f >= k.a && f < k.b) in[0] &= ~(k.p >> 16), in[1] &= ~(k.p >> 8), in[2] &= ~k.p; for (int i = 0; i < 3; i++) A->m_inputs[i] = in[i];
		A->run_frame(); static int16_t b[2048]; for (t += 44100 / 57.524; t >= 64; t -= 64) { sound::block(b, 64); fwrite(b, 4, 64, o); const int a = sound::voices(); voices += a, k++, most = a > most ? a : most; }
	}
	fclose(o); printf("voices %.1f, at most %d\n", double(voices) / k, most);
}
