#include "bios_gdrom.h"

#include <cassert>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    assert(argc == 2);
    constexpr uint32_t base = 0x005f7000;
    BiosGdrom drive;
    uint64_t cycle = 0;
    const auto access = [&](unsigned offset, uint8_t mask, bool write, unsigned value = 0) {
        uint32_t result = 0;
        const bool accepted = drive.access(base + offset, cycle, mask, write, value, result);
        assert(accepted);
        return result;
    };
    const auto send_packet = [&](unsigned features, std::array<uint8_t, 12> bytes) {
        access(0x84, 1, true, features);
        assert(access(0x9c, 1, true, 0xa0) == 0x80);
        drive.tick(++cycle);
        assert(access(0x18, 1, false) == 0x80);
        cycle += 127;
        drive.tick(cycle);
        assert(access(0x18, 1, false) == 0x48);
        assert(access(0x88, 1, false) == 1);
        assert(!drive.interrupt());
        for (unsigned i = 0; i < bytes.size(); i += 2)
            access(0x80, 3, true, bytes[i] | (bytes[i+1] << 8));
    };

    for (unsigned opcode : {0x30u, 0x31u}) {
        send_packet(1, {uint8_t(opcode)});
        assert(!drive.dma_valid());
        assert(!drive.unsupported());
        assert(drive.interrupt());
        assert(access(0x18, 1, false) == 0x41);
        assert(access(0x88, 1, false) == 3);
        assert(access(0x84, 1, false) == 0x20);
        assert(access(0x9c, 1, false) == 0x41);
        assert(!drive.interrupt());
    }

    send_packet(0, {0x13, 0, 0, 0, 10});
    assert(access(0x9c, 1, false) == 0x48);
    assert(access(0x90, 1, false) == 10);
    for (unsigned word : {0xf0u, 2u, 0u, 0u, 0x3au})
        assert(access(0x80, 3, false) == word);
    assert(drive.interrupt());

    const auto pio = [&](std::array<uint8_t, 12> packet, unsigned size) {
        send_packet(0, packet);
        assert(access(0x9c, 1, false) == 0x48);
        assert((access(0x94, 1, false) << 8 | access(0x90, 1, false)) == size);
        std::vector<uint8_t> bytes;
        while (bytes.size() < size) {
            auto word = access(0x80, 3, false);
            bytes.push_back(word);
            if (bytes.size() < size)
                bytes.push_back(word >> 8);
        }
        assert(access(0x9c, 1, false) == 0x40);
        return bytes;
    };

    {
        std::ofstream file(argv[1], std::ios::binary);
        file.put('x');
    }
    BiosGdrom malformed;
    assert(!malformed.mount(argv[1]));
    {
        std::ofstream file(argv[1], std::ios::binary);
        for (unsigned sector = 0; sector < 3; ++sector)
            for (unsigned i = 0; i < 2048; ++i)
                file.put(static_cast<char>(i + sector));
    }
    assert(drive.mount(argv[1]));
    assert(access(0x8c, 1, false) == 0x11);
    send_packet(0, {0});
    assert(access(0x9c, 1, false) == 0x40);
    assert(pio({0x10, 0, 1, 0, 4}, 4) == std::vector<uint8_t>({0x10, 0x41, 1, 1}));
    assert(pio({0x15, 0, 0, 0, 6}, 6) == std::vector<uint8_t>({1, 0, 1, 0, 0, 153}));
    assert(pio({0x15, 0, 1, 0, 6}, 6) == std::vector<uint8_t>({1, 0, 1, 0, 0, 150}));
    auto toc = pio({0x14, 0, 0, 1, 152}, 408);
    std::vector<uint8_t> expected_toc(408, 0xff);
    const std::array<uint8_t, 12> summary{0x41,1,0,0, 0x41,1,0,0, 0x41,0,0,153};
    std::copy(summary.begin(), summary.end(), expected_toc.begin() + 396);
    expected_toc[0] = 0x41;
    expected_toc[1] = expected_toc[2] = 0;
    expected_toc[3] = 150;
    assert(toc == expected_toc);

    const auto reject = [&](std::array<uint8_t, 12> packet, unsigned asc) {
        send_packet(1, packet);
        assert(!drive.dma_valid() && drive.interrupt());
        assert(access(0x9c, 1, false) == 0x41 && access(0x84, 1, false) == 0x50);
        auto sense = pio({0x13, 0, 0, 0, 10}, 10);
        assert(sense[2] == 5 && sense[8] == asc);
    };
    reject({0x30,0x24,0,0,152,0,0,0,0,0,2}, 0x21); // Range crosses lead-out.
    reject({0x30,0x21,0,0,150,0,0,0,0,0,1}, 0x24); // Unsupported MSF addressing.
    send_packet(1, {0x30,0x20,0,0,151,0,0,0,0,0,2});
    for (unsigned sector = 1; sector <= 2; ++sector) {
        for (unsigned i = 0; i < 2048; i += 4) {
            uint32_t expected = 0;
            for (unsigned lane = 0; lane < 4; ++lane)
                expected |= uint32_t(uint8_t(i + sector + lane)) << (8 * lane);
            assert(drive.dma_valid() && !drive.interrupt() && drive.dma_word() == expected);
            drive.tick(cycle += 7); // No ready handshake during this interval.
            assert(drive.dma_valid() && drive.dma_word() == expected);
            drive.accept_word();
        }
    }
    assert(!drive.dma_valid() && drive.interrupt() && access(0x9c, 1, false) == 0x40);

    drive = BiosGdrom{};
    {
        std::ofstream file(argv[1], std::ios::binary);
        file.seekp(45000 * 2048);
        for (unsigned i = 0; i < 2048; ++i)
            file.put(static_cast<char>(i ^ 0x65));
    }
    assert(drive.mount(argv[1], true));
    assert(access(0x8c, 1, false) == 0x81);
    assert(pio({0x15, 0, 2, 0, 6}, 6) == std::vector<uint8_t>({1, 0, 3, 0, 0xb0, 0x5e}));
    toc = pio({0x14, 1, 0, 1, 152}, 408);
    assert(toc[0] == 0xff && toc[8] == 0x41 && toc[9] == 0 && toc[10] == 0xb0 && toc[11] == 0x5e);
    assert(toc[397] == 3 && toc[401] == 3);
    reject({0x30, 0x24, 0, 2, 88, 0, 0, 0, 0, 0, 1}, 0x21); // Audio track.
    auto data = pio({0x30, 0x24, 0, 0xb0, 0x5e, 0, 0, 0, 0, 0, 1}, 2048);
    for (unsigned i = 0; i < data.size(); ++i)
        assert(data[i] == uint8_t(i ^ 0x65));
    assert(!drive.dma_valid());

    const auto version = pio({0x11, 0, 18, 0, 8}, 8);
    assert(std::string(version.begin(), version.end()) == "Rev 6.43");
    send_packet(0, {0x70, 0x1f});
    assert(access(0x9c, 1, false) == 0x40);
    const auto security = pio({0x71, 0x1f}, 130);
    assert(security[1] == 3 && security[2] == 0x1f);

    send_packet(0, {0x12, 0, 6, 0, 1});
    assert(access(0x9c, 1, false) == 0x48 && access(0x88, 1, false) == 0);
    access(0x80, 3, true, 0x21);
    assert(pio({0x11, 0, 6, 0, 1}, 1) == std::vector<uint8_t>({0x21}));
}
