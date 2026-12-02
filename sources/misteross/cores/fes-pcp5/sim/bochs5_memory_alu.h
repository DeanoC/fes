// Real-mode memory destinations. Keep the program in writable RAM so an
// actual CS override is checked under the same memory controller as DS/SS.
struct AluOperation { unsigned ip,size,fn; };
struct AluCounts { unsigned stores=0,compares=0,faults=0,held=0; };

void memory_alu(Oracle &ref,Memory &bus,unsigned width,unsigned fn,uint8_t segment,unsigned fault_case,AluCounts &c) {
    const bool fault=fault_case!=0;
    Example setup; install(bus,setup); bus.acks=0; bus.ports.clear();
    Bytes code;
    for (auto [r,sel] : {std::pair<unsigned,unsigned>{3,0x1000},{2,0x2000},{0,0x3000},{4,0x4000},{5,0x6000}})
        code.insert(code.end(),{0xb8,uint8_t(sel),uint8_t(sel>>8),0x8e,uint8_t(0xc0+8*r)});
    mov32(code,REG_EBX,0xb3a4fc20); mov32(code,REG_EBP,fault ? 0xa753ffff : 0xa7536110);
    mov32(code,REG_ESI,fault ? 0xc2de0000 : 0xc2de623f); mov32(code,REG_EDI,0xd1116370);
    mov32(code,REG_ECX,0x009722e1); mov32(code,REG_EDX,0xcd817f63); mov32(code,REG_ESP,0xbeef7400);
    std::vector<AluOperation> operations;
    const uint32_t sign=1u<<(width*8-1), mask=sign+(sign-1);
    std::array<uint32_t,8> edge={0,1,15,16,sign-1,sign,mask-1,mask};
    auto emit=[&](unsigned v,unsigned n) { for (unsigned i=0;i<n;++i) code.push_back(v>>(8*i)); };
    auto operand=[&](unsigned opcode,unsigned mod,unsigned reg,unsigned rm) {
        if (width==4 && mod==1) code.push_back(0x66);
        if (segment) code.push_back(segment);
        if (width==4 && mod!=1) code.push_back(0x66);
        code.insert(code.end(),{uint8_t(opcode),uint8_t((mod<<6)|(reg<<3)|rm)});
        if (mod==0 && rm==6) emit(0x71ff,2);
        if (mod==1) code.push_back(0xe7);
        if (mod==2) emit(0xf123,2);
    };
    for (unsigned mod=0;mod<3;++mod) for (unsigned rm=0;rm<8;++rm) {
        for (unsigned cf=0;cf<2;++cf) for (unsigned form=0;form<(width==1 ? 2u : 3u);++form) {
            if (fault && (!operations.empty() || form!=(fault_case-1)/2 || cf!=(fault_case-1)%2)) continue;
            const unsigned n=(fn+mod+rm+cf+form)%8;
            if (!fault) {
                operand(width==1 ? 0xc6 : 0xc7,mod,0,rm);
                emit(edge[n],width);
            }
            code.insert(code.end(),{0xb0,0,0x3c,uint8_t(cf)});
            mov32(code,REG_EAX,0xb65c0000|(edge[7-n]&0xffff));
            operations.push_back({unsigned(code.size()),width,fn});
            const unsigned group=width==1 ? 0x80 : form==2 ? 0x83 : 0x81;
            const unsigned opcode=form ? group : (fn<<3)+(width!=1);
            operand(opcode,fault ? 0 : mod,form ? fn : (n+rm)%8,fault ? 2 : rm);
            if (form) emit(form==2 ? (n&1 ? 0x80 : 0xff) : edge[7-n],form==2 ? 1 : width);
        }
    }
    unsigned end=code.size(); code.push_back(0xf4);
    check(end<0x3000,"memory ALU test program overlaps its operands");
    std::copy(code.begin(),code.end(),bus.ram.data()+0x50000);
    bus.ram[0xffff4]=0x50;
    ref.reset(); ref.set_a20(true); ref.set_intr(false); ref.set_iteration_hook({});
    auto reset=ref.get_state(); reset.gpr[REG_EDX]=0x543; ref.set_state(reset);
    ref.invalidate(0,1<<20); ref.invalidate(0xffff0000,65536);
    Machine m(bus); uint32_t flags=UINT32_MAX;
    size_t index=0;
    while (!m.cpu.stopped) {
        bool marked=index<operations.size() && m.cpu.pc==0x50000+operations[index].ip;
        if (marked && m.cpu.av_write && m.cpu.av_wait) {
            m.state(ref.get_state(),flags); ++c.held;
        }
        m.tick(setup);
        if (!m.cpu.retire_count) continue;
        auto before=ref.get_state(); auto step=ref.step();
        check(step.retired && step.events.empty(),"memory arithmetic retired a fault");
        if (index<operations.size() && before.seg[SEG_CS].selector==0x5000 && before.eip==operations[index].ip) {
            check(!fault && m.written.size()==(fn==7 ? 0 : width),"memory ALU width or write qualification");
            if (fn==7) ++c.compares; else ++c.stores;
            flags=(fn==1 || fn==4 || fn==6) ? UINT32_MAX^16u : UINT32_MAX; // AF is undefined on logic operations
            ++index;
        } else if (bus.ram[Memory::physical(before.seg[SEG_CS].base+before.eip)]==0x3c) flags=UINT32_MAX;
        m.writes(step,step.writes.size(),bus); m.state(ref.get_state(),flags); m.reads.clear();
    }
    const auto before=ref.get_state(); m.state(before,flags);
    if (fault) {
        auto step=ref.step();
        check(m.cpu.stop_reason==3 && index==0 && m.cpu.pc==0x50000+operations.front().ip &&
              m.written.empty() && !step.retired && !step.events.empty() && step.events[0].kind==EventKind::Exception &&
              step.events[0].vector==(!segment || segment==0x36 ? 12 : 13) && !step.events[0].writes_before,
              "memory ALU source limit, flags or frame delivery differ");
        unsigned base=0x20000;
        if (segment==0x26) base=0x30000;
        if (segment==0x2e) base=0x50000;
        if (segment==0x3e) base=0x10000;
        if (segment==0x64) base=0x40000;
        if (segment==0x65) base=0x60000;
        check(std::none_of(m.reads.begin(),m.reads.end(),[&](uint32_t a) {
            return a==base+0xfff0 || a==base+0x10000;
        }),"cross-limit memory destination generated a data read");
        ++c.faults;
    } else check(m.cpu.stop_reason==1 && before.eip==end && operations.size()==index,"memory ALU missed terminal");
}

void stores_suite(Oracle &ref,Memory &bus) {
    AluCounts alu;
    unsigned stores=0,zero=0,wrap=0,faults=0,irq=0,protected_forms=0;
    for (unsigned w : {1u,2u,4u}) {
        for (unsigned fn=0;fn<8;++fn) for (uint8_t seg : {0,0x26,0x2e,0x36,0x3e,0x64,0x65}) {
            memory_alu(ref,bus,w,fn,seg,0,alu);
            if (w>1) for (unsigned f=1;f<=6;++f) memory_alu(ref,bus,w,fn,seg,f,alu);
        }
        for (bool df : {false,true}) {
            Example x; x.store=true; x.width=w; x.backwards=df;
            for (uint8_t rep : {0,0xf2,0xf3}) for (uint8_t seg : {0,0x26,0x2e,0x36,0x3e,0x64,0x65}) {
                x.prefixes.clear();
                if (rep) x.prefixes.push_back(rep);
                if (seg) x.prefixes.push_back(seg);
                if (w==4) x.prefixes.push_back(0x66);
                std::sort(x.prefixes.begin(),x.prefixes.end());
                do { run(ref,bus,x); ++stores; } while (std::next_permutation(x.prefixes.begin(),x.prefixes.end()));
            }
            for (uint8_t rep : {0xf2,0xf3}) {
                x.prefixes={rep,0x36}; if (w==4) x.prefixes.push_back(0x66);
                x.fault=0; x.irq_after=0; x.count=0; x.di=0xffff; run(ref,bus,x); ++zero;
                x.count=3; x.di=df ? 0 : 65536-w; run(ref,bus,x); ++wrap;
                x.count=5; x.di=0x712f;
                for (unsigned n : {1u,4u}) { x.irq_after=n; run(ref,bus,x); ++irq; }
                if (w>1) for (unsigned prior : {0u,1u,3u}) {
                    x.fault=13; x.irq_after=0; x.prior_elements=prior;
                    x.di=(0xffff+(df ? int(prior*w) : -int(prior*w)))&65535;
                    run(ref,bus,x); ++faults;
                    if (prior==3) { x.irq_after=1; run(ref,bus,x); ++faults; }
                }
            }
            if (w>1) {
                x.protected_store=true; x.irq_after=0; x.fault=0; x.count=3; x.di=0x812f;
                x.prefixes={0xf3}; if (w==4) x.prefixes.push_back(0x66);
                run(ref,bus,x); ++protected_forms;
                if (w==4) { std::reverse(x.prefixes.begin(),x.prefixes.end()); run(ref,bus,x); ++protected_forms; }
            }
        }
    }
    check(alu.held>0,"memory ALU never encountered a stalled write");
    std::printf("{\"status\":\"pass\",\"alu_memory_writes\":%u,\"read_only_compares\":%u,\"held_write_clocks\":%u,"
                "\"alu_limit_faults\":%u,\"stos_forms\":%u,\"zero_count\":%u,\"index_wrap\":%u,\"segment_faults\":%u,"
                "\"interrupt_restarts\":%u,\"protected_stos_regressions\":%u}\n",
                alu.stores,alu.compares,alu.held,alu.faults,stores,zero,wrap,faults,irq,protected_forms);
}
