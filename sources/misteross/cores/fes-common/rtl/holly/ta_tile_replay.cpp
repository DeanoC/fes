// Host diagnostic for feeding captured, opaque TA packets into the RTL tile.
#include "Vfes_holly_opaque.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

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

unsigned float_color(uint32_t bits) {
    const float value = std::bit_cast<float>(bits);
    if (bits >> 31)
        return 0;
    if (!(value < 1.0f))
        return 255;
    return static_cast<unsigned>(std::max(0, static_cast<int>(value * 256) - 1));
}

Vertex decode_vertex(const Packet& words, int tile_x, int tile_y, bool float_colors) {
    const double x = scaled(words[1], 16) - 16.0 * tile_x;
    const double y = scaled(words[2], 16) - 16.0 * tile_y;
    const double depth = scaled(words[3], 65536);
    if (!(x >= -32768 && x <= 32767 && y >= -32768 && y <= 32767 &&
          depth >= 0 && depth <= 0xffffff))
        throw std::runtime_error("vertex outside fixed-point range");
    const uint32_t argb = words[6];
    const unsigned rgb565 = float_colors ?
        ((float_color(words[5]) >> 3) << 11) | ((float_color(words[6]) >> 2) << 5) |
        (float_color(words[7]) >> 3) :
        ((argb >> 8) & 0xf800) | ((argb >> 5) & 0x07e0) | ((argb >> 3) & 0x001f);
    return {static_cast<int16_t>(x), static_cast<int16_t>(y),
            static_cast<uint32_t>(depth), static_cast<uint16_t>(rgb565)};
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

bool touches_tile(const Vertex& a, const Vertex& b, const Vertex& c) {
    return std::min({a.x, b.x, c.x}) <= 31 * 16 + 8 && std::max({a.x, b.x, c.x}) >= 8 &&
           std::min({a.y, b.y, c.y}) <= 31 * 16 + 8 && std::max({a.y, b.y, c.y}) >= 8;
}

bool too_small(const Vertex& a, const Vertex& b, const Vertex& c, double area_limit) {
    const int64_t area = int64_t(b.x - a.x) * (c.y - a.y) - int64_t(b.y - a.y) * (c.x - a.x);
    return std::abs(area) <= 256 * area_limit;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 1 && argc != 3 && argc != 4) {
        std::cerr << "Usage: ta_tile_replay [tile-origin-x tile-origin-y [cull-size]] < packets.hex\n";
        return 1;
    }
    unsigned packet_number = 0;
    try {
        const int tile_x = argc >= 3 ? std::stoi(argv[1]) : 0;
        const int tile_y = argc >= 3 ? std::stoi(argv[2]) : 0;
        const double cull_size = argc == 4 ? std::abs(std::stod(argv[3])) : 0;
        if (!std::isfinite(cull_size))
            throw std::runtime_error("nonfinite cull size");
        Vfes_holly_opaque tile;
        tile.texture_invalidate = 0;
        tile.texture_write = 0;
        tile.texture_write_word = 0;
        tile.clk = 0;
        tile.reset = 1;
        tile.cmd_valid = 0;
        tile.cmd_depth_equal = 0;
        tile.pixel_ready = 0;
        tile.eval();
        tick(tile);
        tile.reset = 0;
        tile.eval();
        tile.clear_depth = 0;
        tile.cmd_color = 0;
        command(tile, 0);

        bool header = false, supported = false;
        bool float_colors = false, cull_small = false;
        size_t max_strip_vertices = 3;
        unsigned triangles = 0, drawn = 0;
        std::vector<Vertex> strip;
        Packet words{};
        std::cin >> std::hex;
        while (std::cin >> words[0]) {
            for (unsigned i = 1; i < words.size(); ++i)
                if (!(std::cin >> words[i]))
                    throw std::runtime_error("incomplete eight-word TA packet");
            switch (words[0] >> 29) {
            case 0: // End of list.
                if (!strip.empty())
                    throw std::runtime_error("unterminated strip");
                header = false;
                break;
            case 4: { // Opaque, flat, untextured polygon header.
                if (!strip.empty())
                    throw std::runtime_error("header inside a strip");
                // Firmware can submit a dummy header and end a list without vertices.
                const unsigned depth_mode = words[1] >> 29;
                const unsigned cull_mode = (words[1] >> 27) & 3;
                float_colors = (words[0] & 0x10) != 0;
                if (words[0] & 0x00800000u) {
                    constexpr std::array<size_t, 4> strip_sizes{3, 4, 6, 8};
                    max_strip_vertices = strip_sizes[(words[0] >> 18) & 3];
                }
                cull_small = cull_mode == 1;
                tile.cmd_depth_equal = depth_mode == 6;
                supported = (words[0] & 0x070300efu) == 0 &&
                            (depth_mode == 4 || depth_mode == 6) &&
                            cull_mode <= 1 && !(words[1] & 0x04000000u) &&
                            (words[2] & 0xfff00000u) == 0x20800000u;
                header = true;
                break;
            }
            case 7: { // Non-textured packed-color vertex, type 0.
                if (!header)
                    throw std::runtime_error("vertex outside a polygon");
                if (!supported)
                    throw std::runtime_error("vertex uses an unsupported polygon header");
                strip.push_back(decode_vertex(words, tile_x, tile_y, float_colors));
                const bool end = (words[0] & 0x10000000u) != 0;
                if (end || strip.size() == max_strip_vertices) {
                    if (strip.size() < 3)
                        throw std::runtime_error("strip ended before its third vertex");
                    for (size_t i = 2; i < strip.size(); ++i) {
                        ++triangles;
                        const auto& a = strip[i - 2];
                        const auto& b = strip[i - 1];
                        const auto& c = strip[i];
                        if (touches_tile(a, b, c) && !(cull_small && too_small(a, b, c, cull_size))) {
                            triangle(tile, {a, b, c});
                            ++drawn;
                        }
                    }
                    if (end)
                        strip.clear();
                    else
                        strip.erase(strip.begin(), strip.end() - 2);
                }
                break;
            }
            default:
                throw std::runtime_error("unsupported parameter type");
            }
            ++packet_number;
        }
        if (!std::cin.eof() || triangles == 0)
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
        std::cerr << "Replayed " << packet_number << " packets, " << triangles
                  << " triangles (" << drawn << " sent to this tile)";
        if (!strip.empty())
            std::cerr << ", omitted " << strip.size() << " vertices in the incomplete final strip";
        std::cerr << '\n';
    } catch (const std::exception& error) {
        std::cerr << "TA packet " << packet_number << ": " << error.what() << '\n';
        return 2;
    }
}
