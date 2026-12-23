#include "store.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#ifdef __PSP__
#include <pspiofilemgr.h>
#include <pspkernel.h>
#include <pspthreadman.h>
#endif

namespace store {
bool small;
int reads, longest_us, waited_us;
namespace {
constexpr char MAGIC[8] = {'V', 'F', 'P', 'S', 'P', '0', '1', 0};
enum { HEAD = 64, MAX_PAGES = 1024 };
char path[300];

// ---- the file. One for each thread that reads
struct file {
#ifdef __PSP__
    SceUID f = -1;
    bool open() { return (f = sceIoOpen(path, PSP_O_RDONLY, 0)) >= 0; }
    void close() {
        if (f >= 0) sceIoClose(f);
        f = -1;
    }
    bool get(uint32_t at, void* to, uint32_t n) {
#ifdef VF_SLOW_STICK  // (for the emulator, whose memory stick takes no time)
        sceKernelDelayThread(VF_SLOW_STICK + n / 8);
#endif
        return f >= 0 && sceIoLseek32(f, int(at), PSP_SEEK_SET) == int(at) && sceIoRead(f, to, n) == int(n);
    }
    static void rest() { sceKernelDelayThread(50000); }
#else
    FILE* f = nullptr;
    bool open() { return (f = fopen(path, "rb")); }
    void close() {
        if (f) fclose(f);
        f = nullptr;
    }
    bool get(uint32_t at, void* to, uint32_t n) {
        return f && !fseek(f, long(at), SEEK_SET) && fread(to, 1, n, f) == n;
    }
    static void rest() {}
#endif
    // After the console has slept the file has to be opened anew, and the memory stick takes a moment to come back
    bool read(uint32_t at, void* to, uint32_t n) {
        for (int tries = 0; tries < 100; tries++) {
            if (get(at, to, n)) return true;
            close(), rest(), open();
        }
        memset(to, 0, n);
        return false;
    }
} main_file, sound_file;

// ---- pages of a part of the file. Each is kept with the first bytes of the next one: what is read may lie across the
// two
enum { TAIL = 64 };
struct pages {
    int shift = 0, slots = 0;
    uint32_t base = 0;
    uint8_t* pool = nullptr;
    int16_t slot_of[MAX_PAGES];         // -1: not here
    int16_t* page_in = nullptr;         // -1: free
    volatile uint32_t seen[MAX_PAGES];  // when the page was last used
    uint32_t now = 1;

    bool start(uint32_t at, int page_shift, uint32_t room) {
        base = at, shift = page_shift, slots = int(room / ((1u << shift) + TAIL));
        pool = static_cast<uint8_t*>(memalign(64, room)), page_in = static_cast<int16_t*>(malloc(size_t(slots) * 2));
        if (!pool || !page_in) return false;
        memset(slot_of, 0xff, sizeof slot_of), memset(page_in, 0xff, size_t(slots) * 2);
        for (volatile uint32_t& s : seen) s = 0;
        return true;
    }
    uint8_t* here(uint32_t page) {
        seen[page] = now;  // (first: whoever looks for a page to give up has to see that this one is used)
        const int s = slot_of[page];
        return s < 0 ? nullptr : slot(s);
    }
    uint8_t* slot(int s) const { return pool + uint32_t(s) * ((1u << shift) + TAIL); }
    uint8_t* fetch(file& f, uint32_t page) {
        int s = 0;
        for (int i = 0; i < slots; i++) {
            if (page_in[i] < 0) {
                s = i;
                break;
            }
            if (seen[page_in[i]] < seen[page_in[s]]) s = i;
        }
        if (page_in[s] >= 0) slot_of[page_in[s]] = -1;
        uint8_t* const to = slot(s);
#ifdef __PSP__
        const uint32_t t = sceKernelGetSystemTimeLow();
#endif
        const uint32_t from = base + (page << shift), end = place(PARTS), n = (1u << shift) + TAIL;
        f.read(from, to, from + n > end ? end - from : n);
#ifdef __PSP__
        const int took = int(sceKernelGetSystemTimeLow() - t);
        if (took > longest_us) longest_us = took;
        if (&f == &main_file) waited_us += took;
#endif
        reads++;
        page_in[s] = int16_t(page), slot_of[page] = int16_t(s);
        return to;
    }
} shapes, banks, sounds;
bool lately[64];  // bank pages used since bank_age

// ---- the thread that reads samples
enum { WAITING = 64 };
uint16_t queue[WAITING];
volatile unsigned put, taken;
volatile bool asked[MAX_PAGES];
void fetch_sound(uint32_t page) {
    if (sounds.slot_of[page] < 0) sounds.fetch(sound_file, page);
    asked[page] = false;
}
#ifdef __PSP__
SceUID wake = -1;
int reader(SceSize, void*) {
    for (;;) {
        sceKernelWaitSema(wake, 1, nullptr);
        while (taken != put) {
            const uint32_t page = queue[taken % WAITING];
            taken = taken + 1;
            fetch_sound(page);
        }
    }
    return 0;
}
#endif
void ask(uint32_t page) {
    if (asked[page] || put - taken >= WAITING) return;
    asked[page] = true;
#ifdef __PSP__
    queue[put % WAITING] = uint16_t(page), put = put + 1;
    sceKernelSignalSema(wake, 1);
#else
    fetch_sound(page);  // (here for the next time it is looked for)
#endif
}
enum { SOUND_SHIFT = 14, SHAPE_SHIFT = 15, BANK_SHIFT = 16 };
// The pages of the banks that a long game was seen to use: all of them are read at the start and stay
const uint8_t used_banks[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  16, 17, 18, 19, 20, 21, 22, 23, 24, 32,
                              33, 34, 35, 36, 37, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61};
uint32_t* joined;  // a model that lies across two pages
enum { JOINED = 6 + 4000 * 10 };
}  // namespace

uint32_t place(part p) {
    uint32_t at = HEAD;
    for (int i = 0; i < p; i++) at += size[i];
    return at;
}

const char* open(const char* folder) {
    snprintf(path, sizeof path, "%s/vf.dat", folder);
    char head[sizeof MAGIC] = {}, last;
    const bool ok = main_file.open() && main_file.get(0, head, sizeof head) && !memcmp(head, MAGIC, sizeof MAGIC) &&
                    main_file.get(place(PARTS) - 1, &last, 1);
    if (!ok) main_file.close();
    return ok ? nullptr : "vf.dat is not here or not complete.";
}
bool read(uint32_t at, void* to, uint32_t n) { return main_file.read(at, to, n); }

bool start() {
    joined = static_cast<uint32_t*>(memalign(64, JOINED * 4));
    if (!joined || !shapes.start(place(POLYGONS), SHAPE_SHIFT, 32 * (32768 + TAIL)) ||
        !banks.start(place(BANKS), BANK_SHIFT, 40 * (65536 + TAIL)) ||
        !sounds.start(place(PCM1), SOUND_SHIFT, 3 << 20) || !sound_file.open())
        return false;
    for (const uint8_t page : used_banks) bank_page(page);
    bank_age(), reads = 0, longest_us = 0;
#ifdef __PSP__
    wake = sceKernelCreateSema("samples", 0, 0, 1000, nullptr);
    const int t = sceKernelCreateThread("samples", reader, 0x11, 0x2000, PSP_THREAD_ATTR_USER, nullptr);
    if (wake < 0 || t < 0 || sceKernelStartThread(t, 0, nullptr) < 0) return false;
#endif
    return true;
}

const uint32_t* polygons(uint32_t at, uint32_t words) {
    constexpr uint32_t MASK = (1u << SHAPE_SHIFT) - 1;
    uint32_t from = at * 4, left = (words < JOINED ? words : uint32_t(JOINED)) * 4;
    if (from + left > size[POLYGONS]) left = size[POLYGONS] - from;
    shapes.now++;
    const auto page = [&](uint32_t n) {
        uint8_t* const p = shapes.here(n);
        return p ? p : shapes.fetch(main_file, n);
    };
    if ((from & MASK) + left <= MASK + 1 + TAIL)
        return reinterpret_cast<const uint32_t*>(page(from >> SHAPE_SHIFT) + (from & MASK));
    uint8_t* to = reinterpret_cast<uint8_t*>(joined);
    while (left) {
        const uint32_t room = MASK + 1 - (from & MASK), n = left < room ? left : room;
        memcpy(to, page(from >> SHAPE_SHIFT) + (from & MASK), n);
        to += n, from += n, left -= n;
    }
    return joined;
}

uint8_t* bank_page(uint32_t page) {
    banks.now++, lately[page] = true;
    uint8_t* const p = banks.here(page);
    return p ? p : banks.fetch(main_file, page);
}
uint8_t* bank_here(uint32_t page) {
    const int s = banks.slot_of[page];
    return s < 0 || !lately[page] ? nullptr : banks.slot(s);
}
void bank_age() { memset(lately, 0, sizeof lately); }

bool samples_here(int chip, uint32_t at, uint32_t n) {
    at += chip ? size[PCM1] : 0;
    bool here = true;
    for (uint32_t p = at >> SOUND_SHIFT; p <= (at + n - 1) >> SOUND_SHIFT; p++)
        if (p < 2 * size[PCM1] >> SOUND_SHIFT && !sounds.here(p)) {
            ask(p);
            if (sounds.slot_of[p] < 0) here = false;
        }
    return here;
}
const uint8_t* samples(int chip, uint32_t at, uint32_t n) {
    constexpr uint32_t MASK = (1u << SOUND_SHIFT) - 1;
    at += chip ? size[PCM1] : 0, sounds.now++;
    static uint8_t both[4096 + 64], none[4096 + 64];
    const uint32_t first = MASK + 1 - (at & MASK), p = at >> SOUND_SHIFT;
    const uint8_t* const a = sounds.here(p);
    if (a && n <= first + TAIL) return a + (at & MASK);
    const uint8_t* const b = sounds.here(p + 1);
    if (!a || !b || n > sizeof both) return none;
    memcpy(both, a + (at & MASK), first), memcpy(both + first, b, n - first);
    return both;
}
}  // namespace store
