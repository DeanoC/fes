// Step the stock pre-MMX Pentium reference once for EACH reported retire PC,
// including U inside a pair. Check all architectural registers at each group
// boundary, the defined EFLAGS and the bytes written through the memory port.
#include "uv_sim.h"
#include "i386_oracle.h"

namespace {
using namespace fes_i386;
constexpr uint32_t data_start = 0x30000;

class BusModel final : public Bus {
public:
    PageMemory ram{256 * 1024};
    uint8_t *page(uint32_t address, bool) override {
        return address < ram.size() ? ram.data() + (address & ~4095u) : nullptr;
    }
    void read(uint32_t address, unsigned n, uint8_t *data) override {
        check(uint64_t(address)+n<=ram.size(), "unmapped oracle read");
        std::copy_n(ram.data()+address,n,data);
    }
    void write(uint32_t address, unsigned n, const uint8_t *data) override {
        check(uint64_t(address)+n<=ram.size(), "unmapped oracle write");
        std::copy_n(data,n,ram.data()+address);
    }
    uint32_t in(uint16_t, unsigned) override { throw std::runtime_error("unexpected I/O"); }
    void out(uint16_t, unsigned, uint32_t) override { throw std::runtime_error("unexpected I/O"); }
    uint8_t interrupt_acknowledge() override { throw std::runtime_error("unexpected interrupt"); }
};

State flat() {
    State state;
    state.cr0 = 0x11;
    for (auto &segment : state.seg)
        segment = {16, 0, 0xffffffff, 0xc093, true};
    state.seg[SEG_CS] = {8,0,0xffffffff,0xc09b,true};
    return state;
}

void prepare(Oracle &ref, BusModel &bus, const Bytes &code) {
    std::memset(bus.ram.data(), 0, bus.ram.size());
    std::copy(code.begin(),code.end(),bus.ram.data());
    ref.reset();
    ref.set_a20(true);
    ref.set_state(flat());
    ref.invalidate(0,bus.ram.size());
}

// CPUID calibration is executed by the independent oracle before it is used.
void calibrate(Oracle &ref, BusModel &bus) {
    prepare(ref,bus,{0xb8,1,0,0,0,0x0f,0xa2});
    check(ref.step().retired && ref.step().retired, "reference CPUID");
    const State s=ref.get_state();
    check(ref.name()=="bochs-level5-pentium" && ((s.gpr[REG_EAX]>>8)&15)==5 &&
          !(s.gpr[REG_EDX] & (1u<<23)), "reference CPUID family/MMX identity");
}

Bytes program() {
    Bytes code;
    std::mt19937 engine(0x50353130);
    auto rng = [&]() { return uint32_t(engine()); };
    for (unsigned i=0;i<4000;++i) {
        const unsigned src=rng()%8, dst=rng()%8, group=rng()%8;
        const uint32_t address=data_start + rng()%120;
        auto emit=[&](std::initializer_list<unsigned> bytes) {
            for (unsigned b : bytes) code.push_back(uint8_t(b));
        };
        switch (rng()%13) {
        case 0: emit({0xb8+dst}); append32(code,rng()); break;
        case 1: emit({0xb0+dst,rng()%256}); break;
        case 2: emit({1+(group<<3),0xc0|(src<<3)|dst}); break;
        case 3: emit({0x83,0xc0|(group<<3)|dst,rng()%256}); break;
        case 4: emit({0x89,0xc0|(src<<3)|dst}); break;
        case 5: emit({0x88,0xc0|(src<<3)|dst}); break;
        case 6: emit({0x40+(rng()%16)}); break;
        case 7: emit({0x8a,0x05|(dst<<3)}); append32(code,address); break;
        case 8: emit({0x89,0x05|(src<<3)}); append32(code,address); break;
        case 9: emit({3+(group<<3),0x05|(dst<<3)}); append32(code,address); break;
        case 10: emit({0xc1,0xc0|(std::array<unsigned,3>{4,5,7}[group%3]<<3)|dst,rng()%39}); break;
        case 11:
            // Branch skips a one-byte INC. Future instruction bytes remain valid
            // in both directions and the flagged dependency can issue as U/V.
            emit({0x39,0xc0|(src<<3)|dst,0x70+(rng()%16),1,0x40+src});
            break;
        default: emit({0x85,0xc0|(src<<3)|dst}); break;
        }
    }
    code.push_back(0xf4);
    return code;
}

struct Counts { unsigned steps=0, pairs=0; };

// Logical x86 instructions leave AF undefined. Shift OF is undefined for
// nonunit counts. A zero shift retains the prior mask, as do MOV and branches.
uint32_t next_flags_mask(const Bytes &code, uint32_t ip, uint32_t mask) {
    const unsigned op=code.at(ip);
    if (op==0xc1) {
        const unsigned count=code.at(ip+2)&31;
        if (count==0) return mask;
        return count==1 ? 0x8c7 : 0xc7;
    }
    if (op==0x83 || op==0x85 || op==0x39 || (op<0x40 && ((op&7)==1 || (op&7)==3))) {
        unsigned group=op==0x83 ? ((code.at(ip+1)>>3)&7) : ((op>>3)&7);
        return op==0x85 || group==1 || group==4 || group==6 ? 0x8c7 : 0x8d7;
    }
    if (op>=0x40 && op<=0x4f) return (mask & 1) | 0x8d6;
    return mask;
}

Counts with_model(Oracle &ref, BusModel &bus, const Bytes &code, bool pair) {
    prepare(ref,bus,code);
    Machine m(code,pair);
    for (unsigned i=0;i<128;++i)
        bus.ram[data_start+i]=m.mem[data_start+i]=uint8_t(i*37);
    uint32_t mask=0x8d7;
    Counts counts;
    while (m.cpu.pc!=code.size()-1) {
        check(counts.steps<20000, "execution failed to reach sentinel");
        m.step();
        check(m.cpu.retire_count>0 && m.cpu.retire_count<=(pair?2:1), "unexpected retirement count");
        for (unsigned idx=0;idx<m.cpu.retire_count;++idx) {
            const uint32_t ip=idx?m.cpu.retire_pc1:m.cpu.retire_pc0;
            const StepResult step=ref.step();
            if (!step.retired || step.eip_before!=ip || !step.events.empty()) {
                std::fprintf(stderr,"reference at %x vs rtl %x opcode %02x events %zu\n",
                             step.eip_before,ip,code.at(ip),step.events.size());
                throw std::runtime_error("retirement diverged");
            }
            mask=next_flags_mask(code,ip,mask);
            ++counts.steps;
        }
        if (m.cpu.retire_count==2) ++counts.pairs;
        const State expected=ref.get_state();
        if (expected.eip!=m.cpu.pc || ((expected.eflags^m.cpu.eflags)&mask)) {
            std::fprintf(stderr,"group %u: PC %x/%x flags %x/%x mask %x\n",
                         counts.steps,expected.eip,m.cpu.pc,expected.eflags,m.cpu.eflags,mask);
            throw std::runtime_error("defined EFLAGS or EIP diverged");
        }
        for (unsigned reg=0;reg<8;++reg)
            check(m.reg(reg)==expected.gpr[reg],"GPR differs from level-5 Bochs");
        check(std::memcmp(bus.ram.data()+data_start,m.mem.data()+data_start,128)==0,
              "written bytes differ from level-5 Bochs");
    }
    check(pair ? counts.pairs>500 : !counts.pairs, "expected issue pattern missing");
    return counts;
}
void paired_fault(Oracle &ref, BusModel &bus, bool second) {
    Bytes code{0xbc,0x00,0x00,0x02,0x00};  // MOV ESP,20000h
    if (second) code.push_back(0x41);      // INC ECX in U
    code.insert(code.end(), {0xa3,0x00,0x10,0,0}); // MOV [1000h],EAX
    if (!second) code.push_back(0x41);     // INC ECX in V
    code.push_back(0xf4);
    prepare(ref,bus,code);
    State state=flat();
    state.seg[SEG_DS] = {16,0,0x400,0x4093,true};
    state.gdtr = {0x5000,23};
    state.idtr = {0x6000,0x7ff};
    const uint8_t descriptors[] = {0xff,0xff,0,0,0,0x9b,0xcf,0,
                                   0xff,0xff,0,0,0,0x93,0xcf,0};
    std::copy_n(descriptors,16,bus.ram.data()+0x5008);
    const uint8_t handler[] = {0x00,0x80,8,0,0,0x8e,0x02,0}; // selector 8, offset 28000h
    std::copy_n(handler,8,bus.ram.data()+0x6000+13*8);
    ref.set_state(state);
    Machine m(code);
    m.step(5);
    check(ref.step().retired && m.cpu.pc==5,"stack initialized before protected-mode fault");
    m.step(16,true,true);
    if (second) {
        const auto first=ref.step();
        check(first.retired && first.eip_before==5 && m.cpu.retire_pc0==5, "precise older U retirement");
    }
    const auto fault=ref.step();
    check(!fault.retired && fault.events.size()==1 && fault.events[0].vector==13 &&
          fault.events[0].error_code==0 && m.cpu.stopped && m.cpu.stop_reason==2 &&
          fault.eip_before==m.cpu.pc && m.cpu.retire_count==unsigned(second), "fault at precise retirement boundary");
    const auto after=ref.get_state();
    uint32_t restart=0;
    std::memcpy(&restart,bus.ram.data()+after.gpr[REG_ESP]+4,4);
    check(after.eip==0x28000 && restart==m.cpu.pc && after.gpr[REG_ECX]==m.reg(1) &&
          m.writes==0 && fault.writes.size()==4, "protected-mode exception frame and skipped younger effects");
}
} // namespace

int main() {
    try {
        BusModel bus;
        std::unique_ptr<Oracle> oracle=make_oracle(bus);
        calibrate(*oracle,bus);
        paired_fault(*oracle,bus,false);
        paired_fault(*oracle,bus,true);
        const Bytes code=program();
        const Counts single=with_model(*oracle,bus,code,false);
        const Counts dual=with_model(*oracle,bus,code,true);
        check(single.steps==dual.steps,"controls retired different paths");
        std::printf("{\"status\":\"pass\",\"scalar_retirements\":%u,\"paired_retirements\":%u,"
                    "\"double_issue_groups\":%u,\"precise_fault_positions\":2}\n",single.steps,dual.steps,dual.pairs);
    } catch(const std::exception &error) {
        std::fprintf(stderr,"FAIL: %s\n",error.what());
        return 1;
    }
}
