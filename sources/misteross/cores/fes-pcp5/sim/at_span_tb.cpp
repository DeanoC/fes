// SPDX-License-Identifier: MIT
#include "Vat_span_probe.h"
#include "span_fixture.h"
#include "span16_fixture.h"
#include <array>

namespace {
enum class Delay { CachedSpan, BootProbe };
struct Capture {
    std::vector<uint32_t> entry, final, retired;
    std::vector<uint8_t> ram;
    unsigned reads=0, writes=0, entry_clock=0;
};

template<Delay delay>
struct Machine : GuestMemory {
    Vat_span_probe rtl;
    static inline std::array<Capture,2> runs;
    Capture &record;
    bool paired, measuring=false;
    uint32_t entry_pc;
    unsigned cycles=0, issued=0, pairs=0, integer_during_fp=0;
    unsigned tick=0, return_at=0;
    std::array<uint32_t,4> reply{};

    explicit Machine(bool enable, uint32_t entry=0xfffb, size_t bytes_of_ram=1u<<20)
        : record(runs[enable]), paired(enable), entry_pc(entry) {
        mem.resize(bytes_of_ram);
        // Enter flat mode through architectural reset, the GDT and segment
        // loads, then run the common span's x87/register setup at address zero.
        cursor=0xffff0; bytes({0xea,0,0,0,0xf0});
        cursor=0xf0000;
        bytes({0xfa,0x0f,0x01,0x16,0,2,0x0f,0x20,0xc0,0x0c,1,0x0f,0x22,0xc0,
               0x66,0xea,0x00,0x08,0,0,8,0});
        cursor=0x200; bytes({23,0,0,3,0,0});
        cursor=0x308; bytes({0xff,0xff,0,0,0,0x9a,0xcf,0,0xff,0xff,0,0,0,0x92,0xcf,0});
        cursor=0x800; mov(0,16); bytes({0x8e,0xd8,0x8e,0xc0,0x8e,0xd0});
        mov(0,1); bytes({0x85,0xc0}); mov(0,0); mov(2,0);
        bytes({0xe9}); imm(0u-(cursor+4));
        cursor=0;

        rtl.pair_enable=0; rtl.debug_reg=0;
        rtl.reset=1; step(); rtl.reset=0;
    }

    std::vector<uint32_t> state() {
        std::vector<uint32_t> result{rtl.pc,rtl.eflags,rtl.fp_control,rtl.fp_status,rtl.fp_valid};
        for (unsigned r=0;r<8;++r) {
            rtl.debug_reg=r; rtl.eval();
            result.push_back(rtl.debug_data);
            if (rtl.fp_valid&(1u<<r))
                for (unsigned i=0;i<3;++i) result.push_back(rtl.fp_value[i]);
        }
        return result;
    }

    void step() {
        rtl.clk=0;
        if (!measuring && rtl.flat_active && rtl.pc==entry_pc) {
            record.entry=state();
            record.entry_clock=tick;
            measuring=true;
            rtl.pair_enable=paired;
        }
        // Same backpressure patterns as cache_tb and bochs5_boot_tb, both
        // returning a single accepted read three clocks later.
        rtl.av_wait=delay==Delay::CachedSpan ? tick%7<2 : tick%5==1;
        rtl.av_rvalid=return_at!=0 && return_at==tick;
        for (unsigned i=0;i<4;++i) rtl.av_rdata[i]=reply[i];
        rtl.eval();
        const bool pending=rtl.fp_busy;
        check(!rtl.mmio_valid && !rtl.io_valid,"span reached a peripheral");
        if (!rtl.av_wait && (rtl.av_read || rtl.av_write)) {
            check(rtl.av_read!=rtl.av_write,"simultaneous Avalon read/write");
            check(rtl.av_address>=0x3400000 && rtl.av_address-0x3400000<mem.size()/16,"access outside guest DDR window");
            const unsigned at=(rtl.av_address-0x3400000)<<4;
            if (rtl.av_read) {
                check(return_at<=tick,"second outstanding DDR read");
                for (unsigned i=0;i<4;++i) reply[i]=word(at+4*i);
                return_at=tick+3;
                if (measuring) ++record.reads;
            } else {
                for (unsigned i=0;i<16;++i)
                    if (rtl.av_be&(1u<<i)) mem.at(at+i)=rtl.av_wdata[i/4]>>(8*(i%4));
                if (measuring) ++record.writes;
            }
        }
        rtl.clk=1; rtl.eval();
        if (measuring && rtl.retire_count) {
            record.retired.push_back(rtl.retire_pc0);
            if (rtl.retire_count==2) record.retired.push_back(rtl.retire_pc1);
            const uint8_t op=mem.at(rtl.retire_pc0);
            if (pending && (op&0xf8)!=0xd8 && op!=0x9b) integer_during_fp+=rtl.retire_count;
        }
        issued+=rtl.retire_count; pairs+=rtl.retire_count==2;
        ++tick; ++cycles;
        rtl.clk=0; rtl.eval();
    }

    void run() {
        for (unsigned i=0;i<10000;++i) {
            step();
            if (rtl.stopped && !rtl.fp_busy) {
                check(measuring && rtl.stop_reason==1,"unexpected AT span termination");
                record.final=state(); record.ram=mem;
                return;
            }
        }
        throw std::runtime_error("AT span timeout at "+std::to_string(rtl.pc));
    }
};

template<Delay delay>
void measure(const std::vector<uint8_t>& exe, const char *label) {
    using M=Machine<delay>;
    const auto scalar=quake_span<M>(exe,false), paired=quake_span<M>(exe,true);
    const auto &s=M::runs[0], &p=M::runs[1];
    check(s.entry==p.entry && s.entry_clock==p.entry_clock,"AT span entry or Avalon phase differs");
    check(s.final==p.final && s.ram==p.ram,"AT span final register or memory mismatch");
    check(s.retired==p.retired && s.retired.size()==scalar.issued && scalar.issued==paired.issued,
          "AT span retirement stream differs");
    check(scalar.pairs==0 && paired.pairs>0 && paired.clocks<scalar.clocks,"AT span pairing regression");
    auto row=[&](const char *mode,const SpanResult &result,const Capture &capture) {
        std::cout<<"{\"benchmark\":\"quake_at_span\",\"delay\":\""<<label<<"\",\"mode\":\""<<mode
                 <<"\",\"clocks\":"<<result.clocks<<",\"retirements\":"<<result.issued<<",\"pairs\":"<<result.pairs
                 <<",\"integer_during_x87\":"<<result.overlap<<",\"ddr_reads\":"<<capture.reads
                 <<",\"ddr_writes\":"<<capture.writes<<",\"pixels\":16}\n";
    };
    row("scalar",scalar,s); row("paired",paired,p);
}
}

int main(int argc,char **argv) {
    try {
        check(argc==2 || (argc==3 && std::string(argv[2])=="--span16"),"supply pinned Quake DOS executable");
        std::ifstream file(argv[1],std::ios::binary);
        check(file.is_open(),"unable to read Quake DOS executable");
        const std::vector<uint8_t> exe{std::istreambuf_iterator<char>(file),{}};
        if (argc==3) {
            using M=Machine<Delay::CachedSpan>;
            const auto scalar=span16::run<M>(exe,false), paired=span16::run<M>(exe,true);
            check(M::runs[0].entry==M::runs[1].entry && M::runs[0].entry_clock==M::runs[1].entry_clock,
                  "16-pixel entry state or Avalon phase differs between runs");
            check(scalar.pairs==0 && paired.pairs>0,"16-pixel issue mode incorrect");
            for (auto result:{scalar,paired})
                std::cout << "PASS native DOS Quake 16-pixel block on AT: " << result.clocks
                          << " clocks, " << result.issued << " instructions, " << result.pairs << " pairs, "
                          << result.overlap << " integer instructions during pending x87 work\n";
            return 0;
        }
        measure<Delay::CachedSpan>(exe,"cache_span");
        measure<Delay::BootProbe>(exe,"boot_probe");
    } catch (const std::exception &e) {
        std::cerr<<"FAIL "<<e.what()<<'\n'; return 1;
    }
}
