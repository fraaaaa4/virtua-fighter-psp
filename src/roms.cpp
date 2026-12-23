// The files of MAME's `vf` set, straight from the zip, found by their checksums. Which goes where: MAME's Model 1
// driver.
#include "roms.h"
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <dirent.h>
#include <strings.h>
#include <zlib.h>
#include "store.h"

namespace {
enum how { RAW, BYTE16, WORD32, SWAP };  // every other byte; every other word; the bytes of a word changed round
enum where { ROMX, ROM0, BANKS, POLY, SND, PCM1, PCM2, WHERES };
struct part {
    uint32_t crc, size;
    where w;
    uint32_t off;
    how h;
};
const part parts[] = {
    {0xb23f22ee, 0x80000, ROMX, 0, BYTE16},
    {0xd12c77f8, 0x80000, ROMX, 1, BYTE16},
    {0x3662e1a5, 0x20000, ROM0, 0, RAW},
    {0x6dec06ce, 0x20000, ROM0, 0x20000, RAW},
    {0x483f453b, 0x80000, BANKS, 0, BYTE16},
    {0x5fa01277, 0x80000, BANKS, 1, BYTE16},
    {0xdeac47a1, 0x80000, BANKS, 0x100000, BYTE16},
    {0x7a64daac, 0x80000, BANKS, 0x100001, BYTE16},
    {0xfcda2d1e, 0x80000, BANKS, 0x200000, BYTE16},
    {0x39befbe0, 0x80000, BANKS, 0x200001, BYTE16},
    {0x90c76831, 0x80000, BANKS, 0x300000, BYTE16},
    {0x53115448, 0x80000, BANKS, 0x300001, BYTE16},
    {0x2bff8378, 0x20000, SND, 0, SWAP},
    {0xff6723f9, 0x20000, SND, 0x20000, SWAP},
    {0x568bc64e, 0x200000, PCM1, 0, RAW},
    {0x15d78844, 0x200000, PCM1, 0x200000, RAW},
    {0x45520ba1, 0x200000, PCM2, 0, RAW},
    {0x9b4998b6, 0x200000, PCM2, 0x200000, RAW},
    {0xa92b0bf3, 0x200000, POLY, 0, WORD32},
    {0x0232955a, 0x200000, POLY, 2, WORD32},
    {0xcf2e1b84, 0x200000, POLY, 0x400000, WORD32},
    {0x20e46854, 0x200000, POLY, 0x400002, WORD32},
    {0xe13e983d, 0x200000, POLY, 0x800000, WORD32},
    {0x0dbed94d, 0x200000, POLY, 0x800002, WORD32},
    {0x4cb41fb6, 0x200000, POLY, 0xc00000, WORD32},
    {0x526d1c76, 0x200000, POLY, 0xc00002, WORD32},
};
const uint32_t sizes[WHERES] = {0x100000, 0x40000, 0x400000, 0x1000000, 0x40000, 0x400000, 0x400000};
enum { N = sizeof parts / sizeof *parts, CHUNK = 65536 };

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }
uint32_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }

void place(uint8_t* to, how h, uint32_t at, const uint8_t* s, uint32_t n) {
    switch (h) {
    case RAW: memcpy(to + at, s, n); break;
    case BYTE16:
        for (uint32_t i = 0; i < n; i++) to[2 * (at + i)] = s[i];
        break;
    case WORD32: {
        uint16_t* d = reinterpret_cast<uint16_t*>(to) + at;
        const uint16_t* q = reinterpret_cast<const uint16_t*>(s);
        for (uint32_t i = 0; i < n / 2; i++) d[2 * i] = q[i];
        break;
    }
    case SWAP:
        for (uint32_t i = 0; i < n; i++) to[(at + i) ^ 1] = s[i];
        break;
    }
}

struct entry {
    uint32_t at, packed;
    int method;
    bool found;
};

// The zip's list of files: those of the set by their checksums. How many
int look(FILE* f, entry* e) {
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    static uint8_t tail[66000];
    const long n = len < long(sizeof tail) ? len : long(sizeof tail);
    fseek(f, len - n, SEEK_SET);
    if (long(fread(tail, 1, size_t(n), f)) != n) return 0;
    long p = n - 22;
    while (p >= 0 && le32(tail + p) != 0x06054b50) p--;
    if (p < 0) return 0;
    const int files = int(le16(tail + p + 10));
    uint32_t at = le32(tail + p + 16);
    int got = 0;
    for (int i = 0; i < files; i++) {
        uint8_t h[46];
        fseek(f, long(at), SEEK_SET);
        if (fread(h, 1, 46, f) != 46 || le32(h) != 0x02014b50) break;
        for (int k = 0; k < N; k++)
            if (parts[k].crc == le32(h + 16) && parts[k].size == le32(h + 24) && !e[k].found)
                e[k] = {le32(h + 42), le32(h + 20), int(le16(h + 10)), true}, got++;
        at += 46 + le16(h + 28) + le16(h + 30) + le16(h + 32);
    }
    return got;
}

bool unpack(FILE* f, const entry& e, const part& q, uint8_t* to, void (*progress)(int), uint32_t& done) {
    static uint8_t in[CHUNK];
    alignas(4) static uint8_t out[CHUNK];
    uint8_t h[30];
    fseek(f, long(e.at), SEEK_SET);
    if (fread(h, 1, 30, f) != 30 || le32(h) != 0x04034b50) return false;
    fseek(f, long(le16(h + 26) + le16(h + 28)), SEEK_CUR);
    uint32_t left = e.packed, at = 0;
    const uint32_t base = q.h == BYTE16 ? q.off / 2 : q.h == WORD32 ? 0 : q.off;
    uint8_t* const dst = q.h == BYTE16 ? to + (q.off & 1) : q.h == WORD32 ? to + q.off : to;
    const auto give = [&](const uint8_t* s, uint32_t n) {
        place(dst, q.h, base + at, s, n);
        at += n, done += n;
        if (progress) progress(int(uint64_t(done) * 100 / 30932992));
    };
    if (e.method == 0) {
        while (left) {
            const uint32_t n = left < CHUNK ? left : CHUNK;
            if (fread(out, 1, n, f) != n) return false;
            give(out, n), left -= n;
        }
        return at == q.size;
    }
    if (e.method != 8) return false;
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) return false;
    z.next_out = out, z.avail_out = CHUNK;
    int r = Z_OK;
    while (r == Z_OK) {
        if (!z.avail_in && left) {
            const uint32_t n = left < CHUNK ? left : CHUNK;
            if (fread(in, 1, n, f) != n) break;
            z.next_in = in, z.avail_in = n, left -= n;
        }
        r = inflate(&z, Z_NO_FLUSH);
        if (!z.avail_out || r == Z_STREAM_END) {
            give(out, CHUNK - z.avail_out);
            z.next_out = out, z.avail_out = CHUNK;
        }
    }
    inflateEnd(&z);
    return r == Z_STREAM_END && at == q.size;
}
}  // namespace

// The set's files in the zips of the folder: 0, or what is missing
static const char* find_zip(const char* folder, char* best, entry* e) {
    static char text[160], path[256];
    int most = 0;
    if (DIR* d = opendir(folder)) {
        while (dirent* x = readdir(d)) {
            const size_t l = strlen(x->d_name);
            if (l < 5 || strcasecmp(x->d_name + l - 4, ".zip")) continue;
            snprintf(path, sizeof path, "%s/%s", folder, x->d_name);
            FILE* f = fopen(path, "rb");
            if (!f) continue;
            entry t[N] = {};
            const int n = look(f, t);
            fclose(f);
            if (n > most) most = n, memcpy(e, t, sizeof t), strcpy(best, path);
        }
        closedir(d);
    }
    if (!most) return "vf.zip is not here.\nPut your own Virtua Fighter ROM set (vf.zip) next to EBOOT.PBP.";
    if (most < N) {
        for (int i = 0; i < N; i++)
            if (!e[i].found) {
                snprintf(text, sizeof text,
                         "%d of the %d files needed are not in the zip\n(the first has the checksum %08x).", N - most,
                         int(N), unsigned(parts[i].crc));
                return text;
            }
    }
    return nullptr;
}

// ---- little memory: everything goes to vf.dat first, in pieces of at most 4 MB
namespace {
constexpr store::part PART[WHERES] = {store::ROMX,  store::ROM0, store::BANKS, store::POLYGONS,
                                      store::SOUND, store::PCM1, store::PCM2};
const char* make_store(const char* folder, void (*progress)(int)) {
    static char zip[256], to[300];
    static entry e[N];
    if (const char* why = find_zip(folder, zip, e)) return why;
    snprintf(to, sizeof to, "%s/vf.dat", folder);
    FILE *f = fopen(zip, "rb"), *o = fopen(to, "wb");
    enum { PIECE = 4 << 20 };
    uint8_t* const room = static_cast<uint8_t*>(memalign(64, PIECE));
    const char* why = !f      ? "The zip does not open."
                      : !o    ? "vf.dat cannot be written."
                      : !room ? "Not enough memory."
                              : nullptr;
    static const char head[64] = {}, magic[8] = {'V', 'F', 'P', 'S', 'P', '0', '1', 0};
    const char* const full = "vf.dat cannot be written: it needs 30 MB on the memory stick.";
    if (!why && fwrite(head, 1, sizeof head, o) != sizeof head) why = full;
    uint32_t done = 0;
    for (int p = 0; p < store::PARTS && !why; p++)
        for (uint32_t at = 0; at < store::size[p] && !why; at += PIECE) {
            const uint32_t n = store::size[p] - at < PIECE ? store::size[p] - at : uint32_t(PIECE);
            for (int i = 0; i < N && !why; i++)
                if (PART[parts[i].w] == p && (parts[i].off & ~uint32_t(PIECE - 1)) == at) {
                    part q = parts[i];
                    q.off -= at;
                    if (!unpack(f, e[i], q, room, progress, done)) why = "The zip is damaged.";
                }
            if (!why && fwrite(room, 1, n, o) != n) why = full;
        }
    // (the mark that it is complete comes last)
    if (!why && (fseek(o, 0, SEEK_SET) || fwrite(magic, 1, sizeof magic, o) != sizeof magic)) why = full;
    if (o && fclose(o) && !why) why = full;
    if (f) fclose(f);
    free(room);
    if (why && o) remove(to);
    return why;
}
const char* load_small(const char* folder, roms& r, void (*progress)(int)) {
    if (store::open(folder)) {
        if (const char* why = make_store(folder, progress)) return why;
        if (const char* why = store::open(folder)) return why;
    }
    const auto get = [](store::part p, uint32_t n) {
        uint8_t* const m = static_cast<uint8_t*>(memalign(64, n));
        return m && store::read(store::place(p), m, n) ? m : nullptr;
    };
    r.romx = get(store::ROMX, store::size[store::ROMX]), r.rom0 = get(store::ROM0, store::size[store::ROM0]);
    r.sndcpu = get(store::SOUND, store::size[store::SOUND]);
    r.pcm1 = get(store::PCM1, 0x2000), r.pcm2 = get(store::PCM2, 0x2000);  // the lists of the samples
    r.polygon_words = store::size[store::POLYGONS] / 4;
    if (!r.romx || !r.rom0 || !r.sndcpu || !r.pcm1 || !r.pcm2 || !store::start()) return "Not enough memory.";
    return nullptr;
}
}  // namespace

const char* load_roms(const char* folder, roms& r, void (*progress)(int)) {
    {  // is there room for all of it?
        void* volatile all = malloc(44 << 20);
        store::small = !all;
        free(all);
    }
    if (store::small) return load_small(folder, r, progress);
    static char best[256];
    entry e[N] = {};
    if (const char* why = find_zip(folder, best, e)) return why;
    uint8_t* mem[WHERES];
    for (int i = 0; i < WHERES; i++) {
        mem[i] = static_cast<uint8_t*>(memalign(64, sizes[i]));
        if (!mem[i]) return "Not enough memory.";
    }
    FILE* f = fopen(best, "rb");
    if (!f) return "The zip does not open.";
    uint32_t done = 0;
    for (int i = 0; i < N; i++)
        if (!unpack(f, e[i], parts[i], mem[parts[i].w], progress, done)) {
            fclose(f);
            return "The zip is damaged.";
        }
    fclose(f);
    r.romx = mem[ROMX], r.rom0 = mem[ROM0], r.banks = mem[BANKS], r.polygons = reinterpret_cast<uint32_t*>(mem[POLY]),
    r.polygon_words = sizes[POLY] / 4;
    r.sndcpu = mem[SND], r.pcm1 = mem[PCM1], r.pcm2 = mem[PCM2];
    return nullptr;
}
