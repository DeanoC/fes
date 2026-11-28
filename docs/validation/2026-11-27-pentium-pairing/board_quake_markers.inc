            // CL_GetDemoMessage in the pinned DOS executable. Observe its timedemo
            // frame gate and successful fread. Both arms run unmodified guest bytes.
            if (!cpu.trace_exception && i486 && (cpu.arch_cr0 >> 31)) {
                static const uint8_t gate[] = {0x89, 0x15, 0x8c, 0xc9, 0x06, 0x00};
                static const uint8_t success[] = {0xb8, 1, 0, 0, 0};
                static unsigned messages = 0;
                if (cpu.arch_eip == 0x3ab3 && !std::memcmp(ib, gate, sizeof gate)) {
                    std::printf("DEMO-FRAME %u %u %llu\n", messages, cpu.arch_gpr[2],
                                (unsigned long long)m.cycles);
                    pc386::write_ppm("frames/boundary-" + std::to_string(messages) + ".ppm", m.captured());
                }
                if (cpu.arch_eip == 0x3ba7 && !std::memcmp(ib, success, sizeof success)) {
                    auto word = [&](uint32_t offset) {
                        uint8_t bytes[15];
                        read_instruction(next_cr0, next_cr3, cpu.arch_base[fes_i386::SEG_DS] + offset,
                                         a20m, bytes);
                        uint32_t value;
                        std::memcpy(&value, bytes, sizeof value);
                        return value;
                    };
                    const unsigned size = word(0xaf410), buffer = word(0xaf408);
                    if (size > 8000) throw std::runtime_error("invalid demo message length");
                    std::ofstream packet("frames/message-" + std::to_string(++messages) + ".bin",
                                         std::ios::binary);
                    for (unsigned at = 0; at < size; at += 4) {
                        uint32_t value = word(buffer + at);
                        packet.write(reinterpret_cast<const char*>(&value), std::min(4u, size - at));
                    }
                    if (!packet) throw std::runtime_error("cannot retain demo message");
                }
            }
