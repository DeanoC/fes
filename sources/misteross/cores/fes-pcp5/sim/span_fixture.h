// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct GuestMemory {
    std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 20);
    uint32_t cursor = 0;
    void bytes(std::initializer_list<uint8_t> code) {
        for (auto byte : code) mem.at(cursor++) = byte;
    }
    void word(uint32_t addr, uint32_t value) {
        for (int i = 0; i < 4; i++) mem.at(addr+i) = value >> (8*i);
    }
    uint32_t word(uint32_t addr) const {
        uint32_t v = 0;
        for (unsigned i = 0; i < 4; i++) v |= uint32_t(mem.at(addr+i)) << (8*i);
        return v;
    }
    void imm(uint32_t value) { word(cursor,value); cursor += 4; }
    void mov(unsigned reg, uint32_t value) { bytes({uint8_t(0xb8+reg)}); imm(value); }
    void fld(uint32_t address) { bytes({0xd9,0x05}); imm(address); }
    void fistp(uint32_t address) { bytes({0xdb,0x1d}); imm(address); }
};

struct SpanResult {
    unsigned clocks, issued, pairs, overlap;
};

// Original, unmodified instructions from the pinned DOS executable. Enter
// D_DrawSpans8 with 17 pixels left and validate its two eight-pixel segments.
template<class Machine>
static SpanResult quake_span(const std::vector<uint8_t>& exe, bool paired) {
    Machine m(paired);
    constexpr uint32_t begin=0xfffb, end=0x10215, texture=0x40000, pixels=0x50000;
    check(exe.size()>end,"truncated executable");
    std::copy(exe.begin()+begin,exe.begin()+end,m.mem.begin()+begin);
    m.mem[end]=0x0f; m.mem[end+1]=0x0b;
    for (unsigned i=0;i<32;i++) m.mem[texture+i]=i+1;
    m.word(0x700,0x41000000);    // s/z = 8 at the end of first segment
    m.word(0x704,0x3f800000);    // t/z = 1, 1/z = 1
    m.word(0x606c8,0x47800000);  // 65536
    m.word(0x60578,0x41000000);  // d_sdivzstepu * 8
    m.word(0x60534,0x7fffff); m.word(0x60538,0x1ffff);
    m.word(0x60540,128); m.word(0x6055c,65536);
    m.fld(0x700); m.fld(0x704); m.fld(0x704); m.fld(0x606c8);
    m.mov(1,17); m.mov(6,texture); m.mov(7,pixels);
    m.bytes({0xe9}); m.imm(begin-(m.cursor+4));
    for (unsigned i=0; i<500 && m.rtl.pc!=begin; i++) m.step();
    check(m.rtl.pc==begin,"failed to enter DOS kernel");
    m.cycles=m.issued=m.pairs=m.integer_during_fp=0;
    m.run();
    check(m.rtl.pc==end,"unexpected side exit in DOS span");
    for (unsigned i=0; i<16; i++) check(m.mem[pixels+i]==i+1,"incorrect DOS span pixel");
    check(m.mem[pixels-1]==0 && m.mem[pixels+16]==0,"span overwrote guard");
    check(m.integer_during_fp!=0,"DOS span failed to overlap FDIV and pixel work");
    return {m.cycles,m.issued,m.pairs,m.integer_during_fp};
}

template<class Machine>
static void benchmark(const char* path) {
    std::ifstream f(path,std::ios::binary);
    check(f.is_open(),"cannot open verified DOS executable");
    const std::vector<uint8_t> exe{std::istreambuf_iterator<char>(f),{}};
    auto u=quake_span<Machine>(exe,false), uv=quake_span<Machine>(exe,true);
    check(u.issued==uv.issued && uv.pairs>0 && uv.clocks<u.clocks,"DOS kernel pairing regression");
    for (auto a : {u,uv}) std::cout << "Quake DOS span, 16 pixels: " << a.clocks
        << " clocks, " << a.issued << " instructions, " << a.pairs << " pairs, "
        << a.overlap << " integer instructions during pending x87 work\n";
}
