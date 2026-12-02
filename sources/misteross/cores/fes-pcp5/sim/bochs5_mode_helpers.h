// Run through a 16-bit protected code segment like the CWSDPMI mode stub,
// using actual system instructions and architectural readback.
void mode_controls(Oracle &ref,Memory &bus) {
    HelperCase h;
    const unsigned gdt=0x4000,ldt=0x5100;
    auto descriptor=[&](unsigned address,uint32_t base,unsigned limit,unsigned ar) {
        Bytes words={uint8_t(limit),uint8_t(limit>>8),uint8_t(base),uint8_t(base>>8),
                     uint8_t(base>>16),uint8_t(ar),uint8_t((limit>>16)&15),uint8_t(base>>24)};
        h.initial_memory.push_back({address,words});
    };
    h.initial_memory.push_back({0x2000,{0x4f,0,0,0x40,0,0,0xff,7,0,0x60,0,0}});
    descriptor(gdt+0x18,bios,0xffff,0x9a);
    descriptor(gdt+0x20,0,0xffff,0x92);
    descriptor(gdt+0x38,bios,0xffff,0x9a);
    h.initial_memory.back().second[6]|=0x40; // default 32-bit protected code
    descriptor(gdt+0x40,0x10000,0x2ffff,0x92);
    descriptor(gdt+0x48,0x10000,0x10000,0x96);
    h.initial_memory.back().second[6]|=0x40; // 32-bit expand-down data
    descriptor(gdt+0x28,ldt,0xff,0x82);
    descriptor(gdt+0x30,0x6800,0xff,0x89);
    descriptor(ldt+8,0x12340,0xffff,0x92);
    h.code={0xb8,0,0,0x8e,0xd8,0x8e,0xd0,0xbc,0,0x70,
            0x0f,0x01,0x16,0,0x20,0x0f,0x01,0x1e,6,0x20,0x0f,0x20,0xc0,0x0c,1,0x0f,0x22,0xc0,
            0xea,0x00,0x02,0x18,0};
    h.transfer_at=0x200;
    auto &p=h.transfer;
    p={0xb8,0x20,0,0x8e,0xd8,0x8e,0xc0,0x8e,0xe0,0x8e,0xe8,0x8e,0xd0};
    for (unsigned reg:{2u,3u,4u}) {
        mov32(p,REG_EAX,reg==2 ? 0x1234beef : reg==3 ? 0x7d018 : 0x10);
        p.insert(p.end(),{0x0f,0x22,uint8_t(0xc0+reg*8),0x0f,0x20,uint8_t(0xc3+reg*8)});
    }
    p.insert(p.end(),{0xb8,0x28,0,0x0f,0x00,0xd0,0x0f,0x00,0xc1, // LLDT AX; SLDT CX
                      0xb8,0x30,0,0x0f,0x00,0xd8,0x0f,0x00,0xc9, // LTR AX; STR CX
                      0xb8,0x0c,0,0x8e,0xe0,0x8c,0xe2}); // MOV FS,AX through LDT; read selector

    // A real monitor program reads through three different segment bases, then
    // sets flags for near conditional jumps using both memory directions.
    h.initial_memory.push_back({bios+0x2740,{0xc4,0x7a,0x28,0x01}});
    h.initial_memory.push_back({0x12340+0x300,{0x37,0x59,0x45,0x23,0xf2,0x19,0x78,0xbb,0xfe,0xdc,0x12,0xe3}});
    h.initial_memory.push_back({0x300,{0x89,0xbc,0xe0,0xfa}});
    p.insert(p.end(),{0x2e,0x8b,0x26,0x40,0x27, // MOV SP, CS:[2740]
                      0x2e,0x3b,0x26,0x40,0x27,0x0f,0x85,2,0,0x43,0x43,
                      0x2e,0x84,0x26,0x40,0x27,0x0f,0x84,2,0,0x43,0x43});
    mov32(p,REG_ESI,0x300);
    p.insert(p.end(),{0x66,0x64,0x67,0x8b,0x06, // MOV EAX, FS:[ESI]
                      0x66,0x64,0x67,0x8b,0x46,8,
                      0x64,0x67,0x8b,0x46,4,
                      0x67,0x65,0x8a,0x36, // MOV DH, GS:[ESI]
                      0x64,0x67,0xf7,0x06,0x00,0x80,
                      0x67,0x66,0x64,0x81,0x7e,4,0xf2,0x19,0x78,0xbb});
    mov32(p,REG_EBX,0x100);
    mov32(p,REG_EDI,0x81);
    // 0x100 + 0x81*4 - 4 = 0x300. Exercise an ordinary SIB and
    // a base-less SIB with displacement, each on its own segment.
    p.insert(p.end(),{0x64,0x67,0x8b,0x44,0xbb,0xfc,
                      0x65,0x67,0x88,0x34,0xbd,0x10,0x01,0,0,
                      0x64,0x67,0x66,0xa1,0,3,0,0,
                      0x67,0x65,0x66,0xa3,0x14,3,0,0});
    // Check a 32-bit code descriptor using the Quake opcode forms with
    // independent FS and GS. The bounded data/stack descriptors keep the
    // scalar CPU selected through this round trip.
    unsigned code32_at=h.transfer_at+p.size()+5;
    p.insert(p.end(),{0xea,uint8_t(code32_at),uint8_t(code32_at>>8),0x38,0,
                      0x64,0x8b,0x35,0,3,0,0,0x64,0xa1,4,3,0,0,
                      0x65,0x66,0x8b,0x0d,0,3,0,0,0x64,0x8a,0x15,1,3,0,0,
                      0x64,0x67,0x8b,0x36,0,3});
    h.initial_memory.push_back({0x20004,{0x42,0x73,0x54,0x81}});
    p.insert(p.end(),{0xb8,0x40,0,0,0,0x8e,0xe8,0x65,0xa1,4,0,1,0,
                      0xb8,0x48,0,0,0,0x8e,0xe8,0x65,0xa1,4,0,1,0,
                      0xbe,0,3,0,0,0x66,0x81,0x26,0xfa,0xff}); // Quake CRT AND WORD [ESI],FFFA
    unsigned code16_at=h.transfer_at+p.size()+7;
    p.insert(p.end(),{0xea,uint8_t(code16_at),uint8_t(code16_at>>8),0,0,0x18,0});
    const auto fault_start=h;
    p.insert(p.end(),{0x0f,0x20,0xc0,0x24,0xfe,0x0f,0x22,0xc0}); // return to real addressing
    unsigned resume=h.transfer_at+p.size()+5;
    p.insert(p.end(),{0xea,uint8_t(resume),uint8_t(resume>>8),0,0xf0,0x43});
    h.stop=h.transfer_at+p.size(); run_helper(ref,bus,h);
    // The reference reports #GP or #SS before any effective data read/write.
    auto fault=[&](Bytes setup, Bytes instruction,unsigned vector) {
        auto bad=fault_start;
        bad.transfer.insert(bad.transfer.end(),setup.begin(),setup.end());
        bad.stop=bad.transfer_at+bad.transfer.size();
        bad.transfer.insert(bad.transfer.end(),instruction.begin(),instruction.end());
        bad.fault=vector; bad.forbid_stack_reads=false;
        run_helper(ref,bus,bad);
    };
    fault({}, {0x2e,0x89,0x26,0x40,0x27},13); // writing the CS cache
    fault({}, {0x64,0x66,0xa1,0xfd,0xff},13); // valid first byte, dword crosses limit
    fault({0xb8,0,0,0x8e,0xe8}, {0x65,0xa0,0,3},13); // null GS
    fault({0x66,0xbd,0xff,0xff,0,0}, {0x67,0x8b,0x45,0},12); // SS chosen by EBP
    fault({}, {0x65,0x67,0xa0,0,0,1,0},13); // expand-down lower bound is exclusive
    fault({}, {0x65,0x66,0x67,0xa1,0xff,0xff,0xff,0xff},13); // end would wrap a 32-bit segment
    fault({0x39,0xc0}, {0x66,0x0f,0x84,0,0,0x10,0},13); // ZF is set by the last CMP
    auto monitor=fault_start;
    monitor.initial_memory.push_back({bios+0x2740,{0x86,0x6a,0x20,0}});
    monitor.initial_memory.push_back({0x3d50,{0x0c,0}});
    auto &m=monitor.transfer;
    m.insert(m.end(),{0x1e,0xe8,2,0,0xcc,0xcc, // PUSH DS; CALL handler
                      0x6a,0x20,0x1f, // PUSH immediate; POP DS
                      0x8f,0x06,0x42,0x3c, // POP return IP into memory
                      0x81,0x2e,0x42,0x3c,0xe4,0x34,
                      0xc1,0x2e,0x42,0x3c,2,0x1f,
                      0xbb,0,0x3d,0x8e,0x67,0x50,0x8c,0xe2, // MOV FS,[BX+50]; MOV DX,FS
                      0x2e,0x0f,0xb2,0x26,0x40,0x27, // LSS SP,CS:[2740]
                      0x64,0xa1,0,3});
    monitor.flags_mask &= ~(1u<<11|1u<<4); // SHR count 2 leaves OF and AF undefined
    monitor.stop=monitor.transfer_at+m.size(); run_helper(ref,bus,monitor);
    fault({0x6a,0x50}, {0x1f},13); // invalid POP selector preserves architectural SP
    fault({}, {0x8e,0x26,0,3},13); // descriptor rejected after reading selector from DS
    fault({}, {0x0f,0xb2,0x26,0,3},13); // LSS cannot change its GPR if the descriptor fails
    fault({0xbc,1,0}, {0x1e},12); // PUSH DS spans the end of SS
    fault({0xbc,1,0}, {0x6a,0x30},12);
    // CWSDPR0 restores its real IVT through a CS-relative pseudo-descriptor.
    // Prove the selected table by entering and returning from its own handler.
    for (unsigned seg=0;seg<6;++seg) {
        HelperCase ivt;
        const unsigned segno[]={0x1200,0xf000,0x1400,0x1600,0x1800,0x1a00};
        const uint8_t prefix[]={0x26,0x2e,0x36,0x3e,0x64,0x65};
        for (unsigned s=0;s<6;++s) if (s!=1) {
            ivt.code.insert(ivt.code.end(),{0xb8,uint8_t(segno[s]),uint8_t(segno[s]>>8),
                                              0x8e,uint8_t(0xc0+s*8)});
        }
        ivt.code.insert(ivt.code.end(),{0xbc,0,0x70,prefix[seg],0x0f,0x01,0x1e,0x44,0x27});
        ivt.software_int_ip=ivt.code.size(); ivt.software_vector=0x32;
        ivt.code.insert(ivt.code.end(),{0xcd,0x32,0x43});
        ivt.transfer_at=0x580; ivt.transfer={0x41,0xcf};
        ivt.initial_memory.push_back({(segno[seg]<<4)+0x2744,{0xff,3,0,0x50,0,0}});
        ivt.initial_memory.push_back({0x5000+0x32*4,{0x80,5,0,0xf0}});
        ivt.stop=ivt.code.size();
        run_helper(ref,bus,ivt);
    }
    std::puts("{\"status\":\"pass\",\"protected_16bit_mode_roundtrip\":true,\"protected_32bit_operand_roundtrip\":true,\"segment_and_branch_faults\":7,\"monitor_stack_sequence\":true,\"monitor_stack_faults\":5,\"real_idt_segment_transfers\":6}");
}
