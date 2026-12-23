// The board and the picture together, without a console: for looking inside, and for counting what they cost.
#include "../src/board.h"
#include "../src/v60jit.h"
#include "../src/video.h"
#include "../src/ge.h"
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
	struct K { int a, b; unsigned p; }; std::vector<K> ks; for (int i = 3; i < c; i++) { K k; if (sscanf(v[i], "%d:%d:%x", &k.a, &k.b, &k.p) == 3) ks.push_back(k); }
	model1 *A = new model1(r); video::start(*A); sound::board_start(*A); int owed = 0; static uint32_t *list = (uint32_t *)memalign(64, video::LIST_WORDS * 4); static uint8_t *verts = (uint8_t *)memalign(64, video::VERT_BYTES);
	int pf = -1, pt = -1; if (getenv("P")) sscanf(getenv("P"), "%d:%d", &pf, &pt); long q = 0, w = 0, vv = 0;
	for (int f = 0; f < frames; f++) {
		if (f == pf || f == pt) getppid();
		uint8_t in[3] = { 0xff, 0xff, 0xff }; for (auto &k : ks) if (f >= k.a && f < k.b) in[0] &= ~(k.p >> 16), in[1] &= ~(k.p >> 8), in[2] &= ~k.p; for (int i = 0; i < 3; i++) A->m_inputs[i] = in[i];
		static int16_t snd[2048]; for (owed += 736; owed >= 64; owed -= 64) sound::block(snd, 64);
		A->run_frame(); int vb; const int words = video::build(*A, list, verts, &vb); if (f >= pf && f < pt) q += video::now.quads, w += words, vv += vb;
	}
	if (pt > pf) printf("a picture: %ld quads, list %ld words, vertices %ld bytes\n", q / (pt - pf), w / (pt - pf), vv / (pt - pf));
	if (getenv("XLAT")) for (int ch = 0; ch < 3; ch++) for (int r = 3; r < 32; r += 7) { printf("%d r%2d:", ch, r); for (int l = 0; l < 64; l += 4) printf(" %3d", A->m_color_xlat[ch * 0x2000 | r << 8 | l] & 255); puts(""); }
	printf("last: polygons %d quads %d cut %d slots %d\n", video::now.polygons, video::now.quads, video::now.clipped, video::now.slots);
}
