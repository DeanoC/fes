#include "Vfes_dreamcast_gdrom.h"
#include "gdrom_host.h"

#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>

class Test {
public:
    Test() {
        dut_.reset = 1;
        dut_.running = 0;
        dut_.host_address = dut_.host_read = dut_.host_write = 0;
        dut_.host_writedata = 0;
        dut_.host_byteenable = 15;
        dut_.pio_valid = dut_.pio_address = dut_.pio_mask = dut_.pio_write = 0;
        dut_.g2_valid = dut_.g2_pio = dut_.g2_write = dut_.g2_address = dut_.g2_mask = dut_.g2_wdata = 0;
        dut_.pio_wdata = dut_.dma_ready = 0;
        tick();
        dut_.reset = 0;
        assert(read(DreamcastGdromHost::Id) == DreamcastGdromHost::id);
        dut_.running = 1;
        tick();
        tick();
    }

    void mount(const char* path) { assert(drive_.mount(path)); }

    uint32_t read(unsigned offset) {
        dut_.host_address = offset;
        dut_.host_read = 1;
        tick();
        assert(dut_.host_readdatavalid);
        dut_.host_read = 0;
        return dut_.host_readdata;
    }

    void write(unsigned offset, uint32_t data) {
        dut_.host_address = offset;
        dut_.host_writedata = data;
        dut_.host_write = 1;
        tick();
        assert(dut_.host_writeresponsevalid);
        dut_.host_write = 0;
    }

    uint32_t access(unsigned address, unsigned mask, bool write = false, uint32_t value = 0) {
        dut_.pio_valid = 1;
        dut_.pio_address = 0x005f7000 | address;
        dut_.pio_mask = mask;
        dut_.pio_write = write;
        dut_.pio_wdata = value;
        tick();
        assert(!dut_.pio_ready && !dut_.dma_valid);
        // A stalled request remains stable even if the host does not poll.
        tick();
        assert(!dut_.pio_ready);
        poll();
        assert(dut_.pio_ready);
        tick();
        assert(bool(dut_.pio_rvalid) == !write);
        dut_.pio_valid = 0;
        dut_.eval();
        const auto reply = dut_.pio_rdata;
        tick();
        return reply;
    }

    uint32_t g2(unsigned address, bool write, uint32_t value = 0) {
        dut_.g2_valid = dut_.g2_pio = 1;
        dut_.g2_address = address;
        dut_.g2_mask = 15;
        dut_.g2_write = write;
        dut_.g2_wdata = value;
        tick();
        assert(!dut_.g2_ready && !dut_.pio_ready);
        poll();
        assert(dut_.g2_ready && !dut_.pio_ready);
        const auto reply = dut_.g2_rdata;
        tick();
        dut_.g2_valid = 0;
        assert(!dut_.pio_rvalid);
        tick();
        return reply;
    }

    void send(bool dma, const std::array<uint8_t, 12>& packet) {
        access(0x84, 1, true, dma);
        access(0x9c, 1, true, 0xa0);
        assert(access(0x18, 1) == 0x80);
        cycle_ += 128;
        poll();
        assert(access(0x18, 1) == 0x48);
        for (unsigned index = 0; index < packet.size(); index += 2)
            access(0x80, 3, true, packet[index] | (packet[index + 1] << 8));
    }

    void check_word(bool dma, unsigned pattern, unsigned offset) {
        uint32_t expected = 0;
        for (unsigned lane = 0; lane < (dma ? 4u : 2u); ++lane)
            expected |= uint32_t(uint8_t((offset + lane) ^ pattern)) << (lane * 8);
        if (!dma) {
            assert(access(0x80, 3) == expected);
            return;
        }
        poll();
        assert(dut_.dma_valid && dut_.dma_data == expected);
        const auto consumed = read(DreamcastGdromHost::Consumed);
        poll();
        assert(dut_.dma_valid && dut_.dma_data == expected && read(DreamcastGdromHost::Consumed) == consumed);
        dut_.dma_ready = 1;
        tick();
        dut_.dma_ready = 0;
        assert(!dut_.dma_valid);
        poll();
        assert(read(DreamcastGdromHost::Consumed) == consumed + 1);
    }

    void reset_drive(bool dma) {
        if (dma) {
            poll();
            assert(dut_.dma_valid); // Abort with a staged but unaccepted word.
        }
        access(0x18, 1, true, 4);
        assert(access(0x18, 1) == 0x80);
        assert(!dut_.dma_valid && !dut_.irq);
        access(0x18, 1, true, 0);
        cycle_ += 128;
        poll();
        assert(access(0x18, 1) == 0);
        assert(access(0x8c, 1) == 0x81);
    }

private:
    Vfes_dreamcast_gdrom dut_;
    DreamcastGdromHost drive_;
    uint64_t cycle_ = 0;

    void tick() {
        dut_.clk = 0;
        dut_.eval();
        dut_.clk = 1;
        dut_.eval();
        ++cycle_;
    }

    void poll() { assert(drive_.poll(*this, cycle_)); }
};

int main(int argc, char** argv) {
    assert(argc == 2);
    const auto media = std::filesystem::path(argv[1]);
    {
        std::ofstream gdi(media);
        gdi << "3\n1 0 4 2048 low.bin 0\n2 450 0 2352 audio.raw 0\n3 45000 4 2048 high.bin 0\n";
        std::ofstream low(media.parent_path() / "low.bin", std::ios::binary);
        std::ofstream audio(media.parent_path() / "audio.raw", std::ios::binary);
        std::ofstream high(media.parent_path() / "high.bin", std::ios::binary);
        low.seekp(450 * 2048 - 1);
        low.put(0);
        audio.seekp(750 * 2352 - 1);
        audio.put(0);
        for (unsigned pattern : {0x65u, 0x3cu})
            for (unsigned index = 0; index < 2048; ++index)
                high.put(static_cast<char>(index ^ pattern));
    }
    Test test;
    test.mount(argv[1]);
    assert(test.access(0x8c, 1) == 0x81);
    test.g2(0x00702800, true, 0x010d);
    assert(test.g2(0x00702800, false) == 0x010d);
    assert(test.g2(0x00600004, false) == 0x10);
    const std::array<uint8_t, 12> read_sectors{0x30, 0x24, 0, 0xb0, 0x5e, 0, 0, 0, 0, 0, 2};
    for (bool dma : {false, true}) {
        test.send(dma, read_sectors);
        const unsigned width = dma ? 4 : 2;
        for (unsigned offset = 0; offset < 64; offset += width)
            test.check_word(dma, 0x65, offset);
        test.reset_drive(dma);
        test.send(dma, read_sectors);
        for (unsigned pattern : {0x65u, 0x3cu}) {
            if (!dma)
                assert(test.access(0x9c, 1) == 0x48);
            for (unsigned offset = 0; offset < 2048; offset += width)
                test.check_word(dma, pattern, offset);
        }
        assert(test.access(0x9c, 1) == 0x40);
    }
    std::puts("PASS Dreamcast HPS GDI PIO and DMA sector reads with reset-and-retry");
}
