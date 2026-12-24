// POKEY silence (builds 9i, 9j): one and two POKEY cores fall silent when the
// cart is turned off over USB (9i), when PHI2 stops -- the console switched
// off with the FPGA on USB power -- and when PHI2 floats and is noise (9j);
// and they come back in their power-on state. The audio is judged by the PWM
// pin's duty (1/256). Bus helpers are copied from sim/devcart/tb.cpp.
#include "Vdevcart_top.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static const int BAUD = 8;          // clocks per UART bit (-GBAUD_DIV=8)
static Vdevcart_top *top;
static long cyc = 0;
static std::string rx_text;         // everything the FPGA sent

// UART decoder state
static int rx_prev = 1, rx_ctr = -1, rx_bit = 0, rx_sh = 0;

static int bg = 0;   // 1: PHI2 runs (1.79 MHz) between our CPU cycles; 2: random noise
static long bgph = 0;
static void tick() {
    if (bg == 1) { bgph++; top->phi2 = (bgph % 38) >= 19; }
    else if (bg == 2) top->phi2 = (rand() % 7) == 0;
    top->clk27 = 0; top->eval();
    top->clk27 = 1; top->eval();
    cyc++;
    int tx = top->uart_txd;
    if (rx_ctr < 0) {
        if (rx_prev == 1 && tx == 0) { rx_ctr = BAUD + BAUD / 2 - 1; rx_bit = 0; rx_sh = 0; }
    } else if (rx_ctr == 0) {
        if (rx_bit < 8) { rx_sh |= tx << rx_bit; rx_bit++; rx_ctr = BAUD - 1; }
        else { rx_text.push_back((char)rx_sh); rx_ctr = -1; }
    } else rx_ctr--;
    rx_prev = tx;
}
static void ticks(int n) { while (n--) tick(); }

static void uart_send(uint8_t b) {
    top->uart_rxd = 0; ticks(BAUD);
    for (int i = 0; i < 8; i++) { top->uart_rxd = (b >> i) & 1; ticks(BAUD); }
    top->uart_rxd = 1; ticks(BAUD * 2);
}
static void uart_send(const std::vector<uint8_t> &v) { for (uint8_t b : v) uart_send(b); }

// wait for a line starting at offset `from` in rx_text
static std::string wait_line(size_t &from, long max_cycles = 20000000) {
    long t0 = cyc;
    while (cyc - t0 < max_cycles) {
        size_t nl = rx_text.find('\n', from);
        if (nl != std::string::npos && nl > from) {
            std::string l = rx_text.substr(from, nl - from);
            from = nl + 1;
            return l;
        }
        if (nl != std::string::npos) from = nl + 1;   // skip empty lines
        tick();
    }
    fprintf(stderr, "timeout waiting for UART reply\n");
    exit(2);
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; if (fails < 20) { fprintf(stderr, "FAIL @%ld: ", cyc); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } } while (0)

// ---------------- cart model (sg9: 17 banks, POKEY at $450) ----------------
static const int NBANKS = 17;
static std::vector<uint8_t> rom;
static int bank8000 = 1;
static uint8_t expect(uint16_t a) {
    int bank = (a >= 0xC000) ? NBANKS - 1 : (a >= 0x8000) ? bank8000 : 0;
    return rom[bank * 0x4000 + (a & 0x3FFF)];
}

// ---------------- bus drivers ----------------
// Present an address; with skew, A14/A15 arrive one clock after A0-A13.
static void set_addr(uint16_t a, bool skew) {
    if (skew) {
        top->a = (top->a & 0xC000) | (a & 0x3FFF);
        tick();
    }
    top->a = a;
}

static int max_lat = 0, lat_hist[64];
static long halted_clocks = 0;
static int glitch = 0;           // GLITCH=1: random 1-clock PHI2 spikes (the console is noisy)
static int rwglitch = 0;         // RWGLITCH=1: a 1-clock R/W-low spike at the end of read cycles
static int aglitch = 0;          // AGLITCH=1: a 1-clock A15 spike just before the CPU latches read data
static void spike(int level) { int keep = top->phi2; top->phi2 = level; tick(); top->phi2 = keep; }

// MARIA-style read: address held `hold` clocks, data must be right by `deadline`.
static void dma_read(uint16_t a, int hold, int deadline, bool skew) {
    top->rw = 1; top->halt = 0;
    set_addr(a, skew);
    int first_ok = -1;
    uint8_t exp = expect(a);
    for (int t = 0; t < hold; t++) {
        tick();
        bool ok = top->buf_dir && top->d__en == 0xFF && top->d__out == exp;
        if (ok && first_ok < 0) first_ok = t + 1;
        if (!ok) first_ok = -1;                    // must stay valid once valid
    }
    CHECK(first_ok >= 0 && first_ok <= deadline,
          "DMA read $%04X: valid from clock %d (deadline %d), got %02X exp %02X",
          a, first_ok, deadline, top->d__out, exp);
    if (first_ok > max_lat) max_lat = first_ok;
    if (first_ok >= 0 && first_ok < 64) lat_hist[first_ok]++;
}

// recent CPU cycles, printed when a check fails
struct Hist { uint16_t a; bool w; uint8_t d; int bank; };
static Hist hist_ring[8]; static int hist_pos = 0;
static void dump_hist() {
    for (int i = 0; i < 8; i++) {
        Hist &h = hist_ring[(hist_pos + i) % 8];
        fprintf(stderr, "   %s $%04X %02X (model bank8000 %d)\n", h.w ? "W" : "R", h.a, h.d, h.bank);
    }
}
// 6502 cycle at 1.79 MHz: 45 clocks, PHI2 high for the second half.
static void cpu_cycle_(uint16_t a, bool write, uint8_t wdata, bool check);
static void cpu_cycle(uint16_t a, bool write, uint8_t wdata, bool check = true) { if (bg == 1) { while (bgph % 38 != 1) tick(); } int k = bg; bg = 0; cpu_cycle_(a, write, wdata, check); top->rw = 1; top->a = 0x1800; bg = k; }
static void cpu_cycle_(uint16_t a, bool write, uint8_t wdata, bool check) {
    hist_ring[hist_pos] = {a, write, wdata, bank8000}; hist_pos = (hist_pos + 1) % 8;
    if (!top->halt) { top->halt = 1; ticks(32); }   // after DMA the 6502's next cycle starts ~32 clocks after HALT rises (capture)
    top->halt = 1;
    top->phi2 = 0;
    top->rw = write ? 0 : 1;
    set_addr(a, (rand() % 4) == 0);
    ticks(10);
    // Sally stops while HALT is low (our copy engine pulls it via Q1)
    while (top->halt_pull) { top->halt = 0; tick(); halted_clocks++; }
    top->halt = 1;
    ticks(5);
    if (glitch && rand() % 3 == 0) spike(1);     // spike during PHI2 low
    ticks(5);
    top->phi2 = 1;
    int spike_at = (glitch && rand() % 3 == 0) ? 3 + rand() % 6 : -1;
    for (int t = 0; t < 23; t++) {
        if (t == spike_at) { spike(0); continue; } // dropout during PHI2 high
        if (rwglitch && !write && t == 22 && rand() % 2) {   // R/W spike as PHI2 is about to fall
            top->rw = 0; tick(); top->rw = 1; continue;
        }
        if (aglitch && !write && t == 19 && rand() % 2) {    // address spike, 4 clocks before the latch
            uint16_t keep = top->a; top->a = keep ^ 0x8000; tick(); top->a = keep; continue;
        }
        if (write) {
            if (t >= 8) top->d = wdata;        // data valid ~100 ns into PHI2
            CHECK(!top->buf_dir, "cart drove the bus during a write to $%04X", a);
        }
        tick();
    }
    if (!write && check) {
        uint8_t exp = expect(a);
        bool cart = a >= 0x4000;
        if (cart) {
            CHECK(top->buf_dir && top->d__out == exp, "CPU read $%04X got %02X exp %02X (dir %d)",
                  a, top->d__out, exp, top->buf_dir);
            if (!(top->buf_dir && top->d__out == exp)) dump_hist();
        }
        else CHECK(!top->buf_dir, "cart drove non-cart address $%04X", a);
    }
    top->phi2 = 0;
    tick();
    if (write && a >= 0x8000 && a < 0xC000) {
        bank8000 = (wdata & 15) + 1;
        // A real 6502 fetches the next opcode after a write: the cart's HALT pull
        // lands in that read cycle, never in another write. (The cart judges a
        // write by the HALT state before its cycle began -- see cart_bus.v.)
        cpu_cycle((uint16_t)(0xC000 + (rand() & 0x3FFF)), false, 0);
    }
}

// duty of the PWM pin over n clocks, in 1/256ths
static int duty(int n = 256 * 64) { int h = 0; for (int i = 0; i < n; i++) { tick(); h += top->audio; } return h * 256 / n; }
static void pk(uint16_t a, uint8_t v) { cpu_cycle(a, true, v, false); }

static const int WIN = 65536;
static void play(int pokey) {
    pk(0x045F, 0x03); pk(0x0451, 0x1F);
    if (pokey == 5) { pk(0x044F, 0x03); pk(0x0441, 0x1F); }
}
static void run_case(int pokey, const char *name) {
    size_t rp = rx_text.size();
    bg = 1; ticks(2 * WIN);                      // console on
    uart_send({'C', 1, 0, 1, 15, 1, 1, 16, (uint8_t)pokey, 1});
    std::string l = wait_line(rp);
    CHECK(l == "OK", "config reply %s", l.c_str());
    ticks(2 * WIN);
    play(pokey);
    int d1 = duty();
    int d2 = -1;
    if (pokey == 5) { pk(0x0451, 0x00); d2 = duty(); pk(0x0451, 0x1F); }
    bg = 0; top->phi2 = 0;                        // console off: PHI2 stops
    int d3a = duty(WIN);                          // first window: still sounding (3 bad windows needed)
    ticks(4 * WIN);
    int d3 = duty();
    bg = 1; ticks(3 * WIN);                       // console on again: POKEY back in its power-on state
    int d4 = duty();
    play(pokey);
    int d5 = duty();
    bg = 2; ticks(5 * WIN);                       // console off, input floating (noise)
    int d6 = duty();
    bg = 1; ticks(3 * WIN); play(pokey);
    uart_send('X'); l = wait_line(rp);            // cart off over USB (9i)
    int d7 = duty();
    printf("%-6s playing %3d  2nd-only %3d  off(1st win) %3d  off %3d  on-again %3d  replay %3d  noise %3d  cart-off %3d\n",
           name, d1, d2, d3a, d3, d4, d5, d6, d7);
    CHECK(d1 > 0, "%s: no sound", name);
    CHECK(d3 == 0, "%s: sound with PHI2 stopped", name);
    CHECK(d4 == 0, "%s: sound after console on again", name);
    CHECK(d5 > 0, "%s: no sound after replay", name);
    CHECK(d6 == 0, "%s: sound with floating PHI2", name);
    CHECK(d7 == 0, "%s: sound after cart off", name);
    if (pokey == 5) CHECK(d2 > 0, "dual: 2nd POKEY silent");
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vdevcart_top;
    top->uart_rxd = 1; top->phi2 = 0; top->rw = 1; top->halt = 1; top->a = 0; top->d = 0xFF; top->sd_miso = 1;
    ticks(3000);
    rom.assign(NBANKS * 0x4000, 0xEA);
    size_t rp = 0;
    uint32_t n = rom.size();
    uart_send({'L', (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16)});
    uart_send(rom);
    std::string l = wait_line(rp);
    printf("L -> %s\n", l.c_str());
    run_case(2, "single");
    run_case(5, "dual");
    printf(fails ? "FAILED (%d)\n" : "PASS\n", fails);
    return fails != 0;
}
