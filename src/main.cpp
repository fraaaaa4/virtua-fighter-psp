// Virtua Fighter for the PSP: the console's side. The board (board.cpp) runs a field, its picture is written as
// commands (video.cpp) and given to the chip; a thread of its own shows the pictures, one a field. The board's fields
// are one long, one short: with three buffers the short one makes up for the long one, as long as the two together fit
// in two fields.
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspctrl.h>
#include <psppower.h>
#include <pspdebug.h>
#include <psputils.h>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <malloc.h>
#include "board.h"
#include "v60jit.h"
#include "roms.h"
#include "store.h"
#include "video.h"
#include "ge.h"
#include "sound.h"
#include "mesh.h"
#include "menu.h"

PSP_MODULE_INFO("Virtua Fighter", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-768);
PSP_MAIN_THREAD_STACK_SIZE_KB(256);

using namespace ge;
void v60_log(const char*, ...);

static volatile bool leaving;
static int on_exit_call(int, int, void*) {
    leaving = true;
    return 0;
}
static int callbacks(SceSize, void*) {
    sceKernelRegisterExitCallback(sceKernelCreateCallback("exit", on_exit_call, nullptr));
    sceKernelSleepThreadCB();
    return 0;
}

static uint32_t now_us() { return sceKernelGetSystemTimeLow(); }

enum { FB = 512 * 272 * 2 };
static uint8_t* vram(int n) { return static_cast<uint8_t*>(sceGeEdramGetAddr()) + n * FB; }

// ---- a board as it was: a match's beginning, for the pause's RESTART
namespace back_then {
static uint8_t *board, *tiles, *snd;
static video::memory* shapes;
static bool have;
constexpr unsigned TILES = 0x80000;
static void room(const model1& b) {
    if (!board)
        board = static_cast<uint8_t*>(memalign(64, sizeof b)), tiles = static_cast<uint8_t*>(memalign(64, TILES)),
        snd = static_cast<uint8_t*>(memalign(64, sound::state_bytes())), shapes = video::remember(shapes);
}
static void keep(const model1& b) {
    have = false;
    room(b);
    if (!board || !tiles || !snd || !(shapes = video::remember(shapes))) return;
    memcpy(board, static_cast<const void*>(&b), sizeof b), memcpy(tiles, b.m_char_ram, TILES), sound::save_state(snd);
    have = true;
}
static void go(model1& b) {
    memcpy(static_cast<void*>(&b), board, sizeof b), memcpy(b.m_char_ram, tiles, TILES), sound::load_state(snd),
        video::recall(*shapes);
    b.m_all_dirty = true, b.m_pal_gen += 0x100000, b.m_xlat_gen += 0x100000;  // (the picture takes everything anew)
}
}  // namespace back_then

// ---- the player's choices: vf.cfg
static char cfg_path[300];
static void choices(bool save) {
    menu::changed = false;
    if (FILE* f = fopen(cfg_path, save ? "w" : "r")) {
        int t = menu::set.type, w = menu::set.wide, s = menu::set.smooth;
        if (save)
            fprintf(f, "controls=%d\nwide=%d\nsmooth=%d\n", t, w, s);
        else if (fscanf(f, "controls=%d wide=%d smooth=%d", &t, &w, &s) >= 1)
            menu::set = {t == 1, w != 0, s != 0};
        fclose(f);
    }
}

static void base_state()  // what never changes
{
    static uint32_t __attribute__((aligned(64))) l[1024];
    sceGuInit();
    sceGuStart(GU_DIRECT, l);
    sceGuDrawBuffer(GU_PSM_5551, reinterpret_cast<void*>(FB), 512);
    sceGuDispBuffer(480, 272, nullptr, 512);
    sceGuDepthBuffer(reinterpret_cast<void*>(3 * FB), 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuDepthRange(0, 65535);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST), sceGuDepthMask(1);
    sceGuDisable(GU_CULL_FACE), sceGuDisable(GU_CLIP_PLANES), sceGuDisable(GU_LIGHTING), sceGuDisable(GU_ALPHA_TEST),
        sceGuDisable(GU_BLEND), sceGuDisable(GU_DITHER);
    sceGuShadeModel(GU_FLAT);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuStencilFunc(GU_NOTEQUAL, 0xff, 0xff),
        sceGuStencilOp(GU_KEEP, GU_KEEP, GU_REPLACE);  // (a shadow over a shadow is no darker)
    sceGuFrontFace(GU_CW);
    const ScePspFVector3 up = {0, 1, 0};
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE, &up), sceGuLightAtt(0, 1, 0, 0), sceGuLightMode(GU_SINGLE_COLOR),
        sceGuEnable(GU_LIGHT0);
    sceGuAmbient(0), sceGuColorMaterial(0), sceGuMaterial(GU_AMBIENT | GU_DIFFUSE, 0xffffffff),
        sceGuMaterial(GU_SPECULAR, 0);
    sceGuDisable(GU_FOG), sceGuDisable(GU_COLOR_TEST), sceGuDisable(GU_COLOR_LOGIC_OP);
    sceGuClearColor(0), sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuFinish(), sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
}

static void begin_list(uint32_t* l, int buffer)  // the start of a picture's list
{
    gl = l;
    const uint32_t a = uint32_t(buffer * FB);
    cmd(FBP, a), cmd(FBW, 512), cmd(PSM, 1);
    cmdf(XSCALE, 2048), cmdf(YSCALE, 2048), cmdf(ZSCALE, 65535), cmdf(XPOS, 2048), cmdf(YPOS, 2048), cmdf(ZPOS, 0);
    cmd(OFFX, (2048 - 240) << 4), cmd(OFFY, (2048 - 136) << 4);
    static const float w[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0},
                       pr[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    cmd(WMS);
    for (float f : w) cmdf(WORLD, f);
    cmd(VMS);
    for (float f : w) cmdf(VIEW, f);
    cmd(PMS);
    for (float f : pr) cmdf(PROJ, f);
    cmdf(USCALE, 1), cmdf(VSCALE, 1), cmdf(UOFF, 0), cmdf(VOFF, 0), cmd(TMAP, 0), cmd(TBIAS, 0), cmd(SHADE, 0),
        cmd(AMC, 0xffffff), cmd(AMA, 0xff);
}

static struct {
    uint32_t v60, pic, wait, chip, longest, worst;
} t;  // (times: sixteenths kept, a running average)

// ---- the screen: picture n is drawn in buffer n % 3 and shown by this thread at the first field after it is drawn,
// never two in a field. The main thread starts picture n when n - 2 is on the screen: the buffer, the list and the
// vertices it will use are free by then, and the buttons are as fresh as they would be without the third buffer.
namespace screen {
static int lists[4];
static SceUID drawn = -1, room = -1, thread = -1;
static volatile bool running, numbers;
static volatile int fps, late;
static char text[2][100];
static uint32_t sent, finished;  // (when the chip was given the last list, when it ended the last one)
static void ended(int, void*) {
    const uint32_t now = now_us(), from = int32_t(finished - sent) > 0 ? finished : sent;
    t.chip += (now - from) - t.chip / 16, finished = now;
}

static int show(SceSize, void*) {
    uint32_t last = 0, since = now_us();
    for (int n = 0, count = 0;; n++) {
        sceKernelWaitSema(drawn, 1, nullptr);
        if (!running) return 0;
        sceGeListSync(lists[n & 3], 0);
        const int b = n % 3;
        if (numbers) {
            pspDebugScreenSetOffset(b * FB);
            for (int i = 0; i < 2; i++) pspDebugScreenSetXY(0, i), pspDebugScreenPuts(text[i]);
        }
        sceDisplaySetFrameBuf(reinterpret_cast<void*>(0x44000000 + b * FB), 512, PSP_DISPLAY_PIXEL_FORMAT_5551,
                              PSP_DISPLAY_SETBUF_NEXTVSYNC);
        sceDisplayWaitVblankStart();
        sceKernelSignalSema(room, 1);
        const uint32_t field = sceDisplayGetVcount(), now = now_us();
        if (field - last > 1) late = late + 1;  // (the picture before stayed for two fields)
        last = field;
        if (++count, now - since >= 1000000)
            fps = int((uint64_t(count) * 1000000 + 500000) / (now - since)), count = 0, since = now;
    }
}
static void start() {
    drawn = sceKernelCreateSema("drawn", 0, 0, 4, nullptr), room = sceKernelCreateSema("room", 0, 2, 4, nullptr);
    thread = sceKernelCreateThread("screen", show, 0x10, 0x4000, PSP_THREAD_ATTR_USER, nullptr);
    running = true;
    sceKernelStartThread(thread, 0, nullptr);
}
static void stop() {
    sceGeDrawSync(0), running = false, sceKernelSignalSema(drawn, 1), sceKernelWaitThreadEnd(thread, nullptr);
}
}  // namespace screen

static void progress(int p) {
    static int last = -1;
    if (p == last) return;
    last = p;
    if (store::small)
        pspDebugScreenSetXY(8, 16), pspDebugScreenPrintf("The first time only: making vf.dat from vf.zip ... %d%%", p);
    else
        pspDebugScreenSetXY(20, 16), pspDebugScreenPrintf("Reading vf.zip ... %d%%", p);
}

static void stop(const char* why) {
    pspDebugScreenInit(), pspDebugScreenSetXY(2, 8), pspDebugScreenPrintf("%s\n\n  Press X to leave.", why);
    for (SceCtrlData c; !leaving;) {
        sceCtrlReadBufferPositive(&c, 1);
        if (c.Buttons & PSP_CTRL_CROSS) break;
    }
    sceKernelExitGame();
}

#ifdef VF_CHECK
#include "transform.h"
void set_transform_c(const float* m, const float* light, const projection& p);
void transform_c(const float* rec, int n, seen_point* out);
static void check() {
    const float m[12] = {0.8f, 0.1f, -0.6f, 0.05f, 1.2f, 0.3f, 0.6f, -0.2f, 0.8f, 0.3f, -0.4f, 4.0f},
                l[3] = {0.3f, 0.8f, -0.5f};
    const projection p = {12.5f, -40.0f, 5000.0f, -4900.0f};
    float r[30];
    for (int i = 0; i < 30; i++) r[i] = float((i * 37 % 19) - 9) * 0.11f;
    seen_point a[3], b[3];
    set_transform(m, l, p), transform(r, 3, a), set_transform_c(m, l, p), transform_c(r, 3, b);
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 2; k++)
            printf("%d %d | %d %d   %f | %f   light %f %f | %f %f\n", a[i].p[k].x, a[i].p[k].y, b[i].p[k].x,
                   b[i].p[k].y, a[i].p[k].z.f, b[i].p[k].z.f, a[i].dif, a[i].nz, b[i].dif, b[i].nz);
}
#endif

// The board's memory with the battery (the ranking) and its settings, kept beside the game
static char save_path[280];
static bool load_save(model1& b) {
    FILE* f = fopen(save_path, "rb");
    if (!f) return false;
    static uint8_t a[sizeof b.m_ram_a], e[128];
    const bool ok = fread(a, 1, sizeof a, f) == sizeof a && fread(e, 1, sizeof e, f) == sizeof e;
    fclose(f);
    if (ok) memcpy(b.m_ram_a, a, sizeof a), memcpy(b.eeprom(), e, sizeof e);
    return ok;
}
static void write_save(model1& b) {
    FILE* f = fopen(save_path, "wb");
    if (!f) return;
    fwrite(b.m_ram_a, 1, sizeof b.m_ram_a, f), fwrite(b.eeprom(), 1, 128, f);
    fclose(f);
}

static uint32_t* lists[2];
static uint8_t* verts[2];

int main(int argc, char** argv) {
    const int th = sceKernelCreateThread("callbacks", callbacks, 0x11, 0xfa0, 0, nullptr);
    if (th >= 0) sceKernelStartThread(th, 0, nullptr);
    __asm__ volatile("ctc1 $0, $31");  // (a division by nothing is no reason to stop)
    scePowerSetClockFrequency(333, 333, 166);
    sceCtrlSetSamplingCycle(0), sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    pspDebugScreenInit();
    char folder[256] = "ms0:/PSP/GAME/VirtuaFighterPSP";
    if (argc > 0 && argv[0]) {
        strncpy(folder, argv[0], 255);
        if (char* s = strrchr(folder, '/')) *s = 0;
    }
    roms r;
    if (const char* why = load_roms(folder, r, progress)) stop(why);
    pspDebugScreenSetXY(20, 18), pspDebugScreenPrintf("Preparing the program ...");
#ifdef VF_CHECK
    check();
#endif
    static model1* b = new model1(r);
    video::start(*b);
    if (store::small) {
        back_then::room(*b);  // (now, while there is room)
#ifdef VF_LOG
        const struct mallinfo mi = mallinfo();
        void* most = nullptr;
        int left = 8 << 20;
        while (left && !(most = malloc(size_t(left)))) left -= 16384;
        free(most),
            printf("small memory: in use %d KB, largest free piece %d KB\n", int(mi.uordblks >> 10), left >> 10);
#endif
    }
    {
        extern const uint32_t code_map[];
        extern const int code_map_size;
        for (int i = 0; i < code_map_size; i++) jit::hint(code_map[i]);
    }
    // The board's own start, unseen: its settings (made when it first starts) changed, then up to the first
    // demonstration
    sound::board_start(*b);
    snprintf(save_path, sizeof save_path, "%s/vf.sav", folder);
    const bool kept = load_save(*b);
    snprintf(cfg_path, sizeof cfg_path, "%s/vf.cfg", folder), choices(false);
    menu::start();
    for (int f = 0, set = kept ? 0 : -1; f < 600; f++) {
        static int16_t none[832 * 2];
        b->run_frame(), sound::block(none, 768);
        if (set < 0 && b->set_coin_setting(model1::FREE_PLAY)) set = f, b->set_english(), b->reset();
        if (set >= 0 && f == set + 200) break;
    }
    sound::start();
    for (int i = 0; i < 2; i++)
        lists[i] = static_cast<uint32_t*>(memalign(64, video::LIST_WORDS * 4)),
        verts[i] = static_cast<uint8_t*>(memalign(64, video::VERT_BYTES));
    if (!lists[1] || !verts[0] || !verts[1])
        stop("Not enough memory. Are plugins in use? Switch them off and try again.");
    base_state();
    pspDebugScreenInitEx(reinterpret_cast<void*>(0x44000000), PSP_DISPLAY_PIXEL_FORMAT_5551, 0);
    pspDebugScreenEnableBackColor(1);

    PspGeCallbackData ends = {};
    ends.finish_func = screen::ended;
    const int ends_id = sceGeSetCallback(&ends);
    screen::start();

    uint32_t was = 0;
    bool paused = false;
    int scene_was = 0;
    for (int n = 0; !leaving; n++) {
        const uint32_t w0 = now_us();
        sceKernelWaitSema(screen::room, 1, nullptr);  // picture n - 2 is on the screen
        if (!(n & 63) && scePowerGetCpuClockFrequencyInt() < 333)
            scePowerSetClockFrequency(333, 333, 166);  // (the console has slept)
        SceCtrlData c;
        sceCtrlPeekBufferPositive(&c, 1);
        const uint32_t k = c.Buttons, pressed = k & ~was;
        was = k;
        if (pressed & PSP_CTRL_SELECT) screen::numbers = !screen::numbers, screen::late = 0, t.worst = 0;
        const bool any = c.Lx < 72 || c.Lx > 184 || c.Ly < 72 || c.Ly > 184;
        const uint32_t dirs = k | (any ? (c.Ly < 72 ? PSP_CTRL_UP : 0) | (c.Ly > 184 ? PSP_CTRL_DOWN : 0) |
                                             (c.Lx < 72 ? PSP_CTRL_LEFT : 0) | (c.Lx > 184 ? PSP_CTRL_RIGHT : 0)
                                       : 0);
        static uint32_t dirs_was;
        const uint32_t turned = dirs & ~dirs_was;
        dirs_was = dirs;
        // ---- the pause: from the fighters' meeting to the end of the fight Start is ours, elsewhere the game's; where
        // a fighter is chosen (scene 7) it takes the one on show, as punch does
        const int scene = b->m_ram_b[0x1138];
        const bool ours = scene == 8 || scene == 9;
        if (scene == 9 && scene_was != 9)
            back_then::keep(*b);
        else if (scene != 9 && !paused)
            back_then::have = false;
        scene_was = scene;
        if (paused) {
            unsigned m = 0;
            if (turned & PSP_CTRL_UP) m |= menu::UP;
            if (turned & PSP_CTRL_DOWN) m |= menu::DOWN;
            if (turned & PSP_CTRL_LEFT) m |= menu::LEFT;
            if (turned & PSP_CTRL_RIGHT) m |= menu::RIGHT;
            if (pressed & PSP_CTRL_CROSS) m |= menu::YES;
            if (pressed & PSP_CTRL_CIRCLE) m |= menu::NO;
            const menu::choice what = pressed & PSP_CTRL_START ? menu::CONTINUE : menu::keys(m);
            if (what == menu::RESTART) back_then::go(*b);
            if (what == menu::MAIN_MENU) {  // as switched on again: the records stay
                b->reset();
                for (int f = 0; f < 200; f++) {
                    static int16_t none[832 * 2];
                    b->run_frame(), sound::block(none, 768);
                }
                scene_was = 0;
            }
            if (what != menu::NONE) {
                paused = false, video::over = nullptr, sound::hold(false);
                if (menu::changed) choices(true);
            }
        } else if (ours && pressed & PSP_CTRL_START)
            paused = true, menu::open(back_then::have), video::over = menu::draw, sound::hold(true);
        video::opt.wide = menu::set.wide, video::opt.smooth = menu::set.smooth;

        uint8_t in0 = 0xff, p1 = 0xff;
        if (k & PSP_CTRL_START && !ours) in0 &= uint8_t(~0x10);
        if (dirs & PSP_CTRL_UP) p1 &= uint8_t(~0x20);
        if (dirs & PSP_CTRL_DOWN) p1 &= uint8_t(~0x10);
        if (dirs & PSP_CTRL_LEFT) p1 &= uint8_t(~0x80);
        if (dirs & PSP_CTRL_RIGHT) p1 &= uint8_t(~0x40);
        static const uint32_t punch[2] = {PSP_CTRL_SQUARE, PSP_CTRL_CROSS},
                              guard[2] = {
                                  PSP_CTRL_CROSS,
                                  PSP_CTRL_SQUARE};  // (TYPE B: guard, punch, kick from the left, as on the cabinet)
        if (k & (punch[menu::set.type] | PSP_CTRL_TRIANGLE | PSP_CTRL_RTRIGGER)) p1 &= uint8_t(~1);
        // Start takes the fighter only when it is pressed anew while the choice is on the screen: the press that began
        // the game is still held when the choice appears.
        static int choosing = 0;  // fields the choice has been on the screen
        static bool takes = false;
        choosing = scene == 7 ? choosing + 1 : 0;
        if (choosing > 30 && pressed & PSP_CTRL_START) takes = true;
        if (!choosing || !(k & PSP_CTRL_START)) takes = false;
        if (takes) p1 &= uint8_t(~1);
        if (k & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) p1 &= uint8_t(~2);  // kick
        if (k & (guard[menu::set.type] | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) p1 &= uint8_t(~4);
        static bool let_go;
        if (paused)
            let_go = false;
        else if (!(k & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE | PSP_CTRL_START)))
            let_go = true;
        if (!let_go) p1 |= 7, in0 = 0xff;  // (the button that closed the menu is no blow)
        b->m_inputs[0] = in0, b->m_inputs[1] = p1;

        const uint32_t t0 = now_us();
#ifdef VF_SLOW
        const int waited = store::waited_us;
#endif
        if (!paused) b->run_frame();
#ifdef VF_CHEAT  // (to see every stage soon)
        {
            model1& q = *b;
            const auto at = [&](uint32_t a) {
                return reinterpret_cast<int16_t*>(a >= 0x500000 ? q.m_ram_b + (a - 0x500000)
                                                                : q.m_ram_a + (a - 0x400000));
            };
            uint32_t base;
            memcpy(&base, at(0x50130c), 4);
            const int full = *at(0x501186);
            if (base >= 0x400080 && base < 0x40e000 && full > 0 && full <= 1000) {
                *at(base - 0x2e) = int16_t(full);
                if (*at(base + 0x1800 - 0x2e) > 1) *at(base + 0x1800 - 0x2e) = 1;
            }
        }
#endif
        const uint32_t t1 = now_us();
        uint32_t* const l = lists[n & 1];
        begin_list(l, n % 3);
        int vb = 0;
        video::build(*b, gl, verts[n & 1], &vb);
        sceKernelDcacheWritebackRange(l, unsigned(gl - l) * 4 + 64),
            sceKernelDcacheWritebackRange(verts[n & 1], unsigned(vb) + 64);
#ifdef VF_SLOW  // (the emulator at the pace of a real console, for tests)
        for (const uint32_t to = now_us() + (now_us() - t0 - uint32_t(store::waited_us - waited)) * VF_SLOW / 100;
             int32_t(now_us() - to) < 0;) {}
#endif
        const uint32_t t2 = now_us();
        screen::sent = t2;
        screen::lists[n & 3] =
            sceGeListEnQueue(reinterpret_cast<void*>(uint32_t(uintptr_t(l)) | 0x40000000), nullptr, ends_id, nullptr);
        sceKernelSignalSema(screen::drawn, 1);
        t.v60 += (t1 - t0) - t.v60 / 16, t.pic += (t2 - t1) - t.pic / 16, t.wait += (t0 - w0) - t.wait / 16;
        t.longest = std::max(t.longest, t2 - t0);
        if (n % 30 == 0) {
            t.worst = t.longest, t.longest = 0;  // (the longest of the last half second)
            if (screen::numbers) {
                snprintf(screen::text[0], sizeof screen::text[0],
                         "%2d fps  late %3d  board %4.1f picture %4.1f sound %4.1f free %4.1f ", screen::fps,
                         screen::late, t.v60 / 16000.0f, t.pic / 16000.0f, sound::cost_us / 1000.0f, t.wait / 16000.0f);
                snprintf(screen::text[1], sizeof screen::text[1],
                         "chip %4.1f longest %4.1f  polygons %4d  models %4d KB  code %3d KB ", t.chip / 16000.0f,
                         t.worst / 1000.0f, video::now.polygons, mesh::bytes >> 10, int(jit::st.bytes >> 10));
            }
        }
#ifdef VF_LOG
        {
            static int was;
            if (screen::late != was)
                was = screen::late,
                printf("LATE at %d: work %.1f board %.1f, models made %d, read %d longest %d\n", n, (t2 - t0) / 1000.0f,
                       (t1 - t0) / 1000.0f, mesh::made, store::reads, store::longest_us);
        }
        if (n % 60 == 0)
            printf("AT %d fps %d late %d board %.1f picture %.1f sound %.1f free %.1f chip %.1f longest %.1f\n", n,
                   screen::fps, screen::late, t.v60 / 16000.0f, t.pic / 16000.0f, sound::cost_us / 1000.0f,
                   t.wait / 16000.0f, t.chip / 16000.0f, t.worst / 1000.0f);
#endif
    }
    screen::stop();
    sound::stop();
    write_save(*b);
    if (menu::changed) choices(true);
    sceKernelExitGame();
    return 0;
}
