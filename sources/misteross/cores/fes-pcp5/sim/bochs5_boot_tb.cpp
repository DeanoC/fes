// The managed BIOS and a separate protected-mode fixture execute in both the
// real scalar/U-V system top and the CPU-level-5 Pentium reference.
#include "Vpcp5_boot_probe.h"
#include "i386_oracle.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {
using namespace fes_i386;
using Bytes = std::vector<uint8_t>;
bool device_port(unsigned port) {
    return port==0x60 || port==0x64 || port==0x92 || port==0x80 || (port>=0x3b0 && port<=0x3df);
}

struct Io {
    unsigned port;
    bool write;
    uint8_t value;
    bool operator==(const Io &b) const { return port==b.port && write==b.write && value==b.value; }
};
void require(bool v,const char* reason) { if (!v) throw std::runtime_error(reason); }

class BusModel final : public Bus {
public:
    PageMemory ram{1024*1024};
    std::vector<Io> io;
    const std::vector<Io>* observed=nullptr;
    static unsigned offset(uint32_t addr) {
        if (addr>=0xffff0000) addr=0xf0000+(addr&65535);
        if (addr>=1024*1024) throw std::runtime_error("unmapped BIOS fixture address");
        return addr;
    }
    uint8_t *page(uint32_t addr, bool) override { return ram.data()+(offset(addr)&~4095u); }
    void read(uint32_t addr,unsigned n,uint8_t* data) override { std::copy_n(ram.data()+offset(addr),n,data); }
    void write(uint32_t addr,unsigned n,const uint8_t* data) override { std::copy_n(data,n,ram.data()+offset(addr)); }
    uint8_t read_port(unsigned port) const {
        if (port==0x71) return 0; // cold CMOS fixture
        // The fixture has no LPT or COM device. Their probe ports read open bus.
        if ((port>=0x278 && port<=0x27a) || (port>=0x378 && port<=0x37a) ||
            (port>=0x3bc && port<=0x3be) || (port>=0x2e8 && port<=0x2ef) ||
            (port>=0x2f8 && port<=0x2ff) || (port>=0x3e8 && port<=0x3ef) ||
            (port>=0x3f8 && port<=0x3ff)) return 0xff;
        std::fprintf(stderr,"unexpected BIOS port %04x\n",port);
        throw std::runtime_error("unmodeled BIOS input device");
    }
    uint32_t in(uint16_t port,unsigned length) override {
        require(length==1,"input width");
        uint8_t v;
        if (device_port(port)) {
            // Replay the physical controller reply to Bochs at this instruction.
            // An incorrect I/O request disqualifies that reply.
            require(observed && observed->size()>io.size(),"reference KBC input without RTL request");
            const Io& next=observed->at(io.size());
            require(!next.write && next.port==port, "oracle did not request the observed controller byte");
            v=next.value;
        } else v=read_port(port);
        io.push_back({port,false,v}); return v;
    }
    void out(uint16_t port,unsigned length,uint32_t val) override {
        require(length==1,"output width"); io.push_back({port,true,uint8_t(val)});
    }
    uint8_t interrupt_acknowledge() override { throw std::runtime_error("unexpected external interrupt"); }
};

void append32(Bytes &code,uint32_t value,unsigned width=4) {
    for (unsigned i=0;i<width;++i) code.push_back(uint8_t(value>>(8*i)));
}

void mov32(Bytes &code,uint8_t reg,uint32_t value) {
    code.insert(code.end(),{0x66,uint8_t(0xb8+reg)});
    append32(code,value);
}

void multiplication_fixture(Bytes &code) {
    // Fresh upper words on every implicit test expose accidental writes to
    // either half, including EDX as a simultaneous source and destination.
    uint32_t seed=0xf3b65a21;
    auto random=[&]() { seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; return seed; };
    for (unsigned width:{8u,16u,32u}) {
        const uint32_t mask=UINT32_MAX>>(32-width), sign=uint32_t(1)<<(width-1);
        const std::array<uint32_t,8> edges={0,1,2,3,sign-1,sign,sign+1,mask};
        for (unsigned n=0;n<96;++n) {
            const uint32_t a=n<64 ? edges[n/8] : random();
            const uint32_t b=n<64 ? edges[n%8] : random();
            const unsigned rm=width==8 ? n%8 : (n%2 ? 2 : 3);
            unsigned base=width==8 ? rm%4 : rm;
            for (unsigned sign_mode=0;sign_mode<2;++sign_mode) {
                mov32(code,0,((0x5abcfe00u & ~mask) | (a & mask)));
                mov32(code,2,0xcdeffdff);
                if (width==8 && rm>=4) {
                    code.insert(code.end(),{uint8_t(0xb0+rm),uint8_t(b)});
                } else if (base!=0) {
                    mov32(code,base,(0xcdeffd00u & ~mask) | (b & mask));
                }
                if (width==32) code.push_back(0x66);
                code.insert(code.end(),{uint8_t(width==8 ? 0xf6 : 0xf7),
                                         uint8_t(0xe0+(sign_mode<<3)+rm)});
            }
        }
    }
    // Memory MUL/IMUL and all immediate sizes, with an unaligned source.
    // Each IMUL destination differs from its memory source.
    mov32(code,6,0x400);
    code.insert(code.end(),{0x66,0xc7,0x44,1,0x81,0xff,0xff,0xff}); // [SI+1] = -127
    for (uint8_t group:{uint8_t(0x20),uint8_t(0x28)}) {
        mov32(code,0,0xa5b6fe81);
        code.insert(code.end(),{0xf6,uint8_t(0x06|group),0x01,0x04}); // absolute byte
        code.insert(code.end(),{0xf7,uint8_t(0x44|group),1}); // word [SI+1]
        code.insert(code.end(),{0x66,0xf7,uint8_t(0x84|group),1,0}); // dword [SI+1]
    }
    for (bool wide:{false,true}) {
        mov32(code,1,0x74137fff);
        if (wide) code.push_back(0x66);
        code.insert(code.end(),{0x0f,0xaf,0x4c,1}); // IMUL (E)CX,[SI+1]
        if (wide) code.push_back(0x66);
        code.insert(code.end(),{0x0f,0xaf,0xc9}); // IMUL (E)CX,(E)CX
        if (wide) code.push_back(0x66);
        code.insert(code.end(),{0x6b,0x0e,0x01,0x04,0x80}); // (E)CX,[401h],-128
        if (wide) code.push_back(0x66);
        code.insert(code.end(),{0x69,0x94,1,0}); // (E)DX,[SI+1],signed immediate
        append32(code,0x8000f123,wide ? 4 : 2);
        if (wide) code.push_back(0x66);
        code.insert(code.end(),{0x6b,0xd1,0xff}); // (E)DX,(E)CX,-1
    }
}

void scalar_alu_fixture(Bytes &code) {
    // Mix alias positions and direction encodings, including same-GPR high
    // and low byte operations. The CMP preset gives ADC/SBB both carry inputs.
    for (unsigned width:{8u,16u,32u}) {
        const uint32_t sign=uint32_t(1)<<(width-1);
        for (unsigned fn=0;fn<8;++fn) {
            for (unsigned form=0;form<4;++form) {
                for (uint32_t carry:{0u,1u}) {
                    mov32(code,1,1-carry);
                    code.insert(code.end(),{0x66,0x83,0xf9,1});
                    mov32(code,0,width==8 ? 0x4758807f : 0x80008000 | (sign-1));
                    mov32(code,3,width==8 ? 0x276cfe81 : sign|1);
                    if (width==32) code.push_back(0x66);
                    const uint8_t op=uint8_t((fn<<3)+(width==8 ? 0 : 1));
                    if (form<=1) {
                        code.push_back(op+form*2);
                        // r/m = AH, reg = AL for one form; r/m = BL, reg = AH for the other.
                        code.push_back(width==8 ? (form ? 0xe3 : 0xc4) : 0xd8);
                    } else if (form==2) {
                        code.push_back(op+4);
                        append32(code,carry ? 0xffffffff : 1,width/8);
                    } else {
                        code.push_back(width==8 ? 0x80 : 0x83);
                        code.push_back(uint8_t(0xc0+(fn<<3)+(width==8 ? 7 : 3)));
                        code.push_back(carry ? 0x80 : 1);
                    }
                }
            }
        }
    }
}

void memory_comparison_fixture(Bytes &code) {
    // Distinct segment bases and a patterned RAM image distinguish SS/BP
    // defaults from DS and make a wrong ModR/M address affect the flags.
    code.insert(code.end(),{0xb8,0,1,0x8e,0xd8,0xb8,0,2,0x8e,0xc0,0xb8,0,3,0x8e,0xd0});
    mov32(code,0,0x83574221); mov32(code,1,0xfc0180aa);
    mov32(code,3,0x150); mov32(code,5,0x180); mov32(code,6,0x10); mov32(code,7,0x24);
    unsigned n=0;
    for (unsigned mod:{0u,1u,2u}) {
        for (unsigned rm=0;rm<8;++rm) {
            for (unsigned width:{8u,16u,32u}) {
                for (unsigned form=0;form<6;++form,++n) {
                    const unsigned seg=n%5;
                    if (width==32 && n%2) code.push_back(0x66);
                    if (seg) code.push_back(uint8_t(0x26+(seg-1)*8));
                    if (width==32 && n%2==0) code.push_back(0x66);
                    const uint8_t op=uint8_t(form==0 ? 0x38 : form==1 ? 0x3a : form==2 ? 0x84 :
                                             form==3 ? 0xf6 : form==4 || width==8 ? 0x80 : 0x82);
                    code.push_back(op+(width!=8));
                    const unsigned field=form==3 ? 0 : form>=4 ? 7 : width==8 ? 5 : 1;
                    code.push_back(uint8_t((mod<<6)|(field<<3)|rm));
                    if (mod==0 && rm==6) append32(code,0x126,2);
                    if (mod==1) code.push_back(0xf3);
                    if (mod==2) append32(code,0x10f,2);
                    if (form>=3) append32(code,0xb7318f81,form==5 ? 1 : width/8);
                }
            }
        }
    }
    // Opposite edges of offset wrap: a byte at FFFF is legal and a word at
    // offset (1 + FFFF) is legal. A separate fixture faults a crossing word.
    code.insert(code.end(),{0x80,0x3e,0xff,0xff,0xa5,0xbe,1,0,0x81,0x7c,0xff,0xa5,0xa5});
    code.insert(code.end(),{0x66,0xa9,0x00,0x01,0x80,0xff,0xf6,0xc4,0x80,0xf7,0xc1,0,0x80});
    code.insert(code.end(),{0xb8,0,0,0x8e,0xd8,0x8e,0xc0,0x8e,0xd0});
}

Bytes protected_fixture() {
    Bytes rom(65536,0xf4);
    const Bytes reset={0xea,0x00,0x00,0x00,0xf0};
    std::copy(reset.begin(),reset.end(),rom.begin()+0xfff0);
    // Real-mode GDT pointer is in RAM at 0:200. The far jump loads descriptor 8.
    const Bytes prologue={
        0xfa,0xb0,2,0xe6,0x92,
        // Mixed byte, high-byte, word and dword accumulator rules, including
        // ADC with carry-in, SBB borrowing across FFh, and sign-extended 83h.
        0xbb,0xff,0x7f,0x80,0xc3,1,0x80,0xd7,0x7f,0x80,0xfb,1,0x80,0xdb,0xff,
        0x80,0xcb,0x80,0x80,0xe7,0x0f,0x80,0xfb,0xff,0x80,0xeb,2,0x80,0xf7,0x55,
        0x81,0xcb,0x00,0xf0,0x83,0xe3,0x80,0x66,0x83,0xf3,0xff,
        0x0f,0x01,0x16,0,2, 0x0f,0x20,0xc0, 0x0c,1, 0x0f,0x22,0xc0,
                          0x66,0xea,0,1,0,0,8,0};
    Bytes program;
    multiplication_fixture(program);
    scalar_alu_fixture(program);
    memory_comparison_fixture(program);
    program.insert(program.end(),prologue.begin(),prologue.end());
    require(program.size()<0xfff0,"reset fixture overflowed its ROM");
    std::copy(program.begin(),program.end(),rom.begin());
    return rom;
}

void boot_image(BusModel &bus,const Bytes &rom,bool pm) {
    std::memset(bus.ram.data(),0,bus.ram.size());
    bus.io.clear();
    std::copy(rom.begin(),rom.end(),bus.ram.data()+0xf0000);
    std::fill_n(bus.ram.data()+0x400,256,0xa5);
    if (pm) {
        uint32_t pattern=0x54f35bc1;
        for (unsigned a=0x1000;a<0x4000;++a) {
            pattern^=pattern<<13; pattern^=pattern>>17; pattern^=pattern<<5;
            bus.ram[a]=uint8_t(pattern);
        }
        const uint8_t pointer[]={23,0,0,3,0,0};
        const uint8_t desc[]={0xff,0xff,0,0,0,0x9a,0xcf,0, 0xff,0xff,0,0,0,0x92,0xcf,0};
        std::copy_n(pointer,6,bus.ram.data()+0x200);
        std::copy_n(desc,16,bus.ram.data()+0x308);
        const Bytes entry={0xb8,16,0,0,0, 0x8e,0xd8, 0x8e,0xc0, 0x8e,0xd0,
                           0xbb,0x78,0x56,0x34,0x12, 0xb9,2,0,0,0, 0x01,0xd9, 0xf4};
        std::copy(entry.begin(),entry.end(),bus.ram.data()+0x100);
    }
}

struct Counts {
    unsigned instructions=0, stores=0, pairs=0, multiplies=0, memory_compares=0;
    unsigned implicit[3][2][2]{}; // width, signedness, CF
    uint32_t stop=0;
};

Counts run(Oracle &ref,BusModel &refbus,const Bytes &rom,bool pm,unsigned fault_vector=0) {
    BusModel dutbus;
    refbus.observed=&dutbus.io;
    boot_image(refbus,rom,pm);
    boot_image(dutbus,rom,pm);
    ref.reset(); ref.set_a20(true);
    auto initial=ref.get_state();
    // Stock Bochs clears EDX on reset. P5's reset EDX carries the processor
    // signature; this is the independently probed model's CPUID.1:EAX.
    initial.gpr[REG_EDX]=0x543;
    ref.set_state(initial);
    ref.invalidate(0,1024*1024);
    ref.invalidate(0xffff0000,65536);
    Vpcp5_boot_probe dut;
    dut.reset=1; dut.clk=0; dut.pair_enable=1;
    dut.av_wait=0; dut.av_rvalid=0; dut.io_ready=0; dut.eval();
    dut.clk=1; dut.eval(); dut.clk=0; dut.reset=0; dut.eval();
    Counts c;
    bool entered_flat=false, cleared_bda=false;
    uint32_t flags_mask=0xed7;
    std::vector<unsigned> written;
    size_t verified_io=0;
    std::array<uint32_t,4> line{};
    unsigned return_tick=0;
    for (unsigned tick=0; tick<2500000; ++tick) {
        const uint32_t address=dut.fetch_addr;
        dut.av_wait=tick%5==1; dut.av_rvalid=return_tick && return_tick==tick;
        for (unsigned i=0;i<4;++i) dut.av_rdata[i]=line[i];
        dut.io_ready=tick%7!=3;
        dut.eval();
        require(!dut.mmio_valid,"VGA device input required");
        if (dut.io_accepted) {
            if (dut.io_write) dutbus.out(dut.io_port,1,dut.io_wdata);
            else if (device_port(dut.io_port))
                dutbus.io.push_back({dut.io_port,false,uint8_t(dut.device_data)});
            else dut.io_rdata=dutbus.in(dut.io_port,1);
        }
        if (!dut.av_wait && (dut.av_read || dut.av_write)) {
            require(dut.av_address>=0x3400000 && dut.av_address<0x3410000,"DDR escaped fixture window");
            const unsigned base=(dut.av_address-0x3400000)<<4;
            if (fault_vector) require(base!=0xfff0 && base!=0x10000,"faulting memory compare reached DDR");
            if (dut.av_read) {
                require(return_tick<=tick,"multiple outstanding Avalon reads");
                return_tick=tick+3; line.fill(0);
                for (unsigned i=0;i<16;++i)
                    line[i/4]|=uint32_t(dutbus.ram[base+i])<<(8*(i%4));
            } else {
                for (unsigned i=0;i<16;++i) if (dut.av_be & (1u<<i)) {
                    dutbus.ram[base+i]=dut.av_wdata[i/4]>>(8*(i%4));
                    written.push_back(base+i);
                }
                ++c.stores;
            }
        }
        dut.eval(); dut.clk=1; dut.eval(); dut.clk=0; dut.eval();
        if (dut.flat_active) entered_flat=true;
        if (dut.retire_count) {
            for (unsigned i=0;i<dut.retire_count;++i) {
                const State before=ref.get_state();
                unsigned at=BusModel::offset(before.seg[SEG_CS].base+before.eip);
                bool prefix=false;
                while (refbus.ram[at]==0x66 || refbus.ram[at]==0x26 || refbus.ram[at]==0x2e ||
                       refbus.ram[at]==0x36 || refbus.ram[at]==0x3e) {
                    if (refbus.ram[at++]==0x66) prefix=true;
                }
                const unsigned opcode=refbus.ram[at];
                const unsigned field=(refbus.ram[at+1]>>3)&7;
                const bool implicit=(opcode==0xf6 || opcode==0xf7) && (field==4 || field==5);
                const bool multiply=implicit || opcode==0x69 || opcode==0x6b ||
                                    (opcode==0x0f && refbus.ram[at+1]==0xaf);
                constexpr unsigned szp=0xc4, af=0x10, of=0x800;
                const bool group=opcode==0x80 || opcode==0x81 || opcode==0x83;
                const bool test=opcode==0x84 || opcode==0x85 ||
                                ((opcode==0xf6 || opcode==0xf7) && field==0);
                if ((refbus.ram[at+1]>>6)!=3 && (test || (opcode>=0x38 && opcode<=0x3b) || (group && field==7)))
                    ++c.memory_compares;
                if (multiply) {
                    flags_mask=(flags_mask & ~(szp|af)) | of | 1; // MUL defines CF and OF
                } else if (opcode==0xc0 || opcode==0xc1 || opcode==0xd0 || opcode==0xd1) {
                    const unsigned count=(opcode&0x10) ? 1 : refbus.ram[at+2]&31;
                    if (count) flags_mask=(flags_mask | szp) & ~af;
                    if (count>1) flags_mask &= ~of;
                    else if (count==1) flags_mask |= of;
                } else if ((opcode<0x40 && (opcode&7)<6) || group) {
                    const unsigned fn=group ? field : opcode>>3;
                    flags_mask |= of|szp;
                    if (fn==1 || fn==4 || fn==6) flags_mask &= ~af;
                    else flags_mask |= af;
                } else if (opcode>=0x40 && opcode<0x50) {
                    flags_mask |= of|szp|af;
                } else if (test || opcode==0xa8 || opcode==0xa9) {
                    flags_mask=(flags_mask | of | szp) & ~af;
                }
                auto step=ref.step();
                require(step.retired && step.events.empty(),"exception in reference before reported RTL retirement");
                if (multiply) {
                    ++c.multiplies;
                    if (implicit) {
                        const unsigned size=opcode==0xf6 ? 0 : prefix ? 2 : 1; // all in reset fixture CS16
                        ++c.implicit[size][field==5][ref.get_state().eflags&1];
                    }
                }
                ++c.instructions;
            }
            if (dut.retire_count==2) ++c.pairs;
            const State s=ref.get_state();
            const uint32_t refaddr=s.seg[SEG_CS].base+s.eip;
            if (refaddr!=dut.fetch_addr || s.seg[SEG_CS].selector!=dut.cs || s.cr0!=dut.cr0 ||
                ((s.eflags^dut.eflags)&flags_mask)) {
                std::fprintf(stderr,"after %u at %08x: RTL %08x flags %08x, Bochs %08x flags %08x\n",
                             c.instructions,address,dut.fetch_addr,dut.eflags,refaddr,s.eflags);
                throw std::runtime_error("next PC or defined flags differ");
            }
            for (unsigned r=0;r<8;++r) {
                dut.debug_reg=r; dut.eval();
                if (s.gpr[r]!=dut.debug_data) {
                    std::fprintf(stderr,"at %08x: reg %u RTL %08x Bochs %08x\n",address,r,dut.debug_data,s.gpr[r]);
                    throw std::runtime_error("boot register mismatch");
                }
            }
            require(dutbus.io.size()==refbus.io.size(),"boot I/O count differs");
            while (verified_io<dutbus.io.size()) {
                require(dutbus.io[verified_io]==refbus.io[verified_io],"boot I/O differs");
                ++verified_io;
            }
            for (unsigned a:written) require(dutbus.ram[a]==refbus.ram[a],"boot memory write differs");
            if (!pm && !cleared_bda && address==0xfe0cc)
                cleared_bda=std::all_of(dutbus.ram.data()+0x400,dutbus.ram.data()+0x500,
                                        [](uint8_t b){return b==0;});
            written.clear();
        }
        if (dut.stopped) {
            c.stop=dut.fetch_addr;
            if (fault_vector) {
                const auto before=ref.get_state();
                require(dut.stop_reason==3 && c.stores==0 && c.memory_compares==0 &&
                        dut.eflags==before.eflags && c.stop==before.seg[SEG_CS].base+before.eip,
                        "cross-limit comparison changed state");
                const auto fault=ref.step();
                require(!fault.retired && !fault.events.empty() && fault.events[0].vector==fault_vector,
                        "Bochs segment exception differs");
                return c;
            }
            require(dut.stop_reason==1,"unexpected fault before capability stop");
            if (pm) {
                if (!entered_flat)
                    std::fprintf(stderr,"protected fixture stopped at %08x (%02x %02x %02x), %u multiplies\n",
                                 c.stop,dutbus.ram[c.stop],dutbus.ram[c.stop+1],dutbus.ram[c.stop+2],c.multiplies);
                require(entered_flat && c.pairs>0 && dutbus.ram[0x30d]==0x9b &&
                        dutbus.ram[0x315]==0x93, "flat U/V execution or descriptor accessed-bit write missing");
                require(dutbus.ram[c.stop]==0xf4,"protected-mode fixture failed before sentinel");
                require(c.memory_compares==434,"protected fixture omitted a memory CMP/TEST");
                require(c.multiplies==592,"protected fixture omitted a multiplication");
                for (const auto &width:c.implicit)
                    for (const auto &sign:width)
                        require(sign[0] && sign[1],"implicit multiply missed a CF/OF outcome");
            } else {
                // This is an explicit capability boundary. Extending the scalar
                // instruction set must advance its recorded stop and regression.
                require(!entered_flat && c.multiplies==7 && c.memory_compares==16 && c.stop==0xfe229 &&
                        dutbus.ram[c.stop]==0xcd && dutbus.ram[c.stop+1]==0x10,
                        "firmware stopped outside software video interrupt");
                require(c.stores>=128 && refbus.io.size()>=8,"POST omitted memory or I/O initialization");
                require(cleared_bda,"BIOS data area did not clear");
            }
            return c;
        }
    }
    std::fprintf(stderr,"cycle limit at %08x after %u retirements, %zu I/O events, last port %04x\n",dut.fetch_addr,c.instructions,dutbus.io.size(),dutbus.io.empty()?0:dutbus.io.back().port);
    throw std::runtime_error("boot trace exceeded cycle limit");
}
} // namespace

int main(int argc,char **argv) {
    try {
        require(argc==2,"supply locked BIOS path");
        std::ifstream stream(argv[1],std::ios::binary);
        Bytes rom{std::istreambuf_iterator<char>(stream),{}};
        require(rom.size()==65536,"invalid BIOS length");
        BusModel refbus;
        auto ref=make_oracle(refbus);
        for (unsigned vector:{13u,12u}) {
            Bytes fault_rom(65536,0xf4);
            const Bytes jump={0xea,0,0,0,0xf0};
            std::copy(jump.begin(),jump.end(),fault_rom.begin()+0xfff0);
            Bytes fault_code={0xbc,0x00,0x09,0x3c,1}; // stack and known flags
            if (vector==12) fault_code.push_back(0x36); // SS instead of DS
            fault_code.insert(fault_code.end(),{0x81,0x3e,0xff,0xff,0x55,0xaa});
            std::copy(fault_code.begin(),fault_code.end(),fault_rom.begin());
            run(*ref,refbus,fault_rom,false,vector);
        }
        Counts firmware=run(*ref,refbus,rom,false);
        Counts pm=run(*ref,refbus,protected_fixture(),true);
        std::printf("{\"status\":\"pass\",\"firmware_retirements\":%u,\"firmware_ddr_write_beats\":%u,"
                    "\"firmware_next_physical\":\"%08x\",\"mode_entry_retirements\":%u,\"fixture_multiplies\":%u,\"memory_comparisons\":%u,\"segment_faults\":2,\"flat_pairs\":%u}\n",
                    firmware.instructions,firmware.stores,firmware.stop,pm.instructions,pm.multiplies,pm.memory_compares,pm.pairs);
    } catch (const std::exception &error) {
        std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1;
    }
}
