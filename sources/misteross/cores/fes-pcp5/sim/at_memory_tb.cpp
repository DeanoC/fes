// SPDX-License-Identifier: MIT
#include "Vpcp5_at_memory.h"
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

static void check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

struct Machine {
    Vpcp5_at_memory rtl;
    std::vector<uint8_t> mem = std::vector<uint8_t>(1u << 24, 0);
    std::array<uint8_t, 1u << 17> vga{};
    std::array<uint32_t,4> response{};
    unsigned clock = 0, ram_return = 0, io_return = 0, io_cycles = 0;
    uint32_t io_response = 0, data = 0;
    bool cpu_done = false, dma_done = false, cpu_faulted = false;
    uint32_t page_fault_at = 0, page_error = 0;

    void step() {
        rtl.clk = 0;
        rtl.av_wait = clock % 5 == 0;
        rtl.av_rvalid = ram_return && ram_return == clock;
        rtl.mmio_ready = clock % 3 != 0;
        rtl.mmio_rvalid = io_return && io_return == clock;
        rtl.mmio_rdata = rtl.mmio_rvalid ? io_response : 0xdeadbeef;
        for (unsigned i = 0; i != 4; ++i) rtl.av_rdata[i] = response[i];
        rtl.eval();
        cpu_done = rtl.cpu_ready;
        cpu_faulted = rtl.cpu_fault;
        if (rtl.fetch_page_fault || rtl.cpu_fault) {
            page_fault_at = rtl.fault_linear;
            page_error = rtl.fault_code;
        }
        dma_done = rtl.dma_done;
        data = dma_done ? rtl.dma_rdata : rtl.cpu_rdata;
        if (!rtl.av_wait && (rtl.av_read || rtl.av_write)) {
            check(rtl.av_address >= 0x3400000 && rtl.av_address < 0x3500000, "guest DDR escaped physical window");
            auto address = (rtl.av_address - 0x3400000) << 4;
            check(address < 0xa0000 || address >= 0xc0000, "VGA went through the cache");
            if (rtl.av_write)
                check((address < 0xc0000 || address >= 0xc8000) && (address < 0xf0000 || address >= 0x100000),
                      "write to ROM reached DDR");
            if (rtl.av_read) {
                check(ram_return <= clock, "multiple outstanding RAM reads");
                response.fill(0);
                ram_return = clock + 3;
            }
            for (unsigned i = 0; i != 16; ++i) {
                if (rtl.av_read) response[i/4] |= uint32_t(mem[address+i]) << (8*(i%4));
                if (rtl.av_write && (rtl.av_be & (1u<<i))) mem[address+i] = rtl.av_wdata[i/4] >> (8*(i%4));
            }
        }
        if (rtl.mmio_valid && rtl.mmio_ready) {
            auto address = rtl.mmio_addr << 2;
            check(address >= 0xa0000 && address < 0xc0000, "MMIO outside VGA");
            ++io_cycles;
            address -= 0xa0000;
            io_response = 0;
            if (!rtl.mmio_write) io_return = clock+2;
            for (unsigned i = 0; i != 4; ++i) {
                if (rtl.mmio_write && (rtl.mmio_be & (1<<i))) vga[address+i] = rtl.mmio_wdata >> (8*i);
                io_response |= uint32_t(vga[address+i]) << (8*i);
            }
        }
        rtl.clk=1; rtl.eval();
        ++clock;
    }
    uint32_t transfer(uint32_t a, unsigned be, bool write=false, uint32_t v=0, bool dma=false,
                      unsigned span=0, bool write_intent=false) {
        rtl.cpu_valid = !dma; rtl.dma_valid = dma;
        rtl.dma_addr = a; rtl.dma_write = write; rtl.dma_wdata = v;
        rtl.cpu_addr = a; rtl.cpu_write = write; rtl.cpu_wdata = v; rtl.cpu_be = be; rtl.cpu_span = span;
        rtl.cpu_write_intent = write_intent;
        for (unsigned i = 0; i != 200; ++i) {
            step();
            if (dma ? dma_done : cpu_done) {
                rtl.dma_valid = 0; rtl.cpu_valid = 0;
                return data;
            }
        }
        throw std::runtime_error("AT bus failed to acknowledge");
    }
    void fetch(uint32_t pc, uint32_t expected) {
        rtl.pc = pc;
        for (unsigned i=0; i!=100; ++i) {
            step();
            if (rtl.insn_count >= 4 && rtl.insn_bytes[0] == expected) return;
        }
        throw std::runtime_error("instruction fetch returned stale bytes");
    }

    void vga_read_then_dma() {
        const auto issued = io_cycles;
        rtl.cpu_valid = 1; rtl.cpu_write = 0; rtl.cpu_addr = 0xa1231; rtl.cpu_be = 3;
        vga[0x1231] = 0x47; vga[0x1232] = 0xbc;
        for (unsigned i=0; i<100 && io_cycles==issued; ++i) step();
        check(io_cycles == issued+1 && !cpu_done, "VGA read did not wait for its return");
        rtl.dma_valid = 1; rtl.dma_write = 0; rtl.dma_addr = 0x2040;
        mem[0x2040] = 0x87;
        for (unsigned i=0; i<100 && !cpu_done; ++i) {
            step();
            check(!dma_done, "DMA acknowledged before the outstanding CPU read");
        }
        check(cpu_done && (data & 0xffff)==0xbc47 && io_cycles==issued+1,
              "lost or repeated VGA read while DMA was pending");
        rtl.cpu_valid = 0;
        for (unsigned i=0; i<100 && !dma_done; ++i) {
            step();
            check(!cpu_done, "CPU read acknowledged twice");
        }
        check(dma_done && data==0x87, "pending DMA read lost after VGA response");
        rtl.dma_valid = 0;
    }
};

static void paging() {
    Machine m;
    auto put = [&](uint32_t a, uint32_t v) {
        for (unsigned i=0;i<4;i++) m.mem[a+i]=v>>(8*i);
    };
    m.rtl.reset=1;
    m.step();
    m.rtl.reset=0;
    put(0x4100,0x5007);
    put(0x5000,0x7007);
    put(0x5004,0x9007);
    m.mem[0x7ffe]=0x78; m.mem[0x7fff]=0x56;
    m.mem[0x9000]=0x34; m.mem[0x9001]=0x12;
    m.rtl.paging=1; m.rtl.directory=4; m.rtl.fetch_user=1; m.rtl.data_user=1; m.rtl.fetch_required=4;
    m.fetch(0x10000ffe,0x12345678);
    check((m.mem[0x4100]&0x60)==0x20 && (m.mem[0x5000]&0x60)==0x20 &&
          (m.mem[0x5004]&0x60)==0x20, "cross-page fetch did not set both accessed bits");
    check(m.transfer(0x10000ffe,15)==0x12345678 && !m.cpu_faulted, "noncontiguous read pages");
    check(m.transfer(0x10000ffe,15,false,0xdeadbeef,false,0,true)==0x12345678 &&
          !m.cpu_faulted && m.mem[0x7ffe]==0x78 && m.mem[0x9000]==0x34,
          "RMW preflight wrote the operand instead of reading it");
    m.transfer(0x10000ffe,15,true,0x9abcdef0);
    check(!m.cpu_faulted && m.mem[0x7ffe]==0xf0 && m.mem[0x7fff]==0xde &&
          m.mem[0x9000]==0xbc && m.mem[0x9001]==0x9a &&
          (m.mem[0x5000]&0x60)==0x60 && (m.mem[0x5004]&0x60)==0x60, "split paged store or dirty bits");
    m.fetch(0x10000ffe,0x9abcdef0); // physical data writes invalidated both instruction lines
    m.transfer(0x5004,1,true,0x66,true); // DMA is physical and marks the second PTE absent
    m.rtl.pc=0x10000ff0;
    m.rtl.tlb_flush=1; m.step(); m.rtl.tlb_flush=0;
    m.transfer(0x10000ffe,15,false,0,false,0,true);
    check(m.cpu_faulted && m.page_fault_at==0x10001000 && m.page_error==6 &&
          m.mem[0x7ffe]==0xf0 && m.mem[0x9000]==0xbc,
          "RMW preflight lost the write bit on a missing second page");
    m.transfer(0x10000ffe,15,true,0xdeadbeef);
    check(m.cpu_faulted && m.page_fault_at==0x10001000 && m.page_error==6 &&
          m.mem[0x7ffe]==0xf0 && m.mem[0x7fff]==0xde && m.mem[0x9000]==0xbc,
          "second-page fault changed data or lost CR2/error-code information");
    m.transfer(0x10000ffc,15,true,0xdeadbeef,false,8);
    check(m.cpu_faulted && m.mem[0x7ffc]==0 && m.mem[0x7ffd]==0 && m.mem[0x7ffe]==0xf0,
          "qword preflight allowed the first dword to modify RAM");
    m.transfer(0x10000fc0,15,true,0xdeadbeef,false,104);
    check(m.cpu_faulted && m.page_fault_at==0x10001000 && m.page_error==6 && m.mem[0x7fc0]==0,
          "full TSS preflight missed an absent trailing page");
    m.rtl.pc=0x10000ffc;
    for (unsigned i=0;i<60;i++) {
        m.step();
        check(!m.rtl.fetch_page_fault,"unused following page fault escaped speculatively");
    }
    check(m.rtl.insn_count==4,"available instruction fragment");
    m.rtl.fetch_required=5;
    for (unsigned i=0;i<100 && !m.rtl.fetch_page_fault;i++) m.step();
    check(m.rtl.fetch_page_fault && m.rtl.fault_linear==0x10001000 && m.rtl.fault_code==4,
          "instruction crossing a missing page did not fault when needed");
    m.transfer(0x5004,1,true,0x65,true); // present, read-only user page
    m.rtl.tlb_flush=1; m.step(); m.rtl.tlb_flush=0;
    const auto read_only = m.transfer(0x10001000,1);
    check((read_only&0xff)==0xbc && !m.cpu_faulted, "read-only operand should still be readable");
    m.transfer(0x10001000,1,false,0,false,0,true);
    check(m.cpu_faulted && m.page_fault_at==0x10001000 && m.page_error==7 && m.mem[0x9000]==0xbc,
          "RMW preflight ignored write permission on a cached page");
}

int main() {
    try {
        paging();
        Machine m;
        m.rtl.pc = 0xfffffff0;
        m.mem[0xffff0]=0xea;
        m.mem[0xfffff]=0x61;
        m.rtl.reset=1; m.step(); m.rtl.reset=0;
        m.fetch(0xfffffff0,0xea);
        m.transfer(0xfffffff0,1,true,0x90);
        check((m.transfer(0xfffffff0,1)&255)==0xea,"reset alias is writable");
        m.transfer(0x100001,3,true,0x3322);
        m.rtl.a20m=1;
        m.transfer(0x100001,3,true,0x5544);
        check(m.mem[1]==0x44 && m.mem[2]==0x55 && m.mem[0x100001]==0x22,"A20 alias");
        m.transfer(0x100001,1,true,0x77,true);
        check(m.transfer(0x100001,1,false,0,true)==0x77,"DMA incorrectly masked A20");
        check(m.transfer(0xfffff,15)==0x55440061,"A20 crossing operand");
        m.transfer(0x9ffff,15,true,0x44332211);
        check(m.mem[0x9ffff]==0x11 && m.vga[0]==0x22 && m.vga[1]==0x33 && m.vga[2]==0x44,"RAM/VGA split");
        check(m.transfer(0x9ffff,15)==0x44332211,"uncached VGA partial read");
        m.transfer(0xbfffe,15,true,0x12345678);
        check(m.vga[0x1fffe]==0x78 && m.vga[0x1ffff]==0x56 && m.mem[0xc0000]==0,"VGA/ROM split");
        check(m.io_cycles==8,"MMIO command duplication");
        // Native VGA accepts all enabled lanes of one addressed dword.
        const unsigned before = m.io_cycles;
        m.transfer(0xa1000,15,true,0x76543210);
        m.transfer(0xa1001,3,true,0xcdab);
        check(m.transfer(0xa1000,15)==0x76cdab10, "packed VGA dword or word lanes");
        check((m.transfer(0xa1001,3)&0xffff)==0xcdab, "unaligned VGA word response");
        check(m.io_cycles-before==4, "single VGA dword was serialized into byte requests");
        m.transfer(0xa1003,3,true,0xfeec);
        check((m.transfer(0xa1003,3)&0xffff)==0xfeec && m.vga[0x1005]==0, "VGA word crossing a dword");
        m.vga_read_then_dma();
        m.transfer(0x200,15,true,0xccbbaa90);
        m.fetch(0x200,0xccbbaa90);
        m.transfer(0x200,1,true,0x75,true);
        m.fetch(0x200,0xccbbaa75);
        m.rtl.a20m=0;
        check(m.transfer(0x1000000,15)==0xffffffff,"top of RAM aliased");
        m.rtl.pc=0x9000; m.step(); m.step();
        m.rtl.hold=1;
        for (unsigned i=0; i!=20; ++i) m.step();
        check(m.rtl.idle && !m.rtl.av_read && !m.rtl.av_write,"DDR did not drain");
        std::cout<<"PASS PCP5 AT memory, ROM, A20, VGA byte lanes, DMA, grant drain\n";
    } catch (const std::exception& error) {
        std::cerr<<"FAIL "<<error.what()<<"\n"; return 1;
    }
}
