#include "board.h"
#include "v60jit.h"
#include <cmath>
#include <malloc.h>
#include "store.h"
#include <algorithm>

float sin_table[65536];

model1::model1(const roms& r) : m_rom(r) {
    for (int i = 0; i < 65536; i++) sin_table[i] = sinf(float(i) * (2 * 3.14159265358979f / 65536));
    sin_table[0] = sin_table[0x8000] = 0, sin_table[0x4000] = 1, sin_table[0xc000] = -1;
    m_char_ram = static_cast<uint16_t*>(memalign(64, 0x80000));
    memset(m_char_ram, 0, 0x80000);
    memset(m_ram_a, 0xff, sizeof m_ram_a), memset(m_ram_b, 0, sizeof m_ram_b), memset(m_lists, 0, sizeof m_lists),
        memset(m_tile_ram, 0, sizeof m_tile_ram);
    memset(m_paletteram16, 0, sizeof m_paletteram16), memset(m_color_xlat, 0, sizeof m_color_xlat),
        memset(m_dpram, 0, sizeof m_dpram);
    memset(m_entry_dirty, 1, sizeof m_entry_dirty), memset(m_char_dirty, 1, sizeof m_char_dirty);
    memset(rd, 0, sizeof rd), memset(wr, 0, sizeof wr);
    const auto map = [](uint8_t** t, uint32_t page, uint8_t* p, int n) {
        for (int i = 0; i < n; i++) t[page + i] = p - (page << 16);
    };
    map(rd, 0x20, m_rom.romx, 16), map(rd, 0xfc, m_rom.rom0, 4);
    map(rd, 0x40, m_ram_a, 1), map(wr, 0x40, m_ram_a, 1), map(rd, 0x50, m_ram_b, 4), map(wr, 0x50, m_ram_b, 4);
    map(rd, 0x60, reinterpret_cast<uint8_t*>(m_lists[0]), 1), map(rd, 0x61, reinterpret_cast<uint8_t*>(m_lists[1]), 1);
    map(rd, 0x70, reinterpret_cast<uint8_t*>(m_tile_ram), 1), map(rd, 0x78, reinterpret_cast<uint8_t*>(m_char_ram), 8);
    bank_set(0);
    m_maincpu.irq_vector = [this] {
        for (int i = 0; i < 8; i++)
            if (m_irq_status >> i & 1) {
                m_last_irq = uint8_t(i);
                break;
            }
        return int(m_last_irq);
    };
    jit::attach(*this);
    reset();
}

void model1::bank_set(uint32_t n) {
    m_bank = n & 3;
    for (uint32_t i = 0; i < 16; i++)
        if (!store::small)
            rd[0x10 + i] = m_rom.banks + m_bank * 0x100000 - 0x100000;
        else {  // (a page that is not here is fetched when it is first read: slow_read16)
            uint8_t* const p = store::bank_here(m_bank << 4 | i);
            rd[0x10 + i] = p ? p - (0x100000 + (i << 16)) : nullptr;
        }
}
uint16_t model1::bank_read(uint32_t a) {
    const uint32_t i = a >> 16 & 15;
    store::bank_page(m_bank << 4 | i);
    bank_set(m_bank);  // (another page may have gone for it)
    const uint8_t* const p = rd[0x10 + i] + a;
    return uint16_t(p[0] | p[1] << 8);
}

void model1::reset() {
    m_irq_status = m_last_irq = 0, m_irq_mask = 0xff;
    m_listctl[0] = m_listctl[1] = 0, m_list_written[0] = m_list_written[1] = ~0ull;
    m_uart_txbuf = m_uart_shift = m_uart_rx = -1, m_uart_shift_left = m_uart_rx_left = 0;
    m_io_command = 0, m_io_ack = 0;
    m_copro_fifo_in->clear(), m_copro_fifo_out->clear(), m_copro_wants = 1;
    m_copro_hle_active_list_pos = m_copro_hle_active_list_length = m_copro_hle_list_length = 0;
    m_mat_stack_pos = 0, m_rng = 1, m_acc = 0;
    memset(m_cmat, 0, sizeof m_cmat), m_cmat[0] = m_cmat[4] = m_cmat[8] = 1;
    memset(m_copro_ram_data, 0, sizeof m_copro_ram_data),
        memset(m_v60_copro_ram_latch, 0, sizeof m_v60_copro_ram_latch), m_v60_copro_ram_adr = 0;
    m_maincpu.set_irq_line(CLEAR_LINE);
    m_maincpu.reset();
    jit::reset();
}

// ---- interrupts ----

void model1::irq_raise(int level) {
    m_irq_status |= uint8_t(1 << level);
    m_maincpu.set_irq_line(ASSERT_LINE);
    jit::look();  // (the code stops at the end of its block)
}

void model1::sound_ready() {
    if ((m_uart_txbuf < 0 || m_uart_rx >= 0) && !(m_irq_mask >> 3 & 1)) irq_raise(3);
}

void model1::uart_write(uint8_t v) {
    m_uart_txbuf = v;
    if (m_uart_shift < 0) m_uart_shift = m_uart_txbuf, m_uart_txbuf = -1, m_uart_shift_left = UART_BYTE_CYCLES;
    sound_ready();
}

void model1::uart_tick(int cycles) {
    if (m_uart_shift >= 0 && (m_uart_shift_left -= cycles) <= 0) {
        if (on_sound_byte) on_sound_byte(uint8_t(m_uart_shift));
        m_uart_shift = -1;
        if (m_uart_txbuf >= 0) {
            m_uart_shift = m_uart_txbuf, m_uart_txbuf = -1, m_uart_shift_left += UART_BYTE_CYCLES;
            sound_ready();
        }
    }
    if (m_uart_rx_left > 0) m_uart_rx_left -= cycles;
    if (sound_reply && m_uart_rx < 0 && m_uart_rx_left <= 0)
        if (const int v = sound_reply(); v >= 0) m_uart_rx = v, m_uart_rx_left = UART_BYTE_CYCLES, sound_ready();
}

void model1::timer_tick(int cycles) {
    for (int t = 0; t < 2; t++) {
        if (!m_timer_period[t]) continue;
        m_timer_remain[t] -= cycles;
        while (m_timer_remain[t] <= 0) {
            if (!(m_irq_mask & 1)) irq_raise(0);
            m_timer_remain[t] += 0x800 * m_timer_period[t];
        }
    }
}

// ---- the I/O board's stand-in (MAME 0.190's) ----

uint8_t model1::io_board_r(int index) {
    if (index < 0x08) return 0x00;
    if (index < 0x0b) return m_inputs[index - 0x08];
    if (index < 0x10) return index == 0x0f ? m_lamps : 0xff;
    if (index == 0x20) return m_io_command;
    if (index == 0x21) return 0x40;
    return m_dpram[index];
}

void model1::io_board_w(int index, uint8_t data) {
    if (index == 0x0f) {
        m_lamps = data;
        return;
    }
    if (index == 0x20) {
        m_io_command = data, m_io_ack = data == 3 ? CPU_CLOCK / 10 : CPU_CLOCK / 100000;
        return;
    }
    m_dpram[index] = data;
}

// ---- memory ----

uint8_t model1::read8(uint32_t a) {
    a &= 0xffffff;
    if (uint8_t* p = rd[a >> 16]) return p[a];
    return uint8_t(slow_read16(a & ~1u) >> ((a & 1) * 8));
}
uint16_t model1::read16(uint32_t a) {
    a &= 0xffffff;
    if (uint8_t* p = rd[a >> 16]) return uint16_t(p[a] | p[a + 1] << 8);
    if (a & 1) return uint16_t(read8(a) | read8(a + 1) << 8);
    return slow_read16(a);
}
uint32_t model1::read32(uint32_t a) {
    a &= 0xffffff;
    if (uint8_t* p = rd[a >> 16]) {
        uint32_t v;
        memcpy(&v, p + a, 4);
        return v;
    }
    if ((a >> 17) == (0xd80000 >> 17) && !(a & 3)) return m_v60_copro_fifo_r = copro_take();
    return read16(a) | uint32_t(read16(a + 2)) << 16;
}
void model1::write8(uint32_t a, uint8_t v) {
    a &= 0xffffff;
    if (uint8_t* p = wr[a >> 16]) {
        p[a] = v;
        return;
    }
    slow_write16(a & ~1u, uint16_t(v << ((a & 1) * 8)), (a & 1) ? 0xff00 : 0x00ff);
}
void model1::write16(uint32_t a, uint16_t v) {
    a &= 0xffffff;
    if (uint8_t* p = wr[a >> 16]) {
        p[a] = uint8_t(v), p[a + 1] = uint8_t(v >> 8);
        return;
    }
    if (a & 1) {
        write8(a, uint8_t(v)), write8(a + 1, uint8_t(v >> 8));
        return;
    }
    slow_write16(a, v, 0xffff);
}
void model1::write32(uint32_t a, uint32_t v) {
    a &= 0xffffff;
    if (uint8_t* p = wr[a >> 16]) {
        memcpy(p + a, &v, 4);
        return;
    }
    if ((a >> 17) == (0xd80000 >> 17) && !(a & 3)) {
        m_v60_copro_fifo_w = v;
        copro_push(v);
        return;
    }
    write16(a, uint16_t(v)), write16(a + 2, uint16_t(v >> 16));
}

// The program's block moves, a piece of a page at a time: most fill the tiles' memory between two scenes
void model1::copy(uint32_t to, uint32_t from, uint32_t n) {
    while (n) {
        to &= 0xffffff, from &= 0xffffff;
        uint32_t k = std::min(n, std::min(0x10000 - (to & 0xffff), 0x10000 - (from & 0xffff)));
        const uint8_t* s = rd[from >> 16];
        uint8_t* d = wr[to >> 16];
        const uint32_t page = to >> 16;
        const bool over = to - from < k;  // (onto what is still to be read: one by one)
        if (s && d && !over)
            memcpy(d + to, s + from, k);
        else if (s && !over && page >= 0x78 && page < 0x80 && !((to | from | k) & 1)) {
            uint8_t* c = reinterpret_cast<uint8_t*>(m_char_ram) + (to - 0x780000);
            k = std::min(k, 32 - (to & 31));
            if (memcmp(c, s + from, k))
                memcpy(c, s + from, k), m_char_dirty[(to - 0x780000) >> 5] = 1, m_chars_dirty = true;
        } else if (n >= 2 && !((to | from) & 1) && k >= 2)
            k = 2, write16(to, read16(from));
        else
            k = 1, write8(to, read8(from));
        to += k, from += k, n -= k;
    }
}

uint16_t model1::slow_read16(uint32_t a) {
    if (store::small && a >= 0x100000 && a < 0x200000) return bank_read(a);
    switch (a >> 16) {
    case 0x68: return a < 0x680002 ? m_listctl[0] | 0x30 : a < 0x680004 ? m_listctl[1] : 0xffff;
    case 0x90: return a < 0x904000 ? m_paletteram16[(a - 0x900000) >> 1] : 0xffff;
    case 0x91: return a < 0x91c000 ? m_color_xlat[(a - 0x910000) >> 1] : 0xffff;
    case 0xc0: return a < 0xc01000 ? uint16_t(0xff00 | io_board_r((a - 0xc00000) >> 1 & 0x7ff)) : 0xffff;
    case 0xc4:
        if (a == 0xc40000) {
            const uint8_t v = m_uart_rx >= 0 ? uint8_t(m_uart_rx) : 0;
            m_uart_rx = -1;
            return uint16_t(0xff00 | v);
        }
        if (a == 0xc40002)
            return uint16_t(0xff80 | (m_uart_txbuf < 0 ? 1 : 0) | (m_uart_rx >= 0 ? 2 : 0) |
                            (m_uart_txbuf < 0 && m_uart_shift < 0 ? 4 : 0));
        return 0xffff;
    case 0xd0:
    case 0xd1: return v60_copro_ram_adr_r(0, 0xffff);
    case 0xd2:
    case 0xd3: return v60_copro_ram_r(a >> 1 & 1, 0xffff);
    case 0xd8:
    case 0xd9: return v60_copro_fifo_r(a >> 1 & 1, 0xffff);
    case 0xdc:
    case 0xdd: return 0xffff;
    case 0xe0:
        if (a == 0xe00002) return m_irq_mask;
        if (a >= 0xe0000c && a < 0xe00010) {
            const int t = a >> 1 & 1;
            if (m_timer_period[t]) m_timer_val[t] = uint16_t(m_timer_remain[t] / 0x800);
            return m_timer_val[t];
        }
        return 0xffff;
    }
    return a < 0x100000 ? 0 : 0xffff;
}

void model1::slow_write16(uint32_t a, uint16_t v, uint16_t mask) {
    const auto combine = [&](uint16_t& d) { d = uint16_t((d & ~mask) | (v & mask)); };
    switch (a >> 16) {
    case 0x60:
    case 0x61: {  // the first write to a list in a frame: noted, the rest go straight to it
        const int l = a >> 16 & 1;
        combine(m_lists[l][(a & 0xffff) >> 1]);
        m_list_written[l] = m_frame;
        wr[0x60 + l] = reinterpret_cast<uint8_t*>(m_lists[l]) - (0x600000 + (l << 16));
        return;
    }
    case 0x68:
        if (a < 0x680004) combine(m_listctl[(a - 0x680000) >> 1]);
        return;
    case 0x70: {
        const uint32_t o = (a - 0x700000) >> 1;
        const uint16_t was = m_tile_ram[o];
        combine(m_tile_ram[o]);
        if (m_tile_ram[o] != was) {
            if (o < 0x4000)
                m_entry_dirty[o] = 1, m_entries_dirty = true;
            else if (o >= 0x6000 && o < 0x7000)
                m_mask_dirty = true;
        }
        return;
    }
    case 0x78:
    case 0x79:
    case 0x7a:
    case 0x7b:
    case 0x7c:
    case 0x7d:
    case 0x7e:
    case 0x7f: {
        const uint32_t o = (a - 0x780000) >> 1;
        const uint16_t was = m_char_ram[o];
        combine(m_char_ram[o]);
        if (m_char_ram[o] != was) m_char_dirty[o >> 4] = 1, m_chars_dirty = true;
        return;
    }
    case 0x90:
        if (a < 0x904000) {
            uint16_t& d = m_paletteram16[(a - 0x900000) >> 1];
            const uint16_t was = d;
            combine(d);
            if (d != was) m_pal_gen++;
        }
        return;
    case 0x91:
        if (a < 0x91c000) {
            combine(m_color_xlat[(a - 0x910000) >> 1]);
            m_xlat_gen++;
        }
        return;
    case 0xc0:
        if (a < 0xc01000 && mask & 0xff) io_board_w((a - 0xc00000) >> 1 & 0x7ff, uint8_t(v));
        return;
    case 0xc4:
        if (a == 0xc40000 && mask & 0xff) uart_write(uint8_t(v));
        return;
    case 0xd0:
    case 0xd1: v60_copro_ram_adr_w(0, v, mask); return;
    case 0xd2:
    case 0xd3: v60_copro_ram_w(a >> 1 & 1, v, mask); return;
    case 0xd8:
    case 0xd9:
        v60_copro_fifo_w(a >> 1 & 1, v, mask);
        if (a >> 1 & 1 && --m_copro_wants <= 0) copro_run();
        return;
    case 0xe0:
        if (a == 0xe00000 && mask & 0xff) {
            if (uint8_t(v) == 0x10)
                m_irq_status = 0, m_maincpu.set_irq_line(CLEAR_LINE);
            else if (uint8_t(v) == 0x20) {
                m_irq_status &= uint8_t(~(1 << m_last_irq));
                if (!m_irq_status) m_maincpu.set_irq_line(CLEAR_LINE);
            }
        } else if (a == 0xe00002 && mask & 0xff)
            m_irq_mask = uint8_t(v), sound_ready();
        else if (a == 0xe00004 && mask & 0xff && (v & 0xf) == 1)
            bank_set(v >> 4 & 7);
        else if (a == 0xe00006)
            combine(m_timer_mode);
        else if (a >= 0xe00008 && a < 0xe0000c) {
            const int t = a >> 1 & 1;
            m_timer_period[t] = v, m_timer_remain[t] = 0x800 * v;
        }
        return;
    }
}

// ---- a frame ----

// The list to show: a selected one that the game has not touched in a while, when the other was just written, is an old
// picture (the name entry flips the selection every frame but writes only one).
int model1::picture_list() const {
    int cur = listctl_now() & 0x40 ? 1 : 0;
    const auto age = [&](int b) { return m_list_written[b] == ~0ull ? ~0ull : m_frame - m_list_written[b]; };
    if (age(cur) > 8 && age(cur ^ 1) <= 2) cur ^= 1;
    return cur;
}

#ifdef VF_LOCKSTEP
void (*slice_hook)(model1&, int);
#endif

void model1::run_frame() {
    wr[0x60] = wr[0x61] = nullptr;
    for (int line = 0; line < V_TOTAL; line += LINES_A_SLICE) {
        if (line == VBLANK_LINE) {
            if (!(m_irq_mask >> 1 & 1)) irq_raise(1);
            if (on_vblank) on_vblank(*this);
            if ((m_listctl[0] & 4) && (m_frame & 1)) m_listctl[0] ^= 0x40;
        }
        constexpr int n = CYCLES_PER_LINE * LINES_A_SLICE;
#ifdef VF_LOCKSTEP
        if (slice_hook)
            slice_hook(*this, n);
        else
#endif
            jit::run(n);
        timer_tick(n);
        if (m_io_command && (m_io_ack -= n) <= 0) m_io_command = 0;
        uart_tick(n);
    }
    m_listctl[0] = listctl_now();
    m_frame++;
    if (store::small && !(m_frame & 255)) store::bank_age(), bank_set(m_bank);
}

// ---- settings: "SEGA" in words 0-1, a CRC-16 (XMODEM) of words 8-63 in word 4, the coin setting in word 8's high byte
// ----

template <class F>
static bool edit_settings(uint8_t* image, F edit) {
    uint16_t e[64];
    for (int i = 0; i < 64; i++) e[i] = uint16_t(image[2 * i] << 8 | image[2 * i + 1]);
    if (e[0] != 0x5345 || e[1] != 0x4741 || !edit(e)) return false;
    uint16_t crc = 0;
    for (int i = 8; i < 64; i++)
        for (uint8_t byte : {uint8_t(e[i] >> 8), uint8_t(e[i])}) {
            crc ^= uint16_t(byte << 8);
            for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
        }
    e[4] = uint16_t(crc << 8 | crc >> 8);
    for (int i = 0; i < 64; i++) image[2 * i] = uint8_t(e[i] >> 8), image[2 * i + 1] = uint8_t(e[i]);
    return true;
}
bool model1::set_coin_setting(int v) {
    return edit_settings(eeprom(), [&](uint16_t* e) {
        if (((e[8] & 0xff00) | (e[10] >> 8)) == v) return false;
        e[8] = uint16_t((e[8] & 0x00ff) | (v & 0xff00)), e[10] = uint16_t((e[10] & 0x00ff) | ((v & 0xff) << 8));
        return true;
    });
}
bool model1::set_english()  // the rules between the demonstrations and the text screens
{
    return edit_settings(eeprom(), [&](uint16_t* e) {
        if ((e[13] & 0xff) == 1) return false;
        e[13] = uint16_t((e[13] & 0xff00) | 1);
        return true;
    });
}
