#include "Vfes_sh4_bram_system.h"

#include <algorithm>
#include <charconv>
#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <string_view>
#include <vector>

namespace {
constexpr uint32_t rom_capacity = 2 * 1024 * 1024;
constexpr uint32_t ram_base = 0x0c000000;
constexpr uint32_t ram_end = 0x10000000;
constexpr uint32_t ram_capacity = 16 * 1024 * 1024;
constexpr uint32_t physical_mask = 0x1fffffff;
constexpr uint32_t cpu_hz = 200000000;
constexpr uint32_t rtc_hz = 32768;

bool g1_config(uint32_t address) {
    return (address >= 0x005f7480 && address <= 0x005f7494) || address == 0x005f74e4;
}
}

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4 || (argc == 4 && std::string_view(argv[3]) != "--accept-g1-config")) {
        std::fprintf(stderr, "Usage: %s bios.bin cycle-limit [--accept-g1-config]\n", argv[0]);
        return 2;
    }
    const bool accept_g1_config = argc == 4;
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
    std::vector<unsigned char> ram(ram_capacity);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);

    Vfes_sh4_bram_system cpu;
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
    cpu.pvr_ready = 0;
    cpu.maple_tx_ready = 1; // Leave all four ports disconnected.
    cpu.maple_rx_valid = 0;
    cpu.maple_rx_last = 0;
    cpu.maple_rx_data = 0;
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
    cpu.clk = 1;
    cpu.eval();
    cpu.reset = 0;

    bool read_pending = false;
    uint32_t read_word = 0;
    uint32_t rtc_phase = 0;
    uint32_t last_retired = 0xa0000000;
    uint32_t highest_rom_word = 0;
    uint64_t retired = 0;
    uint64_t rom_reads = 0;
    uint64_t ram_writes = 0;
    const auto report = [&](uint64_t cycle) {
        std::printf("Cycle %" PRIu64 ", retired %" PRIu64 ", last PC %08" PRIx32
                    ", ROM reads %" PRIu64 " through %08" PRIx32 ", RAM writes %" PRIu64 "\n",
                    cycle, retired, last_retired, rom_reads, highest_rom_word, ram_writes);
    };
    for (uint64_t cycle = 0; cycle < limit; ++cycle) {
        if (cycle && cycle % 10000000 == 0)
            report(cycle);

        cpu.clk = 0;
        cpu.bus_tick = cycle % 2 == 0;
        cpu.peripheral_tick = cycle % 4 == 0;
        cpu.watchdog_tick = cpu.peripheral_tick;
        rtc_phase += rtc_hz;
        cpu.rtc_tick = rtc_phase >= cpu_hz;
        if (cpu.rtc_tick)
            rtc_phase -= cpu_hz;
        cpu.ext_mem_rvalid = read_pending;
        cpu.ext_mem_rdata = read_word;
        cpu.eval();
        read_pending = false;

        if (cpu.ext_mem_valid && cpu.ext_mem_ready) {
            const uint32_t address = cpu.ext_mem_addr & physical_mask;
            const bool write = cpu.ext_mem_wstrb != 0;
            const bool rom_read = !write && address < rom.size();
            const bool main_ram = address >= ram_base && address < ram_end;
            const bool aligned = (address & 3) == 0;
            if (aligned && write && accept_g1_config && g1_config(address)) {
                std::printf("G1 configuration write at %08" PRIx32 ", mask %x, data %08" PRIx32 "\n",
                            address, unsigned(cpu.ext_mem_wstrb), cpu.ext_mem_wdata);
            } else if (aligned && write && main_ram) {
                const auto offset = address & (ram_capacity - 1);
                for (unsigned lane = 0; lane < 4; ++lane)
                    if (cpu.ext_mem_wstrb & (1u << lane))
                        ram[offset + lane] = cpu.ext_mem_wdata >> (8 * lane);
                ++ram_writes;
            } else if (aligned && (rom_read || (!write && main_ram))) {
                const auto* word = rom_read ? &rom[address] : &ram[address & (ram_capacity - 1)];
                read_pending = true;
                read_word = 0;
                for (unsigned lane = 0; lane < 4; ++lane)
                    read_word |= uint32_t(word[lane]) << (8 * lane);
                if (rom_read) {
                    ++rom_reads;
                    highest_rom_word = std::max(highest_rom_word, address);
                }
            } else {
                std::printf("First unmodeled %s at %08" PRIx32 ", mask %x, data %08" PRIx32 "\n",
                            write ? "write" : "read", cpu.ext_mem_addr,
                            unsigned(write ? cpu.ext_mem_wstrb : cpu.ext_mem_rmask), cpu.ext_mem_wdata);
                report(cycle);
                return 3;
            }
        }

        if (cpu.pvr_valid) {
            std::printf("First unmodeled PVR write at %08" PRIx32 ", data %08" PRIx32 "\n",
                        cpu.pvr_address, cpu.pvr_data);
            report(cycle);
            return 3;
        }
        cpu.clk = 1;
        cpu.eval();
        if (cpu.retired) {
            ++retired;
            last_retired = cpu.retired_pc;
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
