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
        if (port==0x60 || port==0x64 || port==0x92 || port==0x80) {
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
    std::copy(prologue.begin(),prologue.end(),rom.begin());
    return rom;
}

void boot_image(BusModel &bus,const Bytes &rom,bool pm) {
    std::memset(bus.ram.data(),0,bus.ram.size());
    bus.io.clear();
    std::copy(rom.begin(),rom.end(),bus.ram.data()+0xf0000);
    std::fill_n(bus.ram.data()+0x400,256,0xa5);
    if (pm) {
        const uint8_t pointer[]={23,0,0,3,0,0};
        const uint8_t desc[]={0xff,0xff,0,0,0,0x9a,0xcf,0, 0xff,0xff,0,0,0,0x92,0xcf,0};
        std::copy_n(pointer,6,bus.ram.data()+0x200);
        std::copy_n(desc,16,bus.ram.data()+0x308);
        const Bytes entry={0xb8,16,0,0,0, 0x8e,0xd8, 0x8e,0xc0, 0x8e,0xd0,
                           0xbb,0x78,0x56,0x34,0x12, 0xb9,2,0,0,0, 0x01,0xd9, 0xf4};
        std::copy(entry.begin(),entry.end(),bus.ram.data()+0x100);
    }
}

struct Counts { unsigned instructions=0, stores=0, pairs=0; uint32_t stop=0; };

Counts run(Oracle &ref,BusModel &refbus,const Bytes &rom,bool pm) {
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
    uint32_t flags_mask=0xec7;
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
        if (dut.io_valid && dut.io_ready) {
            if (dut.io_write) dutbus.out(dut.io_port,1,dut.io_wdata);
            else if (dut.io_port==0x60 || dut.io_port==0x64 || dut.io_port==0x92 || dut.io_port==0x80)
                dutbus.io.push_back({dut.io_port,false,uint8_t(dut.device_data)});
            else dut.io_rdata=dutbus.in(dut.io_port,1);
        }
        if (!dut.av_wait && (dut.av_read || dut.av_write)) {
            require(dut.av_address>=0x3400000 && dut.av_address<0x3410000,"DDR escaped fixture window");
            const unsigned base=(dut.av_address-0x3400000)<<4;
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
                if (refbus.ram[at]==0x66) ++at;
                const unsigned opcode=refbus.ram[at];
                if (opcode==0xc0 || opcode==0xc1) {
                    const unsigned count=refbus.ram[at+2]&31;
                    if (count>1) flags_mask &= ~0x800u;
                    else if (count==1) flags_mask |= 0x800;
                } else if ((opcode<0x40 && (opcode&7)<6) || (opcode>=0x40 && opcode<0x50) ||
                           opcode==0x80 || opcode==0x81 || opcode==0x83 || opcode==0x84 ||
                           opcode==0x85 || opcode==0xa8 || opcode==0xd0 || opcode==0xd1) {
                    flags_mask |= 0x800;
                }
                auto step=ref.step();
                require(step.retired && step.events.empty(),"exception in reference before reported RTL retirement");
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
            require(dut.stop_reason==1,"unexpected fault before capability stop");
            if (pm) {
                require(entered_flat && c.pairs>0 && dutbus.ram[0x30d]==0x9b &&
                        dutbus.ram[0x315]==0x93, "flat U/V execution or descriptor accessed-bit write missing");
                require(dutbus.ram[c.stop]==0xf4,"protected-mode fixture failed before sentinel");
            } else {
                // This is an explicit capability boundary. Extending the scalar
                // instruction set must advance its recorded stop and regression.
                require(!entered_flat && c.stop==0xf9ac3 && dutbus.ram[c.stop]==0xf6 && dutbus.ram[c.stop+1]==0xe7,
                        "firmware stopped outside the measured CMOS BCD conversion");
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
        Counts firmware=run(*ref,refbus,rom,false);
        Counts pm=run(*ref,refbus,protected_fixture(),true);
        std::printf("{\"status\":\"pass\",\"firmware_retirements\":%u,\"firmware_ddr_write_beats\":%u,"
                    "\"firmware_next_physical\":\"%08x\",\"mode_entry_retirements\":%u,\"flat_pairs\":%u}\n",
                    firmware.instructions,firmware.stores,firmware.stop,pm.instructions,pm.pairs);
    } catch (const std::exception &error) {
        std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1;
    }
}
