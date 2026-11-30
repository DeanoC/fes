#pragma once

#include "bios_gdrom.h"

#include <cstdint>

// Private DE25 Dreamcast diagnostic. The transport is polled by the HPS and
// also used by the Verilator board test with the same MMIO protocol.
class DreamcastGdromHost {
public:
    static constexpr uint32_t id = 0x44434731;
    static constexpr uint32_t cpu_base = 0x20010400;
    enum Register : unsigned {
        Id = 0x00, Status = 0x04, Request = 0x08, WriteData = 0x0c,
        Reply = 0x10, Complete = 0x14, DmaData = 0x18, Consumed = 0x1c,
        DmaPush = 0x20, Interrupt = 0x24,
    };

    bool mount(const char* path, bool trace = false) {
        drive_.trace(trace);
        return drive_.mount(path);
    }

    template<class Io> bool poll(Io& io, uint64_t cycle) {
        const uint32_t status = io.read(Status);
        const uint32_t epoch = status & 0xffff0000;
        if (epoch != epoch_) {
            epoch_ = epoch;
            issued_ = irq_ = false;
            consumed_ = io.read(Consumed);
            drive_.reset();
        }
        if (!(status & 1))
            return true;

        drive_.tick(cycle);
        const uint32_t consumed = io.read(Consumed);
        if (consumed != consumed_) {
            if (!issued_ || consumed != consumed_ + 1 || !drive_.dma_valid())
                return false;
            drive_.accept_word();
            issued_ = false;
            consumed_ = consumed;
        }

        if (status & 2) {
            const uint32_t request = io.read(Request);
            const bool had_dma = drive_.dma_valid();
            uint32_t reply = 0;
            const bool write = (request & 0x1000) != 0;
            if (!drive_.access(0x005f7000 | (request & 0xff), cycle,
                               (request >> 8) & 0xf, write, write ? io.read(WriteData) : 0, reply))
                return false;
            const bool discard = had_dma && !drive_.dma_valid();
            if (discard)
                issued_ = false;
            irq_ = drive_.interrupt();
            io.write(Reply, reply);
            io.write(Complete, (request & 0xffff0000) | (discard ? 2 : 0) | irq_);
        } else {
            if (irq_ != drive_.interrupt()) {
                irq_ = drive_.interrupt();
                io.write(Interrupt, epoch | irq_);
            }
            if (!(status & 4) && drive_.dma_valid() && !issued_) {
                io.write(DmaData, drive_.dma_word());
                io.write(DmaPush, epoch);
                // A PIO request can arrive while the MMIO writes cross clocks.
                // Read back the enqueue result and handle a very quick consumer.
                issued_ = (io.read(Status) & 4) || io.read(Consumed) != consumed_;
            }
        }
        return !drive_.unsupported();
    }

private:
    BiosGdrom drive_;
    uint32_t epoch_ = ~0u, consumed_ = 0;
    bool issued_ = false, irq_ = false;
};
