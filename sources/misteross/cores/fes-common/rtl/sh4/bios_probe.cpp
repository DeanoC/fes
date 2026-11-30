#if FES_BIOS_AXI_VRAM
#include "Vfes_de25_dreamcast_system.h"
#include "bios_checkpoint.h"
using BiosSystem = Vfes_de25_dreamcast_system;
#else
#include "Vfes_sh4_bram_system.h"
using BiosSystem = Vfes_sh4_bram_system;
#endif
#include "bios_scene_capture.h"
#include "bios_gdrom.h"
#include "bios_maple_pad.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <string>
#include <string_view>
#include <vector>

#ifndef FES_BIOS_BOARD_LOADER
#define FES_BIOS_BOARD_LOADER 0
#endif

namespace {
constexpr uint32_t rom_capacity = 2 * 1024 * 1024;
constexpr uint32_t flash_base = 0x00200000;
constexpr uint32_t flash_size = 128 * 1024;
constexpr uint32_t ram_base = 0x0c000000;
constexpr uint32_t ram_end = 0x10000000;
constexpr uint32_t ram_capacity = 16 * 1024 * 1024;
constexpr uint32_t physical_mask = 0x1fffffff;
constexpr uint32_t cpu_hz = 200000000;
#if FES_BIOS_AXI_VRAM
constexpr unsigned cpu_clocks_per_bus = 2;
#else
constexpr unsigned cpu_clocks_per_bus = 1;
#endif
constexpr uint32_t rtc_hz = 32768;
constexpr uint32_t aica_sample_hz = 44100;
constexpr uint32_t pvr_reference_mhz = 27;
constexpr bool internal_holly = FES_BIOS_INTERNAL_HOLLY != 0;
constexpr unsigned frame_width = 640, frame_height = 480;

std::vector<uint8_t> japanese_flash_settings() {
    constexpr std::string_view factory_record = "00000Dreamcast  ";
    constexpr std::string_view partition_signature = "KATANA_FLASH____";
    std::vector<uint8_t> flash(flash_size, 0xff);

    // The factory record has a second copy within the protected sector.
    for (const auto offset : {0x1a000u, 0x1a0a0u})
        std::copy(factory_record.begin(), factory_record.end(), flash.begin() + offset);

    constexpr std::array<uint32_t, 3> partition_offsets{0x1c000, 0x10000, 0x00000};
    for (unsigned i = 0; i < partition_offsets.size(); ++i) {
        const auto offset = partition_offsets[i];
        std::copy(partition_signature.begin(), partition_signature.end(), flash.begin() + offset);
        flash[offset + 16] = 2 + i;
        flash[offset + 17] = 0;
    }
    return flash;
}

class PvrMemory {
    static constexpr uint32_t bank_size = 4 * 1024 * 1024;
    std::vector<uint8_t> vram_ = std::vector<uint8_t>(2 * bank_size);
    std::array<uint8_t, 4096> palette_{};
    std::array<std::array<uint8_t, 2>, 128> fog_{};

public:
    template<class Archive> void checkpoint(Archive& a) {
        a(vram_, palette_, fog_);
    }
    const std::vector<uint8_t>& bytes() const { return vram_; }
    uint32_t access(uint32_t address, bool write, uint8_t mask, uint32_t wdata) {
        uint8_t* word;
        unsigned lanes = 4;
        if (address >= 0x005f9000 && address < 0x005fa000) {
            word = &palette_[address - 0x005f9000];
        } else if (address >= 0x005f8200 && address < 0x005f8400) {
            auto& entry = fog_[(address - 0x005f8200) >> 2];
            word = entry.data();
            lanes = entry.size();
        } else {
            // Each 16 MiB aperture has 8 MiB populated on a retail Dreamcast.
            if (address & (2 * bank_size))
                return 0xffffffff;
            const uint32_t offset = address & (2 * bank_size - 1);
            // Store in 64-bit aperture order, with four bytes from each bank.
            const bool linear_aperture = (address & 0x01000000) != 0;
            const uint32_t interleaved = ((offset & (bank_size - 4)) << 1) |
                                         ((offset & bank_size) >> 20) | (offset & 3);
            word = &vram_[linear_aperture ? interleaved : offset];
        }

        uint32_t rdata = 0;
        for (unsigned lane = 0; lane < lanes; ++lane) {
            if (write && (mask & (1u << lane)))
                word[lane] = static_cast<uint8_t>(wdata >> (8 * lane));
            rdata |= uint32_t(word[lane]) << (8 * lane);
        }
        return rdata;
    }
};

#if FES_BIOS_AXI_VRAM
// Functional 256-bit LPDDR4 user-port model. AW and W can arrive in
// either order. Return separate responses and insert independent stalls.
class AxiMemory {
    static constexpr uint32_t bios_offset = 0x800000, flash_offset = 0xa00000, ram_offset = 0x1000000;
    std::vector<uint8_t>& rom_;
    std::vector<uint8_t>& flash_;
    std::vector<uint8_t>& ram_;
    bool have_address_ = false, have_data_ = false;
    bool read_reply_ = false, write_reply_ = false;
    bool read_visible_ = false, write_visible_ = false;
    uint32_t write_base_ = 0, write_mask_ = 0;
    std::array<uint32_t, 8> write_line_{}, read_line_{};

public:
    uint64_t bios_reads = 0, flash_reads = 0, ram_writes = 0;
    uint32_t highest_rom_word = 0;
    bool payload_marker = false;

    template<class Archive> void checkpoint(Archive& a) {
        a(have_address_, have_data_, read_reply_, write_reply_, read_visible_, write_visible_,
          write_base_, write_mask_, write_line_, read_line_, bios_reads, flash_reads, ram_writes, highest_rom_word, payload_marker);
    }
    AxiMemory(std::vector<uint8_t>& rom, std::vector<uint8_t>& flash, std::vector<uint8_t>& ram)
        : rom_(rom), flash_(flash), ram_(ram) {}

#if FES_BIOS_BOARD_LOADER
    bool calibrated = true, controller_reset = false, stall_write_data = false, stall_read_reply = false;
    bool waiting_for_write_data() const { return have_address_ && !have_data_; }
    bool waiting_for_read_reply() const { return read_reply_ && !read_visible_; }
#endif

    void drive(BiosSystem& cpu, uint64_t cycle) {
        cpu.memory_ready = cycle >= 12;
        cpu.axi_awready = cpu.memory_ready && !have_address_ && !write_reply_ && cycle % 3 != 0;
        cpu.axi_wready = cpu.memory_ready && !have_data_ && !write_reply_ && cycle % 5 != 0;
        cpu.axi_arready = cpu.memory_ready && !read_reply_ && cycle % 4 != 0;
        bool allow_read_reply = true;
#if FES_BIOS_BOARD_LOADER
        cpu.memory_reset = controller_reset;
        cpu.memory_ready &= calibrated && !controller_reset;
        if (controller_reset) {
            have_address_ = have_data_ = false;
            read_reply_ = write_reply_ = read_visible_ = write_visible_ = false;
            cpu.axi_awready = cpu.axi_wready = cpu.axi_arready = 0;
        }
        cpu.axi_wready &= !stall_write_data;
        allow_read_reply = !stall_read_reply;
#endif
        read_visible_ |= read_reply_ && cycle % 3 != 1 && allow_read_reply;
        write_visible_ |= write_reply_ && cycle % 5 != 1;
        cpu.axi_rvalid = read_visible_;
        cpu.axi_bvalid = write_visible_;
        cpu.axi_rlast = 1;
        cpu.axi_rresp = 0;
        cpu.axi_bresp = 0;
        for (unsigned word = 0; word < read_line_.size(); ++word)
            cpu.axi_rdata[word] = read_line_[word];
    }

    bool accept(const BiosSystem& cpu, PvrMemory& vram) {
        constexpr uint32_t aperture = 0x04000000, vram_size = 8 * 1024 * 1024;
        const auto valid_line = [](uint32_t base) {
            return (base & 31) == 0 && (base < flash_offset + flash_size ||
                   (base >= ram_offset && base < ram_offset + ram_capacity));
        };
        if (cpu.vram_fault)
            return false;
        if (cpu.axi_bvalid && cpu.axi_bready)
            write_reply_ = write_visible_ = false;
        if (cpu.axi_rvalid && cpu.axi_rready)
            read_reply_ = read_visible_ = false;
        if (cpu.axi_awvalid && cpu.axi_awready) {
            write_base_ = cpu.axi_awaddr;
            if (!valid_line(write_base_))
                return false;
            have_address_ = true;
        }
        if (cpu.axi_wvalid && cpu.axi_wready) {
            for (unsigned word = 0; word < write_line_.size(); ++word)
                write_line_[word] = cpu.axi_wdata[word];
            write_mask_ = cpu.axi_wstrb;
            have_data_ = true;
        }
        if (have_address_ && have_data_) {
            if (write_base_ < vram_size) {
                for (unsigned word = 0; word < write_line_.size(); ++word)
                    vram.access(aperture + write_base_ + word * 4, true,
                                (write_mask_ >> (4 * word)) & 15, write_line_[word]);
            } else {
                const bool bios = write_base_ < flash_offset;
                if (bios && !FES_BIOS_BOARD_LOADER)
                    return false;
                const bool work_ram = write_base_ >= ram_offset;
                auto& bytes = bios ? rom_ : work_ram ? ram_ : flash_;
                const uint32_t offset = write_base_ - (bios ? bios_offset : work_ram ? ram_offset : flash_offset);
                for (unsigned byte = 0; byte < 32; ++byte)
                    if ((write_mask_ >> byte) & 1)
                        bytes[offset + byte] = uint8_t(write_line_[byte / 4] >> (8 * (byte % 4)));
                ram_writes += work_ram;
                payload_marker |= work_ram && offset == 0x40000 && (write_mask_ & 15) == 15 &&
                                  write_line_[0] == 0x46455344;
            }
            have_address_ = have_data_ = false;
            write_reply_ = true;
        }
        if (cpu.axi_arvalid && cpu.axi_arready) {
            if (!valid_line(cpu.axi_araddr))
                return false;
            const uint32_t base = cpu.axi_araddr;
            if (base < vram_size) {
                for (unsigned word = 0; word < read_line_.size(); ++word)
                    read_line_[word] = vram.access(aperture + base + word * 4, false, 0, 0);
            } else {
                const bool bios = base < flash_offset, work_ram = base >= ram_offset;
                const auto& bytes = bios ? rom_ : work_ram ? ram_ : flash_;
                const uint32_t offset = base - (bios ? bios_offset : work_ram ? ram_offset : flash_offset);
                for (unsigned word = 0; word < read_line_.size(); ++word) {
                    uint32_t value = 0;
                    for (unsigned lane = 0; lane < 4; ++lane)
                        value |= uint32_t(bytes[offset + word * 4 + lane]) << (8 * lane);
                    read_line_[word] = value;
                }
                bios_reads += bios;
                flash_reads += !bios && !work_ram;
                if (bios)
                    highest_rom_word = std::max(highest_rom_word, offset + 28);
            }
            read_reply_ = true;
        }
        return true;
    }
};

#if FES_BIOS_BOARD_LOADER
bool test_board_loader(BiosSystem& cpu, AxiMemory& memory, uint64_t limit,
                       const std::vector<uint8_t>& rom, const std::vector<uint8_t>& flash) {
    constexpr uint32_t result_address = 0x01040000, pass = 0x44435244;
    constexpr uint32_t scratch = 0x00800100, first_word = 0x13579bdf, second_word = 0x2468ace0;
    PvrMemory vram;
    uint64_t cycle = 0;
    bool retired = false;
    bool waiting = false;
    const auto tick = [&] {
        cpu.clk = 0;
        cpu.cpu_clk = 0;
        cpu.eval();
        cpu.cpu_clk = 1;
        cpu.eval();
        retired |= cpu.retired;
        cpu.cpu_clk = 0;
        cpu.bus_tick = 1;
        cpu.peripheral_tick = cycle % 2;
        memory.drive(cpu, cycle++);
        cpu.eval();
        waiting = cpu.host_waitrequest;
        if (!memory.accept(cpu, vram))
            return false;
        cpu.clk = 1;
        cpu.cpu_clk = 1;
        cpu.eval();
        retired |= cpu.retired;
        return cpu.fault == 0;
    };
    const auto access = [&](uint32_t address, bool write, uint32_t& data) -> bool {
        cpu.host_address = address;
        cpu.host_read = !write;
        cpu.host_write = write;
        cpu.host_byteenable = 15;
        cpu.host_writedata = data;
        for (unsigned wait = 0; wait < 1024; ++wait) {
            if (!tick())
                return false;
            if (waiting)
                continue;
            cpu.host_read = cpu.host_write = 0;
            if (write)
                return true;
            data = cpu.host_readdata;
            return cpu.host_readdatavalid;
        }
        return false;
    };
    const auto write = [&](uint32_t address, uint32_t value) { return access(address, true, value); };
    const auto matches = [&](uint32_t address, uint32_t expected) {
        uint32_t value = 0;
        return access(address, false, value) && value == expected;
    };
    const auto stage = [&](uint32_t base, const std::vector<uint8_t>& image) {
        for (size_t offset = 0; offset < image.size(); offset += 4) {
            uint32_t word = 0;
            for (unsigned byte = 0; byte < 4; ++byte)
                word |= uint32_t(image[offset + byte]) << (8 * byte);
            if (!write(base + offset, word) || !matches(base + offset, word))
                return false;
        }
        return true;
    };
    const auto await_axi = [&](auto pending) {
        for (unsigned wait = 0; wait < 32; ++wait) {
            if (!tick() || !waiting || cpu.host_readdatavalid)
                return false;
            if ((memory.*pending)())
                return true;
        }
        return false;
    };

    if (!matches(0, 0x44434c31) || !write(8, 0x52554e21) || !matches(4, 0))
        return false;
    for (unsigned wait = 0; wait < 16; ++wait)
        if (!tick())
            return false;
    if (!matches(4, 1) || !write(scratch + 4, second_word))
        return false;

    // Reset the Avalon master after AW has reached the target and before W.
    // The accepted write must drain before an unrelated read can complete.
    memory.stall_write_data = true;
    cpu.host_address = scratch;
    cpu.host_writedata = first_word;
    cpu.host_write = 1;
    if (!await_axi(&AxiMemory::waiting_for_write_data))
        return false;
    cpu.host_write = 0;
    if (!tick() || cpu.host_readdatavalid)
        return false;
    memory.stall_write_data = false;
    if (!matches(scratch + 4, second_word) || !matches(scratch, first_word))
        return false;

    // Reset the Avalon master after AR. Its stale R must never complete the
    // next read, even when the next read is already waiting during the drain.
    memory.stall_read_reply = true;
    cpu.host_address = scratch;
    cpu.host_read = 1;
    if (!await_axi(&AxiMemory::waiting_for_read_reply))
        return false;
    cpu.host_read = 0;
    if (!tick() || cpu.host_readdatavalid)
        return false;
    memory.stall_read_reply = false;
    if (!matches(scratch + 4, second_word))
        return false;

    // A calibration-only drop leaves the AXI target live. A full controller
    // reset flushes both sides instead. Keep the Avalon read asserted so it
    // has to retry once the port is available in either case.
    for (const bool reset_controller : {false, true}) {
        memory.stall_read_reply = true;
        cpu.host_address = scratch + 4;
        cpu.host_read = 1;
        if (!await_axi(&AxiMemory::waiting_for_read_reply))
            return false;
        const auto reads_before_retry = memory.bios_reads;
        memory.calibrated = false;
        memory.controller_reset = reset_controller;
        memory.stall_read_reply = false;
        for (unsigned wait = 0; wait < 12; ++wait) {
            if (!tick() || !waiting || cpu.host_readdatavalid || retired)
                return false;
        }
        memory.calibrated = true;
        memory.controller_reset = false;
        if (!matches(scratch + 4, second_word) || memory.bios_reads != reads_before_retry + 1 || retired)
            return false;
    }
    std::puts("Board loader drained cancelled AW/W and AR/R, and retried after calibration and controller reset");

    uint32_t reset_word = 0;
    if (!stage(0x00800000, rom) || !stage(0x00a00000, flash) ||
        !write(result_address, 0) || !write(result_address + 4, 0x12345678) ||
        !matches(result_address, 0) || !matches(result_address + 4, 0) || retired ||
        !access(0x00800000, false, reset_word) || !write(8, 0x52554e21) || !matches(4, 3) ||
        !write(0x00800000, ~reset_word) || !matches(0x00800000, reset_word))
        return false;

    for (uint64_t run = 0; run < limit; run += cpu_clocks_per_bus) {
        if (!tick())
            return false;
        if (run % 256 == 0 && matches(result_address, pass))
            break;
    }
    if (!retired || !matches(result_address, pass) || !write(result_address, 0) ||
        !matches(result_address, pass) || !matches(4, 3))
        return false;

    memory.calibrated = false;
    if (!tick())
        return false;
    retired = false;
    if (!matches(4, 0) || !write(8, 0x52554e21))
        return false;
    memory.calibrated = true;
    if (!matches(4, 1) || !write(result_address, 0) || !matches(result_address, 0) || retired ||
        !write(8, 0x52554e21))
        return false;
    for (uint64_t run = 0; run < limit; run += cpu_clocks_per_bus) {
        if (!tick())
            return false;
        if (run % 256 == 0 && matches(result_address, pass))
            return retired && matches(4, 3);
    }
    return false;
}
#endif
#endif

class HollyOutput {
    struct Framebuffer {
        uint32_t base = 0, stride = 0, clip_x = (frame_width - 1) << 16;
        uint32_t clip_y = (frame_height - 1) << 16;
    };
    std::vector<uint16_t> pixels_ = std::vector<uint16_t>(frame_width * frame_height);
    Framebuffer programmed_, active_;
    unsigned count_ = 0;

    static bool within(unsigned value, uint32_t clip) {
        return value >= (clip & 0x3ff) && value <= ((clip >> 16) & 0x3ff);
    }

public:
    template<class Archive> void checkpoint(Archive& a) {
        a(pixels_, programmed_, active_, count_);
    }
    void reg(unsigned word, uint32_t data) {
        switch (word) {
        case 0x4c / 4: programmed_.stride = data * 8; break;
        case 0x60 / 4: programmed_.base = data & 0x7ffffc; break;
        case 0x68 / 4: programmed_.clip_x = data; break;
        case 0x6c / 4: programmed_.clip_y = data; break;
        case 0x14 / 4: active_ = programmed_; break;
        }
    }

    void pixel(unsigned x, unsigned y, uint16_t color) {
        pixels_[y * frame_width + x] = color;
        ++count_;
    }

    bool finish(unsigned frame_number, unsigned triangles, PvrMemory& vram) {
        unsigned verified = 0;
        for (unsigned y = 0; active_.stride && y < frame_height; ++y) {
            if (!within(y, active_.clip_y))
                continue;
            for (unsigned x = 0; x < frame_width; ++x) {
                if (!within(x, active_.clip_x))
                    continue;
                const uint32_t address = 0x05000000 |
                    ((active_.base + active_.stride * y + 2 * x) & 0x7fffff);
                const unsigned lane = address & 2;
                const auto value = uint16_t(vram.access(address & ~3u, false, 0, 0) >> (8 * lane));
                if (value != pixels_[y * frame_width + x]) {
                    std::fprintf(stderr, "VRAM readback mismatch at (%u, %u), address %08" PRIx32 "\n",
                                 x, y, address);
                    return false;
                }
                ++verified;
            }
        }
        const auto colored = std::count_if(pixels_.begin(), pixels_.end(), [](auto p) { return p != 0; });
        uint32_t hash = 2166136261u;
        for (const auto pixel : pixels_)
            hash = (hash ^ pixel) * 16777619u;
        std::printf("RTL Holly frame %u: %u triangles, %u pixels, %zu colored, "
                    "%u VRAM pixels verified, checksum %08" PRIx32 "\n",
                    frame_number, triangles, count_, static_cast<size_t>(colored), verified, hash);
        if (const char* output = std::getenv("BIOS_FRAME_OUT")) {
            std::string path(output);
            if (frame_number > 1)
                path += "." + std::to_string(frame_number);
            std::ofstream frame(path, std::ios::binary);
            for (const auto pixel : pixels_) {
                frame.put(static_cast<char>(pixel));
                frame.put(static_cast<char>(pixel >> 8));
            }
            if (!frame) {
                std::fputs("Could not write BIOS_FRAME_OUT\n", stderr);
                return false;
            }
        }
        const bool complete = count_ == frame_width * frame_height;
        count_ = 0;
        return complete;
    }
};

// Storage and control registers used before AICA starts executing sound code.
class AicaStartup {
    static constexpr uint32_t wave_base = 0x00800000;
    static constexpr uint32_t wave_size = 2 * 1024 * 1024;
    std::vector<uint8_t> wave_ram_ = std::vector<uint8_t>(wave_size);
    uint32_t master_control_ = 0;
    uint32_t arm_video_control_ = 0;
    std::array<uint32_t, 3> timers_{};
    std::array<unsigned, 3> dividers_{};
    std::array<uint32_t, 2> irq_enable_{};
    std::array<uint32_t, 2> irq_pending_{};
    static constexpr std::array<uint16_t, 18> voice_masks_{
        0x47ff, 0xffff, 0xffff, 0xffff, 0xffdf, 0x7fff, 0x7bff, 0xffff,
        0x00ff, 0x0f1f, 0xff7f, 0x1fff, 0x1fff, 0x1fff, 0x1fff, 0x1fff,
        0x1f1f, 0x1f1f
    };
    std::array<std::array<uint32_t, voice_masks_.size()>, 64> voices_{};
    std::array<uint32_t, 18> effect_output_{};
    std::array<uint32_t, 128> coefficients_{};
    std::array<uint32_t, 64> addresses_{};
    std::array<uint32_t, 512> program_{};
    std::array<uint32_t, (0x45c8 - 0x4000) / 4> dsp_work_{};

public:
    template<class Archive> void checkpoint(Archive& a) {
        a(wave_ram_, master_control_, arm_video_control_, timers_, dividers_, irq_enable_, irq_pending_,
          voices_, effect_output_, coefficients_, addresses_, program_, dsp_work_);
    }
    void tick() {
        uint32_t events = 1u << 10; // A sample period elapsed.
        for (unsigned i = 0; i < timers_.size(); ++i) {
            if (++dividers_[i] == (1u << (timers_[i] >> 8))) {
                dividers_[i] = 0;
                const uint32_t count = (timers_[i] + 1) & 0xff;
                timers_[i] = (timers_[i] & 0x700) | count;
                if (count == 0)
                    events |= 1u << (6 + i);
            }
        }
        for (auto& pending : irq_pending_)
            pending |= events;
    }

    bool interrupt() const {
        return (irq_pending_[1] & irq_enable_[1]) != 0;
    }

    bool access(uint32_t address, bool pio, bool write, uint8_t mask, uint32_t wdata, uint32_t& rdata) {
        if (address >= wave_base && address < wave_base + wave_size) {
            auto* word = &wave_ram_[address - wave_base];
            rdata = 0;
            for (unsigned lane = 0; lane < 4; ++lane) {
                if (write && (mask & (1u << lane)))
                    word[lane] = static_cast<uint8_t>(wdata >> (8 * lane));
                rdata |= uint32_t(word[lane]) << (8 * lane);
            }
            return true;
        }

        if (!pio)
            return false;
        const uint32_t lanes = ((mask & 1) ? 0xffu : 0u) | ((mask & 2) ? 0xff00u : 0u);
        const unsigned offset = address - 0x00700000;
        const unsigned irq = offset >= 0x28b4 ? 1 : 0;
        uint32_t* reg;
        uint32_t writable;
        switch (offset) {
        case 0x2800: // Master volume, DAC width, memory size and mono.
            reg = &master_control_;
            writable = 0x830f;
            break;
        case 0x2890:
        case 0x2894:
        case 0x2898: {
            const unsigned index = (offset - 0x2890) / 4;
            reg = &timers_[index];
            writable = 0x7ff;
            if (write && ((*reg ^ wdata) & lanes & 0x700))
                dividers_[index] = 0;
            break;
        }
        case 0x289c:
        case 0x28b4:
            reg = &irq_enable_[irq];
            writable = 0x7ff;
            break;
        case 0x28a0:
        case 0x28b8:
            if (write)
                irq_pending_[irq] |= wdata & lanes & (1u << 5);
            rdata = irq_pending_[irq];
            return true;
        case 0x28a4:
        case 0x28bc:
            if (write)
                irq_pending_[irq] &= ~(wdata & lanes & 0x7ff);
            rdata = 0;
            return true;
        case 0x2c00: // ARM reset and video mode.
            reg = &arm_video_control_;
            writable = 0xff01;
            break;
        default:
            if (offset < 0x2000 && (offset & 0x7f) < 0x48) {
                const unsigned field = (offset & 0x7f) / 4;
                reg = &voices_[offset / 0x80][field];
                writable = voice_masks_[field];
            } else if (offset >= 0x2000 && offset < 0x2048) {
                reg = &effect_output_[(offset - 0x2000) / 4];
                writable = 0x0f1f;
            } else if (offset >= 0x3000 && offset < 0x3200) {
                reg = &coefficients_[(offset - 0x3000) / 4];
                writable = 0xfff8;
            } else if (offset >= 0x3200 && offset < 0x3300) {
                reg = &addresses_[(offset - 0x3200) / 4];
                writable = 0xffff;
            } else if (offset >= 0x3400 && offset < 0x3c00) {
                reg = &program_[(offset - 0x3400) / 4];
                writable = 0xffff;
            } else if (offset >= 0x4000 && offset < 0x45c8) {
                // TEMP and MEMS have 24-bit entries. MIXS has 20-bit
                // entries. The low part is in the first of two words.
                reg = &dsp_work_[(offset - 0x4000) / 4];
                if (offset >= 0x45c0)
                    writable = 0; // External audio inputs.
                else if (offset >= 0x4580 || (offset & 4))
                    writable = 0xffff;
                else
                    writable = offset >= 0x4500 ? 0xf : 0xff;
            } else {
                return false;
            }
            break;
        }
        if (write) {
            const uint32_t selected = lanes & writable;
            *reg = (*reg & ~selected) | (wdata & selected);
        }
        rdata = *reg;
        return true;
    }
};

// G2 endpoint for the Japanese Rockwell modem during a disconnected boot.
// Each modem register occupies the low byte of a 32-bit G2 word.
class OfflineModem {
    enum class Stage { power_off, reset, controller_test, dsp_test, idle };
    static constexpr uint64_t test_cycles = cpu_hz / 20;
    Stage stage_ = Stage::power_off;
    std::array<uint8_t, 33> registers_{};
    uint64_t deadline_ = 0;

    void set_test_word(unsigned low, unsigned high, uint16_t value) {
        registers_[low] = static_cast<uint8_t>(value);
        registers_[high] = static_cast<uint8_t>(value >> 8);
    }

    void advance(uint64_t cycle) {
        if (stage_ == Stage::controller_test && cycle >= deadline_) {
            stage_ = Stage::dsp_test;
            deadline_ += test_cycles;
            set_test_word(0x1a, 0x1b, 0xf083);
            set_test_word(0x18, 0x19, 0x46ee);
            set_test_word(0x16, 0x17, 0x00fa);
            set_test_word(0x14, 0x15, 0x0a09);
            set_test_word(0x12, 0x13, 0x3730);
            set_test_word(0x00, 0x11, 0x2041);
        }
        if (stage_ == Stage::dsp_test && cycle >= deadline_) {
            stage_ = Stage::idle;
            registers_.fill(0);
            registers_[0x1e] = 0x08; // Transmit buffer is empty.
        }
    }

public:
    template<class Archive> void checkpoint(Archive& a) { a(stage_, registers_, deadline_); }
    bool access(uint64_t cycle, uint32_t address, bool write, uint8_t mask, uint32_t wdata, uint32_t& rdata) {
        constexpr uint32_t modem_base = 0x00600000;
        if (address < modem_base || address >= modem_base + 0x800)
            return false;
        const unsigned word = (address - modem_base) / 4;
        if (word < 0x100) {
            rdata = word & 1 ? 0x10 : 0x01;
            return true;
        }
        const unsigned reg = word - 0x100;
        if (reg >= registers_.size())
            return false;

        advance(cycle);
        rdata = registers_[reg];
        if (!write || (mask & 1) == 0)
            return true;
        const auto value = static_cast<uint8_t>(wdata);
        if (reg == 0x20 && value == 0) {
            stage_ = Stage::reset;
            registers_.fill(0);
        } else if (reg == 0x20 && stage_ == Stage::reset) {
            stage_ = Stage::controller_test;
            deadline_ = cycle + test_cycles;
            registers_[0x20] = value;
            registers_[0x1e] = 0x08;
            set_test_word(0x1c, 0x1d, 0xea3c);
            set_test_word(0x1a, 0x1b, 0x5536);
            set_test_word(0x18, 0x19, 0x5f4c);
            set_test_word(0x16, 0x17, 0x3835);
            set_test_word(0x14, 0x15, 0x0801);
            set_test_word(0x12, 0x13, 0x3730);
            set_test_word(0x00, 0x11, 0x4241);
        } else if (stage_ == Stage::idle) {
            registers_[reg] = value;
        }
        return true;
    }
};
}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 4) {
        std::fprintf(stderr, "Usage: %s bios.bin cycle-limit [flash.bin]\n", argv[0]);
        return 2;
    }
    const std::string_view cycles(argv[2]);
    uint64_t limit = 0;
    const auto parsed = std::from_chars(cycles.data(), cycles.data() + cycles.size(), limit);
    if (parsed.ec != std::errc{} || parsed.ptr != cycles.data() + cycles.size() || limit == 0) {
        std::fputs("Expected a positive simulation cycle limit\n", stderr);
        return 2;
    }

    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size <= 0 || size > rom_capacity || size % 4 != 0) {
        std::fputs("Expected a readable, word-aligned ROM image of up to 2 MiB\n", stderr);
        return 2;
    }
    input.seekg(0);
    std::vector<unsigned char> rom(static_cast<size_t>(size));
    if (!input.read(reinterpret_cast<char*>(rom.data()), size)) {
        std::fputs("Could not read the ROM image\n", stderr);
        return 2;
    }
    std::vector<uint8_t> flash = japanese_flash_settings();
    if (argc == 4) {
        std::ifstream flash_input(argv[3], std::ios::binary | std::ios::ate);
        if (!flash_input || flash_input.tellg() != flash_size) {
            std::fputs("Expected a readable 128 KiB Dreamcast flash image\n", stderr);
            return 2;
        }
        flash_input.seekg(0);
        if (!flash_input.read(reinterpret_cast<char*>(flash.data()), flash.size())) {
            std::fputs("Could not read the flash image\n", stderr);
            return 2;
        }
    }
    std::vector<unsigned char> ram(ram_capacity);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);

    BiosSystem cpu;
#if FES_BIOS_AXI_VRAM
#if FES_BIOS_BOARD_LOADER
    const auto rom_image = rom;
    const auto flash_image = flash;
    rom.assign(rom_capacity, 0);
    std::fill(flash.begin(), flash.end(), 0);
    cpu.host_read = cpu.host_write = 0;
#endif
    rom.resize(rom_capacity, 0xff);
    AxiMemory axi_vram(rom, flash, ram);
    axi_vram.drive(cpu, 0);
#endif
    cpu.cpu_clk = 0;
    cpu.clk = 0;
    cpu.reset = 1;
    cpu.bus_tick = 0;
    cpu.watchdog_tick = 0;
    cpu.peripheral_tick = 0;
    cpu.rtc_tick = 0;
    cpu.sci_rxd = 1;
    cpu.sci_sck = 1;
    cpu.scif_rxd = 1;
    cpu.scif_cts_n = 0;
    cpu.scif_tick = 0;
    cpu.gpio_in = 0xfffff;
    cpu.ddt_valid = 0;
    cpu.ddt_kind = 0;
    cpu.ddt_command = 0;
    cpu.device_ready = 0;
    cpu.device_rdata = 0;
    cpu.pvr_ready = internal_holly;
    cpu.holly_frame_ready = internal_holly;
    cpu.pvr_ta_progress = 0;
    cpu.pvr_ta_next_opb = 0;
    cpu.pvr_ta_itp_current = 0;
    cpu.pvr_mem_ready = 0;
    cpu.pvr_reference_tick = 0;
    cpu.pvr_mem_rdata = 0;
    cpu.maple_tx_ready = 1;
    cpu.maple_rx_valid = 0;
    cpu.maple_rx_last = 0;
    cpu.maple_rx_data = 0;
    cpu.gd_dmarq = 0;
    cpu.gd_rx_valid = 0;
    cpu.gd_rx_data = 0;
    cpu.gd_tx_ready = 0;
    cpu.g2_hardware_trigger = 0;
    cpu.g2_ready = 0;
    cpu.g2_rdata = 0;
    cpu.g2_timeout = 0;
    cpu.holly_normal_event = 0;
    cpu.holly_external_level = 0;
    cpu.holly_error_event = 0;
    cpu.load_we = 0;
    cpu.load_word_addr = 0;
    cpu.load_data = 0;
    cpu.irq_level = 0;
    cpu.irq_event = 0;
    cpu.nmi = 0;
    cpu.nmi_while_blocked = 0;
    cpu.ext_mem_ready = 1;
    cpu.ext_mem_rvalid = 0;
    cpu.ext_mem_rdata = 0;
    cpu.eval();
    cpu.cpu_clk = 1;
    cpu.clk = 1;
    cpu.eval();
    cpu.reset = 0;

#if FES_BIOS_BOARD_LOADER
    if (!test_board_loader(cpu, axi_vram, limit, rom_image, flash_image)) {
        std::fputs("DE25 Dreamcast boot loader/readback failed\n", stderr);
        return 3;
    }
    std::puts("DE25 Dreamcast boot loader staged firmware and read back guest signature 0x44435244");
    return 0;
#endif

    bool read_pending = false;
    uint32_t read_word = 0;
    uint32_t rtc_phase = 0;
    uint32_t aica_phase = 0;
    uint32_t pvr_phase = 0;
    uint32_t last_retired = 0xa0000000;
    uint64_t retired = 0;
#if !FES_BIOS_AXI_VRAM
    uint32_t highest_rom_word = 0;
    uint64_t rom_reads = 0;
    uint64_t ram_writes = 0;
#endif
    BiosGdrom gdrom;
    if (const char* path = std::getenv("BIOS_GDROM_IMAGE"); path && !gdrom.mount(path, std::getenv("BIOS_GDROM_HIGH_DENSITY") != nullptr)) {
        std::fprintf(stderr, "Expected a readable GDI disc with track files or a flat image of 2048-byte sectors: %s\n", path);
        return 2;
    }
    gdrom.trace(std::getenv("BIOS_GDROM_TRACE") != nullptr);
    std::vector<uint8_t> expected_payload;
    if (const char* path = std::getenv("BIOS_BOOT_PAYLOAD")) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto payload_size = file.tellg();
        if (payload_size <= 0 || payload_size > 0x30000)
            return 2;
        expected_payload.resize(static_cast<size_t>(payload_size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(expected_payload.data()), payload_size))
            return 2;
    }
    bool payload_entered = false;
    const auto check_payload_entry = [&](uint32_t pc) {
        if (!expected_payload.empty() && (pc & physical_mask) == ram_base + 0x10000)
            payload_entered = true;
    };
    BiosMaplePad pad(std::getenv("BIOS_MAPLE_BUTTONS"));
    OfflineModem modem;
    AicaStartup aica;
    PvrMemory pvr_memory;
    HollyOutput holly_output;
    BiosSceneCapture scene(std::getenv("BIOS_SCENE_OUT"));
    std::ofstream ta_capture;
    unsigned frames = 0, frame_limit = 1;
    if (internal_holly) {
        if (const char* setting = std::getenv("BIOS_FRAMES")) {
            const std::string_view value(setting);
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(), frame_limit);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
                std::fputs("Expected a nonnegative integer for BIOS_FRAMES\n", stderr);
                return 2;
            }
        }
        if (const char* path = std::getenv("BIOS_TA_OUT")) {
            ta_capture.open(path);
            if (!ta_capture) {
                std::fputs("Could not open BIOS_TA_OUT\n", stderr);
                return 2;
            }
            ta_capture << std::hex << std::setfill('0');
        }
    }
    const auto report = [&](uint64_t cycle) {
        std::printf("Cycle %" PRIu64 ", retired %" PRIu64 ", last PC %08" PRIx32
                    ", ROM reads %" PRIu64 " through %08" PRIx32 ", RAM writes %" PRIu64 "\n",
#if FES_BIOS_AXI_VRAM
                    cycle, retired, last_retired, axi_vram.bios_reads, axi_vram.highest_rom_word, axi_vram.ram_writes);
        std::printf("LPDDR4 flash read beats %" PRIu64 "\n", axi_vram.flash_reads);
#else
                    cycle, retired, last_retired, rom_reads, highest_rom_word, ram_writes);
#endif
    };
    uint64_t cycle = 0;
#if FES_BIOS_AXI_VRAM
    const char* save_path = std::getenv("BIOS_SAVE");
    const char* load_path = std::getenv("BIOS_RESTORE");
    unsigned save_frame = 0;
    if (save_path) {
        const char* setting = std::getenv("BIOS_SAVE_FRAME");
        std::string_view value(setting ? setting : "");
        const auto result = std::from_chars(value.data(), value.data()+value.size(), save_frame);
        if (result.ec != std::errc{} || result.ptr != value.data()+value.size() || !save_frame) {
            std::fputs("BIOS_SAVE requires a positive BIOS_SAVE_FRAME\n", stderr);
            return 2;
        }
    }
    std::array<uint64_t, 4> identity{};
    if (save_path || load_path) {
        identity = {checkpoint_file_hash("/proc/self/exe"), checkpoint_hash(rom.data(), rom.size()),
                    gdrom.media_identity(checkpoint_file_hash), uint64_t(std::getenv("BIOS_MAPLE_BUTTONS") != nullptr)};
    }
    auto host_state = [&](auto& archive) {
        archive(cycle, frames, retired, last_retired, rtc_phase, aica_phase, pvr_phase,
                read_pending, read_word, payload_entered, ram, flash);
        axi_vram.checkpoint(archive);
        pvr_memory.checkpoint(archive);
        holly_output.checkpoint(archive);
        aica.checkpoint(archive);
        modem.checkpoint(archive);
        pad.checkpoint(archive);
        gdrom.checkpoint(archive);
        scene.checkpoint(archive);
    };
    if (load_path) {
        RestoreHost reader;
        reader.stream.open(load_path);
        if (!reader.stream.isOpen()) return 2;
        decltype(identity) saved{};
        reader(saved);
        if (saved != identity) {
            std::fputs("Checkpoint executable, BIOS, disc or controller configuration differs\n", stderr);
            return 2;
        }
        host_state(reader);
        reader.stream >> cpu;
        reader.stream.close();
        std::printf("Restored after frame %u at cycle %" PRIu64 "\n", frames, cycle);
    }
#endif
    for (; cycle < limit; cycle += cpu_clocks_per_bus) {
#if FES_BIOS_AXI_VRAM
        if (save_path && frames == save_frame) {
            const std::string temporary = std::string(save_path) + "." + std::to_string(::getpid()) + ".tmp";
            SaveHost writer;
            writer.stream.open(temporary);
            if (!writer.stream.isOpen()) return 2;
            writer(identity);
            host_state(writer);
            writer.stream << cpu;
            writer.stream.close();
            std::filesystem::rename(temporary, save_path);
            std::printf("Saved after frame %u at cycle %" PRIu64 "\n", frames, cycle);
            save_path = nullptr;
        }
#endif
        if (frame_limit && frames >= frame_limit) return 0;
        if (cycle && cycle % 10000000 == 0)
            report(cycle);

        cpu.cpu_clk = 0;
        cpu.clk = 0;
#if FES_BIOS_AXI_VRAM
        // CPU-only edge halfway between successive system-bus rising edges.
        cpu.eval();
        cpu.cpu_clk = 1;
        cpu.eval();
        if (cpu.retired) {
            ++retired;
            last_retired = cpu.retired_pc;
            check_payload_entry(last_retired);
        }
        cpu.cpu_clk = 0;
#endif
        // The VA0 board ties the SH-4 A0/A1 pins together with a pull-up.
        // The BIOS tests this connection with the pins configured as GPIO.
        const bool gpio_pair_low = (cpu.gpio_oe & ~cpu.gpio_out & 3u) != 0;
        cpu.gpio_in = gpio_pair_low ? 0xffffc : 0xfffff;
        cpu.bus_tick = cycle % 2 == 0;
        cpu.peripheral_tick = cycle % 4 == 0;
        cpu.watchdog_tick = cpu.peripheral_tick;
        pvr_phase += pvr_reference_mhz * cpu_clocks_per_bus;
        cpu.pvr_reference_tick = pvr_phase >= cpu_hz / 1000000;
        if (cpu.pvr_reference_tick)
            pvr_phase -= cpu_hz / 1000000;
        rtc_phase += rtc_hz * cpu_clocks_per_bus;
        cpu.rtc_tick = rtc_phase >= cpu_hz;
        if (cpu.rtc_tick)
            rtc_phase -= cpu_hz;
        aica_phase += aica_sample_hz * cpu_clocks_per_bus;
        if (aica_phase >= cpu_hz) {
            aica_phase -= cpu_hz;
            aica.tick();
        }
        gdrom.tick(cycle);
        cpu.gd_dmarq = cpu.gd_rx_valid = gdrom.dma_valid();
        cpu.gd_rx_data = cpu.gd_rx_valid ? gdrom.dma_word() : 0;
        if (gdrom.unsupported()) {
            report(cycle);
            return 3;
        }
        cpu.holly_external_level = (aica.interrupt() ? 2 : 0) | gdrom.interrupt();
        cpu.ext_mem_rvalid = read_pending;
        cpu.ext_mem_rdata = read_word;
        pad.drive(cpu);
        cpu.g2_ready = 0;
        cpu.pvr_mem_ready = 0;
#if FES_BIOS_AXI_VRAM
        axi_vram.drive(cpu, cycle / cpu_clocks_per_bus);
#endif
        cpu.eval();
        read_pending = false;

        bool payload_marker = false;
        if (cpu.ext_mem_valid && cpu.ext_mem_ready) {
            const uint32_t address = cpu.ext_mem_addr & physical_mask;
            const bool write = cpu.ext_mem_wstrb != 0;
#if !FES_BIOS_AXI_VRAM
            const bool rom_read = !write && address < rom.size();
            const bool flash_read = !write && address >= flash_base && address < flash_base + flash_size;
            const bool main_ram = address >= ram_base && address < ram_end;
#endif
            const bool aligned = (address & 3) == 0;
            if (aligned && gdrom.access(address, cycle, write ? cpu.ext_mem_wstrb : cpu.ext_mem_rmask,
                                        write, cpu.ext_mem_wdata, read_word)) {
                read_pending = !write;
#if !FES_BIOS_AXI_VRAM
            } else if (aligned && write && main_ram) {
                const auto offset = address & (ram_capacity - 1);
                for (unsigned lane = 0; lane < 4; ++lane)
                    if (cpu.ext_mem_wstrb & (1u << lane))
                        ram[offset + lane] = cpu.ext_mem_wdata >> (8 * lane);
                ++ram_writes;
                payload_marker = offset == 0x40000 && cpu.ext_mem_wdata == 0x46455344 && cpu.ext_mem_wstrb == 15;
            } else if (aligned && (rom_read || flash_read || (!write && main_ram))) {
                const auto* word = rom_read ? &rom[address] : flash_read ? &flash[address - flash_base] :
                                               &ram[address & (ram_capacity - 1)];
                read_pending = true;
                read_word = 0;
                for (unsigned lane = 0; lane < 4; ++lane)
                    read_word |= uint32_t(word[lane]) << (8 * lane);
                if (rom_read) {
                    ++rom_reads;
                    highest_rom_word = std::max(highest_rom_word, address);
                }
#endif
            } else {
                std::printf("First unmodeled %s at %08" PRIx32 ", mask %x, data %08" PRIx32 "\n",
                            write ? "write" : "read", cpu.ext_mem_addr,
                            unsigned(write ? cpu.ext_mem_wstrb : cpu.ext_mem_rmask), cpu.ext_mem_wdata);
                report(cycle);
                return 3;
            }
        }

        if (internal_holly) {
            if (cpu.holly_scene_fault) {
                std::puts("Unsupported parameter or overflow in the RTL Holly scene");
                report(cycle);
                return 3;
            }
            if (cpu.holly_frame_accept)
                holly_output.pixel(cpu.holly_frame_x, cpu.holly_frame_y, cpu.holly_frame_color);
            if (cpu.holly_frame_done) {
                const bool complete = holly_output.finish(++frames, cpu.holly_primitive_count, pvr_memory);
                report(cycle);
                if (!complete)
                    return 3;
            }
            if (cpu.pvr_render_update) {
                scene.reg(cpu.pvr_render_word, cpu.pvr_render_data, cycle, pvr_memory.bytes());
                holly_output.reg(cpu.pvr_render_word, cpu.pvr_render_data);
                if (cpu.pvr_render_word == 0x14 / 4)
                    std::printf("RTL Holly STARTRENDER at cycle %" PRIu64 "\n", cycle);
            }
            if (cpu.pvr_accept) {
                const unsigned window = cpu.pvr_address >> 23;
                if (window == 0x20 || window == 0x24) {
                    scene.ta(cycle, cpu.pvr_data, cpu.pvr_last);
                    if (ta_capture.is_open())
                        ta_capture << std::setw(8) << cpu.pvr_data << (cpu.pvr_last ? '\n' : ' ');
                } else if (window != 0x22 && window != 0x23 && window != 0x26 && window != 0x27) {
                    std::printf("First unmodeled PVR write at %08" PRIx32 "\n", cpu.pvr_address);
                    report(cycle);
                    return 3;
                }
            }
        } else {
            if (cpu.pvr_render_update && cpu.pvr_render_word == 0x14 / 4) {
                std::puts("First unmodeled PVR render command");
                report(cycle);
                return 3;
            }
            if (cpu.pvr_valid) {
                std::printf("First unmodeled PVR write at %08" PRIx32 ", data %08" PRIx32 "\n",
                            cpu.pvr_address, cpu.pvr_data);
                report(cycle);
                return 3;
            }
        }
        if (cpu.pvr_mem_valid) {
            cpu.pvr_mem_rdata = pvr_memory.access(cpu.pvr_mem_address, cpu.pvr_mem_write,
                                                 cpu.pvr_mem_mask, cpu.pvr_mem_wdata);
            cpu.pvr_mem_ready = 1;
            cpu.eval();
        }
        if (cpu.g2_valid) {
            uint32_t data = 0;
            if (!aica.access(cpu.g2_address, cpu.g2_pio, cpu.g2_write, cpu.g2_mask, cpu.g2_wdata, data) &&
                (!cpu.g2_pio || !modem.access(cycle, cpu.g2_address, cpu.g2_write, cpu.g2_mask, cpu.g2_wdata, data))) {
                std::printf("First unmodeled G2 %s at %08" PRIx32 ", mask %x\n",
                            cpu.g2_write ? "write" : "read", cpu.g2_address, unsigned(cpu.g2_mask));
                report(cycle);
                return 3;
            }
            cpu.g2_rdata = data;
            cpu.g2_ready = 1;
            cpu.eval();
        }
#if FES_BIOS_AXI_VRAM
        if (!axi_vram.accept(cpu, pvr_memory)) {
            std::puts("Invalid transaction on the shared FPGA LPDDR4 port");
            report(cycle);
            return 3;
        }
        payload_marker = axi_vram.payload_marker;
#endif
        if (payload_marker && !expected_payload.empty()) {
            if (!payload_entered || !std::equal(expected_payload.begin(), expected_payload.end(), ram.begin() + 0x10000)) {
                std::puts("Diagnostic disc payload entry or RAM byte verification failed");
                return 3;
            }
            std::printf("Diagnostic disc payload executed, %zu bytes verified at 8c010000, last PC %08" PRIx32 "\n",
                        expected_payload.size(), last_retired);
            report(cycle);
            return 0;
        }
        if (!pad.accept(cpu, frames)) return 3;
        if (cpu.gd_rx_valid && cpu.gd_rx_ready && gdrom.dma_valid())
            gdrom.accept_word();
        cpu.cpu_clk = 1;
        cpu.clk = 1;
        cpu.eval();
        if (cpu.retired) {
            ++retired;
            last_retired = cpu.retired_pc;
            check_payload_entry(last_retired);
        }
        if (cpu.fault) {
            std::printf("Diagnostic fault %u at %08" PRIx32 "\n", unsigned(cpu.fault), cpu.fault_pc);
            report(cycle);
            return 4;
        }
    }
    std::puts("Reached the cycle limit");
    report(limit);
    return 5;
}
