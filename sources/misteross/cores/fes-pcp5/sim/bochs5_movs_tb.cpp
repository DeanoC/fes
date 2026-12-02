// Real-mode MOVS under the Pentium oracle and the FPGA's cached AT memory bus.
// Raise a real CPU INTR request after a destination element is visible on DDR.
#include "Vat_irq_probe.h"
#include "i386_oracle.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace fes_i386;
using Bytes=std::vector<uint8_t>;
constexpr uint32_t bios=0xf0000, handler=0x800, es_base=0x30000;
constexpr unsigned vector=8;

void check(bool ok,const char *why) { if (!ok) throw std::runtime_error(why); }
class Memory final : public Bus {
public:
    PageMemory ram{1<<20};
    unsigned acks=0;
    static uint32_t physical(uint32_t p) {
        if (p>=0xffff0000) return bios+(p&65535);
        check(p<(1<<20),"address outside guest"); return p;
    }
    uint8_t *page(uint32_t p,bool) override { return ram.data()+(physical(p)&~4095u); }
    void read(uint32_t p,unsigned n,uint8_t *v) override { std::copy_n(ram.data()+physical(p),n,v); }
    void write(uint32_t p,unsigned n,const uint8_t *v) override { std::copy_n(v,n,ram.data()+physical(p)); }
    uint32_t in(uint16_t,unsigned) override { throw std::runtime_error("unexpected IN"); }
    void out(uint16_t,unsigned,uint32_t) override { throw std::runtime_error("unexpected OUT"); }
    uint8_t interrupt_acknowledge() override { ++acks; return vector; }
};

struct Example {
    unsigned width=1, count=3, si=0x401d, di=0x703f;
    bool backwards=false;
    Bytes prefixes;
    unsigned fault=0, prior_elements=0, irq_after=0;
    bool repeated() const {
        return std::any_of(prefixes.begin(),prefixes.end(),[](uint8_t p) { return p==0xf2 || p==0xf3; });
    }
};

void mov32(Bytes &bytes,unsigned reg,uint32_t value) {
    bytes.insert(bytes.end(),{0x66,uint8_t(0xb8+reg)});
    for (unsigned i=0;i<4;++i) bytes.push_back(uint8_t(value>>(8*i)));
}

unsigned install(Memory &bus,const Example &x) {
    // Each page and segment has distinct data. Include writable guards around
    // the operands and a separate patterned part of CS for source overrides.
    uint32_t seed=0x7d8fc731;
    for (unsigned i=0;i<bus.ram.size();++i) {
        seed^=seed<<13; seed^=seed>>17; seed^=seed<<5; bus.ram[i]=uint8_t(seed);
    }
    Bytes program;
    for (auto [seg,sel] : {std::pair<unsigned,unsigned>{3,0x1000},{2,0x2000},{0,0x3000},{4,0x4000},{5,0x5000}}) {
        program.insert(program.end(),{0xb8,uint8_t(sel),uint8_t(sel>>8),0x8e,uint8_t(0xc0+(seg<<3))});
    }
    mov32(program,REG_ESP,0x5a7b8000);
    mov32(program,REG_ECX,0xb5370000|x.count);
    mov32(program,REG_ESI,0xccd10000|x.si);
    mov32(program,REG_EDI,0xdd210000|x.di);
    program.insert(program.end(),{0xb0,0,0x3c,1,x.backwards ? uint8_t(0xfd) : uint8_t(0xfc),0xfb,0x90});
    unsigned ip=program.size();
    program.insert(program.end(),x.prefixes.begin(),x.prefixes.end());
    program.push_back(x.width==1 ? 0xa4 : 0xa5); program.push_back(0xf4);
    std::copy(program.begin(),program.end(),bus.ram.data()+bios);
    Bytes reset={0xea,0,0,0,0xf0}, ivt={0,8,0,0};
    std::copy(reset.begin(),reset.end(),bus.ram.data()+0xffff0);
    std::copy(ivt.begin(),ivt.end(),bus.ram.data()+vector*4);
    bus.ram[handler]=0x43; bus.ram[handler+1]=0xcf; // INC BX; IRET
    return ip;
}

struct Machine {
    Vat_irq_probe cpu;
    Memory mem;
    std::array<uint32_t,4> response{};
    std::vector<uint32_t> written;
    unsigned now=0,reply=0,destination_bytes=0,held_acks=0;
    bool acked=false;
    explicit Machine(Memory &image) {
        std::copy_n(image.ram.data(),image.ram.size(),mem.ram.data());
        cpu.manual=1; cpu.manual_intr=0; cpu.manual_ack=0; cpu.irq0=0; cpu.hold=0; cpu.cpu_reset=0;
        cpu.reset=1; cpu.clk=0; cpu.eval(); cpu.clk=1; cpu.eval(); cpu.clk=0; cpu.reset=0; cpu.eval();
    }
    void tick(const Example &x) {
        check(++now<12000,"MOVS fixture timeout");
        cpu.clk=0; cpu.av_wait=now%9<5; cpu.av_rvalid=now==reply;
        for (unsigned i=0;i<4;++i) cpu.av_rdata[i]=response[i];
        // Keep INTA pending for multiple clocks before acknowledging once.
        cpu.manual_ack=cpu.inta_req && !acked && ++held_acks==5;
        cpu.eval();
        if (cpu.inta_req && cpu.manual_ack) { acked=true; cpu.manual_intr=0; }
        if (!cpu.av_wait && (cpu.av_read || cpu.av_write)) {
            uint32_t base=(cpu.av_address-0x3400000)<<4;
            check(base+16<=mem.ram.size(),"invalid physical bus address");
            // The zero-count cases select ES for both operands; the instruction
            // fetches are in CS and cannot account for a read of this window.
            if (!x.count && x.repeated())
                check(base<es_base || base>=es_base+65536,"zero-count REP touched operand memory");
            if (cpu.av_read) {
                check(now>=reply,"overlapping Avalon reads");
                reply=now+5; response.fill(0);
            }
            for (unsigned b=0;b<16;++b) {
                const unsigned a=base+b,shift=(b%4)*8;
                if (cpu.av_read) response[b/4]|=uint32_t(mem.ram[a])<<shift;
                else if (cpu.av_be & (1u<<b)) {
                    mem.ram[a]=cpu.av_wdata[b/4]>>shift;
                    written.push_back(a);
                    if (a>=es_base && a<es_base+65536) ++destination_bytes;
                }
            }
        }
        if (x.irq_after && !acked && destination_bytes==x.irq_after*x.width) cpu.manual_intr=1;
        cpu.clk=1; cpu.eval(); cpu.clk=0; cpu.eval();
    }
    void state(const State &s) {
        check(cpu.pc==s.seg[SEG_CS].base+s.eip && cpu.cs==s.seg[SEG_CS].selector &&
              cpu.eflags==s.eflags && cpu.cr0==s.cr0,"PC, CS, flags or CR0 differ");
        for (unsigned r=0;r<8;++r) {
            cpu.debug_reg=r; cpu.eval(); check(cpu.debug_data==s.gpr[r],"GPR differs from Bochs");
        }
    }
    void writes(const StepResult &step,size_t n,Memory &oracle_mem) {
        std::vector<uint32_t> bytes;
        for (size_t i=0;i<n;++i) {
            const auto &w=step.writes.at(i);
            for (unsigned j=0;j<w.length;++j) bytes.push_back(w.physical+j);
        }
        check(bytes==written,"MOVS write addresses or order differ");
        for (auto a:written) check(mem.ram[a]==oracle_mem.ram[a],"MOVS written data differs");
        written.clear();
    }
};

void run(Oracle &ref,Memory &memory,const Example &x) {
    const unsigned ip=install(memory,x);
    memory.acks=0;
    ref.reset(); ref.set_intr(false); ref.set_iteration_hook({}); ref.set_a20(true);
    auto initial=ref.get_state(); initial.gpr[REG_EDX]=0x543; ref.set_state(initial);
    ref.invalidate(0,1<<20); ref.invalidate(0xffff0000,65536);
    Machine m(memory);
    unsigned moves=0,returns=0;
    bool delivered=false;
    while (!m.cpu.stopped) {
        m.tick(x);
        if (x.irq_after && m.cpu.pc==handler && !delivered) {
            check(m.acked && !m.cpu.retire_count && ref.get_state().eip==ip,"IRQ entry advanced REP");
            ref.set_iteration_hook([&](unsigned iterations) { if (iterations==x.irq_after) ref.set_intr(true); });
            const auto step=ref.step();
            ref.set_iteration_hook({}); ref.set_intr(false);
            check(!step.retired && step.events.size()==1 && step.events[0].kind==EventKind::ExternalInterrupt &&
                  step.events[0].vector==vector && memory.acks==1,"independent Pentium missed REP interrupt");
            m.writes(step,step.writes.size(),memory); m.state(ref.get_state());
            check(m.mem.ram[0x27ffa]==(ip&255) && m.mem.ram[0x27ffb]==ip>>8 &&
                  m.destination_bytes==x.irq_after*x.width,"IRQ frame did not point at REP prefix");
            delivered=true;
        }
        if (m.cpu.retire_count) {
            check(m.cpu.retire_count==1,"dual retirement during real-mode MOVS");
            const auto before=ref.get_state(); const auto step=ref.step();
            check(step.retired && step.events.empty(),"unexpected event at RTL retirement");
            m.writes(step,step.writes.size(),memory); m.state(ref.get_state());
            if (before.seg[SEG_CS].selector==0xf000 && before.eip==ip) ++moves;
            if (before.seg[SEG_CS].selector==0 && before.eip==handler+1) {
                check(ref.get_state().eip==ip,"IRET skipped first prefix"); ++returns;
            }
        }
    }
    const auto before=ref.get_state();
    if (x.fault) {
        check(m.cpu.stop_reason==3 && !moves && before.eip==ip,"MOVS fault changed IP");
        const auto step=ref.step();
        check(!step.retired && !step.events.empty() && step.events.front().kind==EventKind::Exception &&
              step.events.front().vector==x.fault,"independent Pentium fault vector differs");
        m.writes(step,step.events.front().writes_before,memory);
        check(m.destination_bytes==x.prior_elements*x.width,"wrong completed element count on fault");
        // Bochs has delivered the fault. The scalar side exits at its prefix
        // before delivery, retaining all completed elements' SI, DI and CX.
        auto at_fault=before; const auto after=ref.get_state();
        for (unsigned r : {REG_ESI,REG_EDI,REG_ECX}) at_fault.gpr[r]=after.gpr[r];
        m.state(at_fault);
    } else {
        check(m.cpu.stop_reason==1 && memory.ram[bios+before.eip]==0xf4 && moves==1,
              "MOVS missed its completion sentinel");
        check(delivered==bool(x.irq_after) && returns==unsigned(delivered) &&
              m.acked==delivered,"REP restart or interrupt acknowledge count differs");
    }
}
} // namespace

int main() {
    try {
        Memory bus; auto ref=make_oracle(bus);
        unsigned forms=0,overlaps=0,zero=0,wrapping=0,faults=0,interrupts=0;
        auto test=[&](const Example &x,unsigned &counter) {
            try { run(*ref,bus,x); } catch (...) {
                std::fprintf(stderr,"MOVS width=%u DF=%u CX=%u SI=%04x DI=%04x vector=%u irq_after=%u prefixes",
                             x.width,x.backwards,x.count,x.si,x.di,x.fault,x.irq_after);
                for (auto b:x.prefixes) std::fprintf(stderr," %02x",b);
                std::fputc('\n',stderr); throw;
            }
            ++counter;
        };
        for (unsigned w : {1u,2u,4u}) for (bool df : {false,true}) {
            Example x; x.width=w; x.backwards=df;
            for (uint8_t rep : {0,0xf2,0xf3}) for (uint8_t seg : {0,0x26,0x2e,0x36,0x3e,0x64,0x65}) {
                x.prefixes.clear();
                if (seg) x.prefixes.push_back(seg);
                if (rep) x.prefixes.push_back(rep);
                if (w==4) x.prefixes.push_back(0x66);
                std::sort(x.prefixes.begin(),x.prefixes.end());
                do { test(x,forms); } while (std::next_permutation(x.prefixes.begin(),x.prefixes.end()));
            }
            // A plain MOVS still copies its operand when CX happens to be zero.
            x.prefixes=w==4 ? Bytes{0x66} : Bytes{}; x.count=0;
            test(x,forms);
            for (uint8_t rep : {0xf2,0xf3}) {
                x.prefixes={rep,0x26}; if (w==4) x.prefixes.push_back(0x66);
                x.count=4; x.si=0x4121; x.di=df ? x.si-1 : x.si+1;
                test(x,overlaps);
                x.count=0; x.si=0xffff; x.di=0xffff;
                test(x,zero);
                x.count=3; x.si=df ? 0 : 65536-w; x.di=df ? 2*w : 65536-2*w;
                test(x,wrapping);
                x.count=5; x.si=0x404d; x.di=0x702f;
                for (unsigned n : {1u,4u}) { x.irq_after=n; test(x,interrupts); }
                x.irq_after=0;
                if (w>1) for (unsigned prior : {0u,1u,2u}) for (unsigned source : {0u,1u,2u,3u}) {
                    x.count=4; x.prior_elements=prior; x.si=0x41f; x.di=0x6bf;
                    // Crossing FFFF faults immediately or after prior elements.
                    const unsigned bad=(0xffff+(df ? int(prior*w) : -int(prior*w)))&0xffff;
                    x.prefixes={rep,uint8_t(source>=2 ? 0x36 : 0x3e)};
                    if (w==4) x.prefixes.push_back(0x66);
                    if (source) x.si=bad;
                    if (!source || source==3) x.di=bad; // both invalid: SS source faults before ES destination
                    x.fault=source>=2 ? 12 : 13; test(x,faults); x.fault=0;
                }
            }
        }
        std::printf("{\"status\":\"pass\",\"forms\":%u,\"overlap\":%u,\"zero_count\":%u,\"index_wrap\":%u,"
                    "\"segment_faults\":%u,\"interrupt_restarts\":%u}\n",forms,overlaps,zero,wrapping,faults,interrupts);
    } catch (const std::exception &error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
