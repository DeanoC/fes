#include "Vfes_dreamcast_pvr_display.h"

#include <cassert>
#include <cstdint>

// Replay the BIOS scan registers and read SPG_STATUS through its registered
// bus port. A polling CPU must see the sync pulse assert and then clear.
int main() {
    Vfes_dreamcast_pvr_display display;
    const auto tick = [&] {
        display.clk = 0;
        display.eval();
        display.clk = 1;
        display.eval();
    };
    const auto write = [&](unsigned offset, uint32_t value) {
        display.reg_address = (0x005f8000 + offset) >> 2;
        display.reg_wdata = value;
        display.reg_wstrb = 15;
        display.reg_valid = 1;
        tick();
        display.reg_valid = 0;
        tick();
    };

    display.reset = 1;
    display.reference_tick = 1;
    tick();
    display.reset = 0;
    write(0x008, 0);
    write(0x044, 0);
    write(0x0d0, 0x00000150);
    write(0x0d8, 0x020c0359);
    write(0x0d4, 0x007e0345);
    write(0x0dc, 0x00240204);
    write(0x0e0, 0x07d6c63f);
    write(0x044, 5); // Framebuffer enabled, divided pixel clock.

    display.reg_address = 0x005f810c >> 2;
    display.reg_wstrb = 0;
    display.reg_valid = 1;
    unsigned rising = 0, falling = 0;
    bool previous_sync = false;
    for (unsigned step = 0; step < 2 * 858 * 525; ++step) {
        const unsigned line = display.raster_y;
        const bool sync = line < 6;
        const bool blank = display.hblank || display.vblank;
        tick();
        assert(display.reg_rvalid && (display.reg_rdata & 1023) == line);
        assert(bool(display.reg_rdata & (1 << 11)) == blank);
        assert(bool(display.reg_rdata & (1 << 13)) == sync);
        if (step) {
            rising += sync && !previous_sync;
            falling += !sync && previous_sync;
        }
        previous_sync = sync;
    }
    assert(rising && falling);
}
