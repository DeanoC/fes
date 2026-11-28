#include "bios_gdrom.h"

#include <cassert>

int main() {
    constexpr uint32_t base = 0x005f7000;
    BiosGdrom drive;
    uint64_t cycle = 0;
    const auto access = [&](unsigned offset, uint8_t mask, bool write, unsigned value = 0) {
        uint32_t result = 0;
        const bool accepted = drive.access(base + offset, cycle, mask, write, value, result);
        assert(accepted);
        return result;
    };
    const auto send_packet = [&](unsigned features, unsigned opcode, unsigned size) {
        access(0x84, 1, true, features);
        assert(access(0x9c, 1, true, 0xa0) == 0x80);
        drive.tick(++cycle);
        assert(access(0x18, 1, false) == 0x80);
        cycle += 127;
        drive.tick(cycle);
        assert(access(0x18, 1, false) == 0x48);
        assert(access(0x88, 1, false) == 1);
        assert(!drive.interrupt());
        access(0x80, 3, true, opcode);
        access(0x80, 3, true, 0);
        access(0x80, 3, true, size);
        for (int i = 0; i < 3; ++i)
            access(0x80, 3, true, 0);
    };

    for (unsigned opcode : {0x30u, 0x31u}) {
        send_packet(1, opcode, 0);
        assert(!drive.unsupported());
        assert(drive.interrupt());
        assert(access(0x18, 1, false) == 0x41);
        assert(access(0x88, 1, false) == 3);
        assert(access(0x84, 1, false) == 0x20);
        assert(access(0x9c, 1, false) == 0x41);
        assert(!drive.interrupt());
    }

    send_packet(0, 0x13, 10);
    assert(access(0x9c, 1, false) == 0x48);
    assert(access(0x90, 1, false) == 10);
    for (unsigned word : {0xf0u, 2u, 0u, 0u, 0x3au})
        assert(access(0x80, 3, false) == word);
    assert(drive.interrupt());
}
