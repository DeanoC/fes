// Host diagnostic for feeding captured, opaque TA packets into the RTL tile.
#include "Vfes_holly_opaque.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using Packet = std::array<uint32_t, 8>;

struct Vertex {
    int16_t x, y;
    uint32_t depth;
    uint16_t color;
};

double scaled(uint32_t bits, double scale) {
    return std::trunc(double(std::bit_cast<float>(bits)) * scale);
}

Vertex decode_vertex(const Packet& words, int tile_x, int tile_y) {
    const double x = scaled(words[1], 16) - 16.0 * tile_x;
    const double y = scaled(words[2], 16) - 16.0 * tile_y;
    const double depth = scaled(words[3], 65536);
    if (!(x >= -32768 && x <= 32767 && y >= -32768 && y <= 32767 &&
          depth >= 0 && depth <= 0xffffff))
        throw std::runtime_error("vertex outside fixed-point range");
    const uint32_t argb = words[6];
    const auto rgb565 = static_cast<uint16_t>(((argb >> 8) & 0xf800) |
                                             ((argb >> 5) & 0x07e0) |
                                             ((argb >> 3) & 0x001f));
    return {static_cast<int16_t>(x), static_cast<int16_t>(y),
            static_cast<uint32_t>(depth), rgb565};
}

void tick(Vfes_holly_opaque& tile) {
    tile.clk = 1;
    tile.eval();
    tile.clk = 0;
    tile.eval();
}

void command(Vfes_holly_opaque& tile, unsigned op) {
    for (unsigned wait = 0; !tile.cmd_ready; ++wait) {
        if (wait == 8192)
            throw std::runtime_error("tile command timed out");
        tick(tile);
    }
    tile.cmd_op = op;
    tile.cmd_valid = 1;
    tick(tile);
    tile.cmd_valid = 0;
}

void triangle(Vfes_holly_opaque& tile, const std::array<Vertex, 3>& vertices) {
    tile.tri_x = 0;
    tile.tri_y = 0;
    for (unsigned i = 0; i < vertices.size(); ++i) {
        if (vertices[i].color != vertices[0].color)
            throw std::runtime_error("triangle has nonuniform vertex color");
        tile.tri_x |= uint64_t(uint16_t(vertices[i].x)) << (16 * i);
        tile.tri_y |= uint64_t(uint16_t(vertices[i].y)) << (16 * i);
    }
    tile.tri_depth[0] = vertices[0].depth | (vertices[1].depth << 24);
    tile.tri_depth[1] = (vertices[1].depth >> 8) | (vertices[2].depth << 16);
    tile.tri_depth[2] = vertices[2].depth >> 16;
    tile.cmd_color = vertices[0].color;
    command(tile, 1);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 1 && argc != 3) {
        std::cerr << "Usage: ta_tile_replay [tile-origin-x tile-origin-y] < packets.hex\n";
        return 1;
    }
    unsigned packet_number = 0;
    try {
        const int tile_x = argc == 3 ? std::stoi(argv[1]) : 0;
        const int tile_y = argc == 3 ? std::stoi(argv[2]) : 0;
        Vfes_holly_opaque tile;
        tile.clk = 0;
        tile.reset = 1;
        tile.cmd_valid = 0;
        tile.pixel_ready = 0;
        tile.eval();
        tick(tile);
        tile.reset = 0;
        tile.eval();
        tile.clear_depth = 0;
        tile.cmd_color = 0;
        command(tile, 0);

        bool header = false, supported = false;
        unsigned strip_length = 0;
        unsigned drawn = 0;
        std::array<Vertex, 3> vertices{};
        Packet words{};
        std::cin >> std::hex;
        while (std::cin >> words[0]) {
            for (unsigned i = 1; i < words.size(); ++i)
                if (!(std::cin >> words[i]))
                    throw std::runtime_error("incomplete eight-word TA packet");
            switch (words[0] >> 29) {
            case 0: // End of list.
                if (strip_length != 0)
                    throw std::runtime_error("unterminated strip");
                header = false;
                break;
            case 4: // Opaque, flat, untextured, packed-color polygon header.
                if (strip_length != 0)
                    throw std::runtime_error("header inside a strip");
                // Firmware can submit a dummy header and end a list without vertices.
                supported = (words[0] & 0x078300ffu) == 0 &&
                            (words[1] & 0xfc000000u) == 0x80000000u &&
                            (words[2] & 0xfff00000u) == 0x20800000u;
                header = true;
                break;
            case 7: { // Non-textured packed-color vertex, type 0.
                if (!header)
                    throw std::runtime_error("vertex outside a polygon");
                if (!supported)
                    throw std::runtime_error("vertex uses an unsupported polygon header");
                const Vertex vertex = decode_vertex(words, tile_x, tile_y);
                const bool emitted = strip_length == 2;
                if (emitted) {
                    vertices[2] = vertex;
                    triangle(tile, vertices);
                    ++drawn;
                    vertices[0] = vertices[1];
                    vertices[1] = vertex;
                } else {
                    vertices[strip_length++] = vertex;
                }
                if (words[0] & 0x10000000u) {
                    if (!emitted)
                        throw std::runtime_error("strip ended before its third vertex");
                    strip_length = 0;
                }
                break;
            }
            default:
                throw std::runtime_error("unsupported parameter type");
            }
            ++packet_number;
        }
        if (!std::cin.eof() || strip_length != 0 || drawn == 0)
            throw std::runtime_error("no complete triangle stream");

        std::cout << std::hex << std::setfill('0');
        for (unsigned y = 0; y < 32; ++y) {
            for (unsigned x = 0; x < 32; ++x) {
                tile.cmd_x = x;
                tile.cmd_y = y;
                command(tile, 2);
                if (!tile.pixel_valid)
                    throw std::runtime_error("tile read failed");
                std::cout << std::setw(4) << tile.pixel_color << (x == 31 ? '\n' : ' ');
                tile.pixel_ready = 1;
                tick(tile);
                tile.pixel_ready = 0;
            }
        }
        std::cerr << "Replayed " << packet_number << " packets and " << drawn << " triangles\n";
    } catch (const std::exception& error) {
        std::cerr << "TA packet " << packet_number << ": " << error.what() << '\n';
        return 2;
    }
}
