#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>

// Programmed I/O for the BIOS probe with a closed, empty drive.
class BiosGdrom {
    enum class Phase { idle, resetting, command_busy, receive_packet, send_reply };
    static constexpr uint32_t base = 0x005f7000;
    static constexpr uint8_t ready = 0x40, busy = 0x80, request = 8, check = 1;
    static constexpr uint8_t no_disc = 7, not_ready = 2;
    static constexpr uint64_t command_delay = 128;

    Phase phase_ = Phase::idle;
    uint64_t deadline_ = 0;
    uint8_t status_ = ready, error_ = 1, reason_ = 1, device_ = 0xa0;
    uint8_t command_ = 0, features_ = 0, control_ = 0, sense_ = 0;
    uint16_t count_ = 0xeb14;
    bool irq_ = false, unsupported_ = false;
    std::array<uint8_t, 12> packet_{};
    std::array<uint8_t, 10> reply_{};
    unsigned position_ = 0, reply_size_ = 0;

    void complete(uint8_t sense = 0, uint8_t error = 0) {
        sense_ = sense;
        error_ = (sense << 4) | error;
        status_ = ready | ((sense || error) ? check : 0);
        reason_ = 3; // I/O and command completion.
        irq_ = true;
        phase_ = Phase::idle;
    }

    void reset_task_file() {
        status_ = 0;
        error_ = 1;
        reason_ = 1;
        device_ = 0xa0;
        count_ = 0xeb14;
        features_ = sense_ = 0;
        irq_ = false;
        phase_ = Phase::idle;
    }

    void reply(unsigned size) {
        if (size == 0) {
            complete();
            return;
        }
        count_ = reply_size_ = size;
        position_ = 0;
        status_ = ready | request;
        reason_ = 2; // Data to the host.
        irq_ = true;
        phase_ = Phase::send_reply;
    }

    void packet_command() {
        reply_.fill(0);
        switch (packet_[0]) {
        case 0x00: // TEST UNIT READY
        case 0x14: // GET TOC
        case 0x15: // REQUEST SESSION
        case 0x30: // READ
            complete(not_ready);
            break;
        case 0x10: { // REQUEST STATUS
            constexpr std::array<uint8_t, 10> status{no_disc};
            const unsigned offset = std::min<unsigned>(packet_[2], status.size());
            const unsigned size = std::min<unsigned>(packet_[4], status.size() - offset);
            std::copy_n(status.begin() + offset, size, reply_.begin());
            reply(size);
            break;
        }
        case 0x13: // REQUEST ERROR
            reply_[0] = 0xf0;
            reply_[2] = sense_;
            reply_[8] = sense_ == not_ready ? 0x3a : 0; // Medium not present.
            reply(std::min<unsigned>(packet_[4], reply_.size()));
            break;
        default:
            std::printf("Unmodeled GD-ROM packet %02x\n", unsigned(packet_[0]));
            unsupported_ = true;
            break;
        }
    }

public:
    void tick(uint64_t cycle) {
        if ((phase_ != Phase::resetting && phase_ != Phase::command_busy) || cycle < deadline_)
            return;
        if (phase_ == Phase::resetting) {
            reset_task_file();
            return;
        }
        switch (command_) {
        case 0x08: // Soft reset.
            reset_task_file();
            break;
        case 0x90: // Execute diagnostics.
            complete(0, 1);
            break;
        case 0xa0: // Receive a 12-byte SPI packet in six words.
            phase_ = Phase::receive_packet;
            status_ = ready | request;
            reason_ = 1;
            position_ = 0;
            break;
        default:
            std::printf("Unmodeled GD-ROM ATA command %02x\n", unsigned(command_));
            unsupported_ = true;
            break;
        }
    }

    bool interrupt() const { return irq_ && (control_ & 2) == 0; }
    bool unsupported() const { return unsupported_; }

    bool access(uint32_t address, uint64_t cycle, uint8_t mask, bool write, uint32_t value, uint32_t& read) {
        if (address == base + 0x80) {
            if (mask != 3)
                return false;
            read = 0;
            if (write && phase_ == Phase::receive_packet) {
                packet_[position_++] = value;
                packet_[position_++] = value >> 8;
                if (position_ == packet_.size())
                    packet_command();
            } else if (!write && phase_ == Phase::send_reply) {
                read = reply_[position_++];
                if (position_ < reply_size_)
                    read |= uint32_t(reply_[position_++]) << 8;
                if (position_ >= reply_size_)
                    complete();
            }
            return true;
        }

        if (mask != 1)
            return false;
        switch (address) {
        case base + 0x18: // Alternate status and device control.
            if (write) {
                const bool resetting = (control_ & 4) != 0;
                control_ = value & 6;
                if (control_ & 4) {
                    phase_ = Phase::resetting;
                    status_ = busy;
                    irq_ = false;
                    deadline_ = std::numeric_limits<uint64_t>::max();
                } else if (resetting) {
                    deadline_ = cycle + command_delay;
                }
            }
            read = status_;
            return true;
        case base + 0x84:
            if (write)
                features_ = value;
            read = error_;
            return true;
        case base + 0x88:
            read = reason_;
            return true;
        case base + 0x8c:
            read = no_disc;
            return true;
        case base + 0x90:
            if (write)
                count_ = (count_ & 0xff00) | (value & 0xff);
            read = count_ & 0xff;
            return true;
        case base + 0x94:
            if (write)
                count_ = (count_ & 0xff) | ((value & 0xff) << 8);
            read = count_ >> 8;
            return true;
        case base + 0x98:
            if (write)
                device_ = value;
            read = device_;
            return true;
        case base + 0x9c: // Primary status acknowledges the IRQ.
            if (!write)
                irq_ = false;
            else if (phase_ == Phase::idle) {
                if (value == 0xa0 && (features_ & 1)) {
                    std::puts("Unmodeled GD-ROM DMA packet");
                    unsupported_ = true;
                    return true;
                }
                irq_ = false;
                command_ = value;
                deadline_ = cycle + command_delay;
                phase_ = Phase::command_busy;
                status_ = busy;
            }
            read = status_;
            return true;
        default:
            return false;
        }
    }
};
