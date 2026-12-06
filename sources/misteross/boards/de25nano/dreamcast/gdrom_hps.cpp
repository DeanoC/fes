// Private exact-package diagnostic client. Run on the leased DE25 HPS after
// the volatile package is active, before releasing the Dreamcast guest.
#include "native/dreamcast/gdrom_host.h"
#include "native/linux/mmio.hpp"

#include <array>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {
volatile std::sig_atomic_t stop = 0;

void request_stop(int) { stop = 1; }

class MediaRegisters {
public:
    uint32_t read(DreamcastGdromHost::Register reg) {
        uint32_t result = 0;
        __sync_synchronize();
        const auto error = mmio_.Read32(DreamcastGdromHost::cpu_base + reg, &result);
        __sync_synchronize();
        if (!error.ok())
            throw std::runtime_error("GD-ROM register read failed");
        return result;
    }

    void write(DreamcastGdromHost::Register reg, uint32_t data) {
        __sync_synchronize();
        const auto error = mmio_.Write32(DreamcastGdromHost::cpu_base + reg, data);
        __sync_synchronize();
        if (!error.ok())
            throw std::runtime_error("GD-ROM register write failed");
    }

    uint32_t trace(unsigned index) {
        write(DreamcastGdromHost::TraceIndex, index);
        return read(DreamcastGdromHost::TraceData);
    }

private:
    mister::native::LinuxMmio mmio_;
};

void video_boot_control(MediaRegisters& regs, std::string_view command) {
    if (regs.trace(0xa0) != 0x56425431)
        throw std::runtime_error("boot video trace is missing from the active bitstream");
    uint32_t status = regs.trace(0xa1);
    if (command != "--video-boot-report") {
        if (status & 0x80)
            throw std::runtime_error("select the 239-line mode before releasing the Dreamcast guest");
        const unsigned mode = command == "--demand-scanout-239" ? 2 : command == "--enable-scanout-239" ? 1 : 0;
        regs.write(DreamcastGdromHost::TraceData, 0x56494400 | mode);
        if ((regs.trace(0xa6) & 0x13) != (mode | (mode == 1 ? 0x10 : 0)))
            throw std::runtime_error("239-line scanout control did not take effect");
        std::printf("scanout_239_mode=%u\n", mode);
        return;
    }
    const uint32_t counts = regs.trace(0xa2);
    const uint32_t last_in = regs.trace(0xa3), last_out = regs.trace(0xa4), tick = regs.trace(0xa5);
    const unsigned length = status & 31;
    if (length > 16)
        throw std::runtime_error("invalid video boot trace length");
    std::printf("tick=%u scanout_239=%u running=%u overflow=%u vblank_in=%u vblank_out=%u "
                "last_vblank_in=%u last_vblank_out=%u\n", tick, (status >> 6) & 1, (status >> 7) & 1,
                (status >> 5) & 1, counts >> 16, counts & 0xffff, last_in, last_out);
    const uint32_t demand = regs.trace(0xa6), demand_vblanks = regs.trace(0xa7);
    std::printf("scanout_239_mode=%u requested=%u latched=%u first_request_vblank=%u first_latch_vblank=%u\n",
                demand & 3, (demand >> 2) & 1, (demand >> 3) & 1, demand_vblanks >> 16, demand_vblanks & 0xffff);
    std::puts("tick,writes,vblank_in,vblank_out,fb_r_ctrl,fb_r_size");
    for (unsigned i = 0; i < length; ++i) {
        const unsigned base = 0xc0 + i * 4;
        const uint32_t at = regs.trace(base), labels = regs.trace(base + 1);
        const uint32_t control = regs.trace(base + 2), size = regs.trace(base + 3);
        std::printf("%u,%u,%u,%u,%08x,%08x\n", at, labels & 3, labels >> 17,
                    (labels >> 2) & 0x7fff, control, size);
    }
}
// Exclusive owner of the trace selector while sampling. GD-ROM service uses
// independent registers and can run concurrently.
void frame_profile(MediaRegisters& regs) {
    using namespace std::chrono_literals;
    if (regs.trace(0x99) != 0x50524631)
        throw std::runtime_error("frame profiler is missing from the active bitstream");
    std::puts("frame,start,done,write_stalls,texture_stalls,divisions,scan,scan_tick,field_address");
    uint32_t prev_frame = ~0u, prev_scan = ~0u;
    const auto end = std::chrono::steady_clock::now() + 60s;
    while (!stop && std::chrono::steady_clock::now() < end) {
        std::array<uint32_t, 9> data;
        for (unsigned i = 0; i < data.size(); ++i)
            data[i] = regs.trace(0x90 + i);
        if (data[0] != prev_frame || data[6] != prev_scan) {
            std::printf("%u,%u,%u,%u,%u,%u,%u,%u,%u\n", data[0], data[1], data[2],
                        data[3], data[4], data[5], data[6], data[7], data[8]);
            prev_frame = data[0];
            prev_scan = data[6];
        }
        std::this_thread::sleep_for(2ms);
    }
}
}

int main(int argc, char* argv[]) {
    const std::string_view image = argc == 2 ? argv[1] : "";
    const bool empty_drive = image == "--no-disc";
    const bool video_boot = image == "--video-boot-report" ||
                            image == "--disable-scanout-239" || image == "--enable-scanout-239" ||
                            image == "--demand-scanout-239";
    if (image != "--frame-profile" && !video_boot && !empty_drive &&
        (image.size() < 4 || image.substr(image.size() - 4) != ".gdi")) {
        std::fprintf(stderr, "usage: gdrom-hps <read-only .gdi | --no-disc | --frame-profile | --video-boot-report | "
                            "--disable-scanout-239 | --enable-scanout-239 | --demand-scanout-239>\n");
        return 2;
    }
    try {
        // Preserve the last completed drive command when the guest stalls.
        std::setvbuf(stdout, nullptr, _IOLBF, 0);
        MediaRegisters registers;
        if (image == "--frame-profile") {
            frame_profile(registers);
            return 0;
        }
        if (video_boot) {
            video_boot_control(registers, image);
            return 0;
        }
        DreamcastGdromHost drive;
        if (!empty_drive && !drive.mount(argv[1], true))
            throw std::runtime_error("could not mount GDI");
        if (registers.read(DreamcastGdromHost::Id) != DreamcastGdromHost::id)
            throw std::runtime_error("the active FPGA does not expose the Dreamcast GD-ROM endpoint");
        std::signal(SIGINT, request_stop);
        std::signal(SIGTERM, request_stop);
        std::puts("READY Dreamcast HPS GD-ROM");
        std::fflush(stdout);
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;
        const auto start = Clock::now();
        while (!stop) {
            const auto elapsed = Clock::now() - start;
            if (elapsed >= 10min)
                throw std::runtime_error("diagnostic exceeded its 10 minute cap");
            const uint64_t cycle = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count() / 5;
            if (!drive.poll(registers, cycle))
                throw std::runtime_error("unexpected Dreamcast GD-ROM transaction");
            if (!(registers.read(DreamcastGdromHost::Status) & 1))
                std::this_thread::sleep_for(1ms);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
