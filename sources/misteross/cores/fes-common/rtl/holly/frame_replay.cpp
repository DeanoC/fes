// Feed captured bus words to the RTL ingress without decoding TA parameters.
#include "Vfes_holly_frame.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
constexpr unsigned width = 640, height = 480;

void tick(Vfes_holly_frame& renderer) {
    renderer.clk = 1;
    renderer.eval();
    renderer.clk = 0;
    renderer.eval();
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: frame_replay frame.rgb565 < packets.hex\n";
        return 1;
    }

    try {
        Vfes_holly_frame renderer;
        renderer.clk = 0;
        renderer.reset = 1;
        renderer.list_init = 0;
        renderer.start = 0;
        renderer.ta_valid = 0;
        renderer.frame_ready = 0;
        renderer.eval();
        tick(renderer);
        renderer.reset = 0;
        renderer.eval();

        unsigned words = 0;
        std::cin >> std::hex;
        for (uint32_t data; std::cin >> data; ++words) {
            for (unsigned wait = 0; !renderer.ta_ready; ++wait) {
                if (wait == 128 || renderer.fault)
                    throw std::runtime_error("TA input stopped");
                tick(renderer);
            }
            renderer.ta_valid = 1;
            renderer.ta_data = data;
            renderer.ta_last = words % 8 == 7;
            tick(renderer);
            renderer.ta_valid = 0;
        }
        if (!std::cin.eof() || words % 8 || !words)
            throw std::runtime_error("Expected complete eight-word TA packets");
        renderer.start = 1;
        tick(renderer);
        renderer.start = 0;

        std::vector<uint16_t> frame(width * height);
        std::vector<bool> seen(frame.size(), false);
        unsigned received = 0, elapsed = 0;
        for (; !renderer.frame_done; ++elapsed) {
            if (renderer.fault || elapsed == 10000000)
                throw std::runtime_error("RTL renderer fault or frame timeout");
            renderer.frame_ready = elapsed % 7 != 0;
            if (renderer.frame_valid && renderer.frame_ready) {
                const unsigned x = renderer.frame_x, y = renderer.frame_y;
                if (x >= width || y >= height || seen[y * width + x])
                    throw std::runtime_error("Unexpected or repeated pixel coordinate");
                seen[y * width + x] = true;
                frame[y * width + x] = renderer.frame_color;
                ++received;
            }
            tick(renderer);
        }
        if (received != frame.size())
            throw std::runtime_error("Incomplete frame");

        std::ofstream output(argv[1], std::ios::binary);
        for (const auto pixel : frame) {
            output.put(static_cast<char>(pixel));
            output.put(static_cast<char>(pixel >> 8));
        }
        if (!output)
            throw std::runtime_error("Could not write frame");

        std::cout << "Rendered " << renderer.primitive_count << " triangles from " << words / 8
                  << " packets, " << received << " pixels in " << elapsed << " cycles\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
