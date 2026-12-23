// The Model 1 board as Virtua Fighter uses it, for the PSP: the V60's memory, interrupts, timers, the serial line to
// the sound board, the I/O board's stand-in, and the TGP coprocessor as C functions (tgp.cpp, MAME's simulation). After
// Virtua Fighter Recomp (MIT) and MAME's Model 1 driver (BSD-3-Clause, copyright-holders: Olivier Galibert).
#pragma once
#include <cstdint>
#include <cstring>
#include "../up/core/v60_device.h"

#define TGP_FUNCTION(name) void name()
#define M1_LOG(...) ((void)0)
#define COMBINE_DATA(varptr) (*(varptr) = (*(varptr) & ~mem_mask) | (data & mem_mask))
enum { MAT_STACK_SIZE = 32 };

// the coprocessor's queues
struct u32_fifo {
    static constexpr unsigned N =
        64;  // (a power of two; the game never holds more than 29. Small: it goes round and round the cache)
    uint32_t q[N];
    unsigned head = 0, tail = 0;
    void push(uint32_t v) {
#ifdef VF_LOCKSTEP
        static unsigned most;
        if (tail - head > most) most = tail - head, (void)0;
#endif
        q[tail++ & (N - 1)] = v;
    }
    uint32_t pop() { return head == tail ? 0 : q[head++ & (N - 1)]; }
    uint32_t peek(int i) const { return q[(head + i) & (N - 1)]; }
    size_t size() const { return tail - head; }
    bool is_empty() const { return head == tail; }
    void clear() { head = tail = 0; }
};

extern float sin_table[65536];  // of the board's 16-bit angles

// what the ROM files make: only the parts of the 32 MB space that have something in them
struct roms {
    uint8_t* romx = nullptr;       // 200000-2fffff
    uint8_t* rom0 = nullptr;       // fc0000-ffffff
    uint8_t* banks = nullptr;      // 1000000-13fffff (four of 1 MB), seen at 100000-1fffff
    uint32_t* polygons = nullptr;  // 16 MB
    size_t polygon_words = 0;
    uint8_t *sndcpu = nullptr, *pcm1 = nullptr, *pcm2 = nullptr;
};

class model1 : public v60_bus {
  public:
    static constexpr int V_TOTAL = 424, VBLANK_LINE = 384, CPU_CLOCK = 16000000;
    static constexpr int CYCLES_PER_LINE = 656, LINES_A_SLICE = 4;  // 16 MHz, 656 dots a line
    static constexpr int UART_BYTE_CYCLES = 5120;                   // ten bits at 31250 baud
    enum { LIST_WORDS = 0x8000 };

    model1(const roms& r);
    void reset();
    void run_frame();

    v60_device m_maincpu{*this};
    roms m_rom;
    uint64_t m_frame = 0;
    uint8_t m_inputs[3] = {0xff, 0xff, 0xff};

    // ---- memory. rd/wr: for each 64 KB of the V60's 16 MB where they are here less their address, or 0: read8 ..
    // write32 know
    uint8_t *rd[256], *wr[256];
    alignas(64) uint8_t m_ram_a[0x10000], m_ram_b[0x40000];             // 400000 (battery), 500000
    alignas(64) uint16_t m_lists[2][LIST_WORDS];                        // 600000, 610000: the display lists
    alignas(64) uint16_t m_tile_ram[0x8000];                            // 700000: maps, scroll, windows
    uint16_t* m_char_ram;                                               // 780000: 512 KB of tiles
    alignas(64) uint16_t m_paletteram16[0x2000], m_color_xlat[0x6000];  // 900000, 910000
    uint16_t m_listctl[2];
    uint64_t m_list_written[2];
    uint8_t m_dpram[0x800];

    // what changed, for the picture (video.cpp takes and clears them)
    alignas(64) uint8_t m_entry_dirty[0x4000], m_char_dirty[0x4000];
    bool m_entries_dirty = true, m_chars_dirty = true, m_mask_dirty = true, m_all_dirty = true;
    uint32_t m_pal_gen = 1, m_xlat_gen = 1;

    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    uint32_t read32(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    void write32(uint32_t a, uint32_t v) override;
    void copy(uint32_t to, uint32_t from, uint32_t bytes) override;
    uint8_t io_read8(uint32_t a) override { return read8(a); }
    uint16_t io_read16(uint32_t a) override { return read16(a); }
    uint32_t io_read32(uint32_t a) override { return read32(a); }
    void io_write8(uint32_t a, uint8_t v) override { write8(a, v); }
    void io_write16(uint32_t a, uint16_t v) override { write16(a, v); }
    void io_write32(uint32_t a, uint32_t v) override { write32(a, v); }

    // ---- interrupts
    void irq_raise(int level);
    bool m_irq_new = false;  // raised since the code last looked
    // ---- the serial line: bytes to the sound board, and from it
    void (*on_sound_byte)(uint8_t) = nullptr;
    int (*sound_reply)() = nullptr;  // a byte from the sound board, or -1
    void sound_ready();

    // ---- the display lists (video.cpp)
    uint16_t listctl_now() const {
        return m_listctl[0] & 4 ? m_listctl[0] : uint16_t((m_listctl[0] & ~0x40) | (m_listctl[0] & 8 ? 0x40 : 0));
    }
    int picture_list() const;  // which of the two is to be shown
    void (*on_vblank)(model1&) = nullptr;
    bool m_render_done = false;

    // ---- settings in the I/O board's EEPROM
    static constexpr int FREE_PLAY = 0x1901;
    bool set_coin_setting(int v);
    bool set_english();
    uint8_t* eeprom() { return m_dpram + 0x100; }

  private:
    uint16_t slow_read16(uint32_t a);
    void slow_write16(uint32_t a, uint16_t v, uint16_t mask);
    void bank_set(uint32_t base);
    uint16_t bank_read(uint32_t a);  // from a page that was not at hand
    uint32_t m_bank = 0;
    uint8_t io_board_r(int index);
    void io_board_w(int index, uint8_t data);
    void uart_write(uint8_t v);
    void uart_tick(int cycles);
    void timer_tick(int cycles);

    uint8_t m_irq_status = 0, m_last_irq = 0, m_irq_mask = 0xff;
    uint16_t m_timer_period[2]{}, m_timer_val[2]{}, m_timer_mode = 0;
    int m_timer_remain[2]{};
    int m_uart_txbuf = -1, m_uart_shift = -1, m_uart_shift_left = 0, m_uart_rx = -1, m_uart_rx_left = 0;
    uint8_t m_io_command = 0, m_lamps = 0;
    int m_io_ack = 0;

    // ---- the TGP (tgp.cpp)
  public:
    // (a function runs when all its words are there: until then a word is only kept)
    void copro_push(uint32_t v) {
        m_in_q.push(v);
        if (--m_copro_wants <= 0) copro_run();
    }
    void copro_run();
    uint32_t copro_take() { return m_out_q.pop(); }

  private:
    u32_fifo m_in_q, m_out_q;
    u32_fifo *m_copro_fifo_in = &m_in_q, *m_copro_fifo_out = &m_out_q;
    struct data_region {
        u32 none = 0;
        u32& as_u32(size_t) { return none; }
        size_t bytes() const { return 0; }
    } m_copro_data_region;  // (the other games' tracks)
    data_region* m_copro_data = &m_copro_data_region;
    void fifoout_push(uint32_t data);
    void fifoout_push_f(float data);
    uint32_t fifoin_pop();
    float fifoin_pop_f();
    uint16_t ram_get_i();
    float ram_get_f();
    u32 m_v60_copro_fifo_r = 0, m_v60_copro_fifo_w = 0;
    offs_t m_pushpc = 0;
    uint32_t m_rng = 1;
    int m_rand() {
        m_rng = m_rng * 1103515245 + 12345;
        return int((m_rng >> 16) & 0x7fff);
    }
    u32 m_copro_hle_active_list_pos = 0, m_copro_hle_active_list_length = 0;
    void copro_hle_vf();
    int m_copro_wants = 1;
    typedef void (model1::*tgp_func)();
    struct function {
        tgp_func cb;
        int count;
    };
    static float tsin(s16 angle);
    static float tcos(s16 angle);
    static const struct function ftab_vf[];
    uint32_t m_copro_hle_list_length = 0;
    float m_cmat[12]{};
    float m_mat_stack[MAT_STACK_SIZE][12]{};
    float m_mat_vector[21][12]{};
    int32_t m_mat_stack_pos = 0;
    float m_acc = 0;
    float m_tgp_vf_xmin = 0, m_tgp_vf_xmax = 0, m_tgp_vf_zmin = 0, m_tgp_vf_zmax = 0;
    float m_tgp_vf_ygnd = 0, m_tgp_vf_yflr = 0, m_tgp_vf_yjmp = 0;
    float m_tgp_vr_circx = 0, m_tgp_vr_circy = 0, m_tgp_vr_circrad = 0;
    float m_tgp_vr_cbox[12]{};
    int m_tgp_vr_select = 0;
    float m_tgp_int_px = 0, m_tgp_int_py = 0, m_tgp_int_pz = 0;
    uint32_t m_tgp_int_adr = 0;
    uint16_t m_v60_copro_ram_adr = 0;
    uint16_t m_v60_copro_ram_latch[2]{};
    uint16_t m_copro_hle_ram_scan_adr = 0;
    uint32_t m_copro_ram_data[0x8000]{};
    float m_tgp_vr_base[4]{};
    int m_ccount = 0;
    u16 v60_copro_ram_adr_r(offs_t offset, u16 mem_mask);
    void v60_copro_ram_adr_w(offs_t offset, u16 data, u16 mem_mask);
    u16 v60_copro_ram_r(offs_t offset, u16 mem_mask);
    void v60_copro_ram_w(offs_t offset, u16 data, u16 mem_mask);
    u16 v60_copro_fifo_r(offs_t offset, u16 mem_mask);
    void v60_copro_fifo_w(offs_t offset, u16 data, u16 mem_mask);
#include "tgp_list.inc"
};
