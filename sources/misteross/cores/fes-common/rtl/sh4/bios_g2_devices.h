#pragma once

#include <array>
#include <cstdint>
#include <vector>

// CPU accesses to the G2 expansion port with no adapter fitted. This
// does not service expansion DMA or other unmodeled G2 registers.
inline bool empty_g2_expansion_access(uint32_t address, bool pio, uint32_t& rdata) {
    if (!pio || address < 0x01000000 || address >= 0x02000000)
        return false;
    rdata = 0;
    return true;
}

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
    static constexpr uint64_t test_cycles = 10'000'000; // 50 ms at 200 MHz.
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
