// Plays the same random game twice, once with everything in memory and once with the pages of store.cpp, and compares
// after each field: the board's memory, the numbers and the points of the picture, the sound.
//   small REGIONS FOLDER-OF-VF.DAT FIELDS SEED [0|1]   (1: with little memory) writes one line for each field
#include "../src/board.h"
#include "../src/mesh.h"
#include "../src/sound.h"
#include "../src/store.h"
#include "../src/v60jit.h"
#include "../src/video.h"
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <string>

static uint8_t* file(const std::string& name, size_t* len = nullptr) {
    FILE* f = fopen(name.c_str(), "rb");
    if (!f) perror(name.c_str()), exit(1);
    fseek(f, 0, SEEK_END);
    const size_t n = size_t(ftell(f));
    rewind(f);
    uint8_t* p = static_cast<uint8_t*>(memalign(64, n));
    if (fread(p, 1, n, f) != n) exit(1);
    fclose(f);
    if (len) *len = n;
    return p;
}
static uint32_t sum(const void* p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n / 4; i++) h = (h ^ static_cast<const uint32_t*>(p)[i]) * 16777619u;
    return h;
}

int main(int argc, char** argv) {
    if (argc < 5) return puts("small REGIONS FOLDER FIELDS SEED [1]"), 2;
    const std::string d = std::string(argv[1]) + "/";
    roms r;
    if (argc > 5 && argv[5][0] == '1') {
        store::small = true;
        const auto get = [](store::part p, uint32_t n) {
            uint8_t* m = static_cast<uint8_t*>(memalign(64, n));
            store::read(store::place(p), m, n);
            return m;
        };
        if (const char* why = store::open(argv[2])) return puts(why), 1;
        r.romx = get(store::ROMX, 0x100000), r.rom0 = get(store::ROM0, 0x40000), r.sndcpu = get(store::SOUND, 0x40000);
        r.pcm1 = get(store::PCM1, 0x2000), r.pcm2 = get(store::PCM2, 0x2000), r.polygon_words = 0x400000;
        if (!store::start()) return 1;
    } else {
        uint8_t* const m = file(d + "maincpu.bin");
        size_t n;
        r.romx = m + 0x200000, r.rom0 = m + 0xfc0000, r.banks = m + 0x1000000;
        r.polygons = reinterpret_cast<uint32_t*>(file(d + "polygons.bin", &n)), r.polygon_words = n / 4;
        r.sndcpu = file(d + "sndcpu.bin"), r.pcm1 = file(d + "pcm1.bin"), r.pcm2 = file(d + "pcm2.bin");
    }
    const int fields = atoi(argv[3]);
    srand(unsigned(atoi(argv[4])));
    model1* const b = new model1(r);
    video::start(*b), sound::board_start(*b);
    uint32_t* const list = static_cast<uint32_t*>(memalign(64, video::LIST_WORDS * 4));
    uint8_t* const verts = static_cast<uint8_t*>(memalign(64, video::VERT_BYTES));
    static int16_t s[2048];
    int owed = 0, hold = 0;
    uint8_t p1 = 0xff;
    uint32_t heard = 0;
    const auto listen = [&] {
        for (owed += 736; owed >= 64; owed -= 64) sound::block(s, 64), heard = heard * 31 + sum(s, 256);
    };
    for (int f = 0, set = -1; f < 600; f++) {
        b->run_frame(), listen();
        if (set < 0 && b->set_coin_setting(model1::FREE_PLAY)) set = f, b->set_english(), b->reset();
        if (set >= 0 && f == set + 200) break;
    }
    for (int f = 0; f < fields; f++) {
        const int scene = b->m_ram_b[0x1138];
        if (--hold <= 0) {
            hold = 4 + rand() % 16, p1 = 0xff;
            if (rand() % 3) p1 &= uint8_t(~(1 << rand() % 3));
            if (rand() % 2) p1 &= uint8_t(~(0x10 << rand() % 4));
        }
        b->m_inputs[0] = f > 4000 && f % 97 < 6 && scene != 8 && scene != 9 ? 0xef : 0xff, b->m_inputs[1] = p1;
        listen(), b->run_frame();
        int bytes = 0;
        const int words = video::build(*b, list, verts, &bytes);
        printf("%d %d %08x %08x %d %d %d %08x\n", f, scene, sum(b->m_ram_b, sizeof b->m_ram_b), heard,
               video::now.polygons, video::now.quads, words, sum(verts, size_t(bytes)));
    }
    fprintf(stderr, "read %d pages, models %d KB, code %d KB\n", store::reads, mesh::bytes >> 10,
            int(jit::st.bytes >> 10));
}
