#include "dds.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <utility>

namespace coast {
namespace {

uint16_t read16(const uint8_t* p) {
    return uint16_t(unsigned(p[0]) | (unsigned(p[1]) << 8));
}

uint32_t read32(const uint8_t* p) {
    return read16(p) | (uint32_t(read16(p + 2)) << 16);
}

Texel expand565(uint16_t rgb) {
    const unsigned r = rgb >> 11, g = (rgb >> 5) & 63, b = rgb & 31;
    return {uint8_t((r << 3) | (r >> 2)), uint8_t((g << 2) | (g >> 4)),
            uint8_t((b << 3) | (b >> 2)), 255};
}

Texel mix(Texel a, Texel b, unsigned wa, unsigned wb) {
    const auto channel = [wa, wb](unsigned x, unsigned y) { return uint8_t((wa*x + wb*y) / (wa + wb)); };
    return {channel(a.r,b.r), channel(a.g,b.g), channel(a.b,b.b), 255};
}

void decodeBlock(const uint8_t* data, bool dxt5, Texel (&out)[16]) {
    const uint8_t* color = data + (dxt5 ? 8 : 0);
    const auto c0 = read16(color), c1 = read16(color + 2);
    const Texel a = expand565(c0), b = expand565(c1);
    const bool fourColors = dxt5 || c0 > c1;
    const Texel colors[4]{a, b, fourColors ? mix(a,b,2,1) : mix(a,b,1,1),
                         fourColors ? mix(a,b,1,2) : Texel{0,0,0,255}};
    const uint32_t indices = read32(color + 4);
    for (unsigned i = 0; i < 16; ++i) out[i] = colors[(indices >> (i * 2)) & 3];
    if (!dxt5) return;

    const unsigned a0 = data[0], a1 = data[1];
    unsigned alpha[8]{a0, a1, 0, 0, 0, 0, 0, 255};
    const unsigned steps = a0 > a1 ? 7 : 5;
    for (unsigned i = 1; i < steps; ++i) alpha[i + 1] = ((steps - i) * a0 + i * a1) / steps;
    // Each group of eight texels has 24 bits of alpha indices.
    for (unsigned base = 0; base < 16; base += 8) {
        const auto* p = data + 2 + 3 * (base / 8);
        const uint32_t bits = read16(p) | (uint32_t(p[2]) << 16);
        for (unsigned i = 0; i < 8; ++i) out[base + i].a = uint8_t(alpha[(bits >> (3 * i)) & 7]);
    }
}

std::pair<unsigned, unsigned> window(float low, float high, unsigned size) {
    const int limit = int(size) - 1;
    const unsigned first = unsigned(std::clamp(int(std::floor(low * size)) - 1, 0, limit));
    const unsigned last = unsigned(std::clamp(int(std::floor(high * size)) + 1, int(first), limit));
    unsigned extent = 8;
    while (extent < last - first + 1) extent *= 2;
    extent = std::min(extent, size);
    return {std::min(first, size - extent), extent};
}

bool isSize(unsigned size) {
    return size >= 8 && size <= 1024 && !(size & (size - 1));
}

}  // namespace

bool readTextureCrop(const char* fileName, UvBounds bounds, unsigned maxTexels, TextureCrop& crop) {
    crop = {};
    std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(fileName, "rb"), &std::fclose);
    std::array<uint8_t, 128> header{};
    if (!file || std::fread(header.data(), 1, header.size(), file.get()) != header.size() ||
        std::memcmp(header.data(), "DDS ", 4) != 0 || read32(header.data() + 4) != 124 ||
        read32(header.data() + 76) != 32) {
        return false;
    }
    const bool dxt5 = std::memcmp(header.data() + 84, "DXT5", 4) == 0;
    if (!dxt5 && std::memcmp(header.data() + 84, "DXT1", 4) != 0) return false;
    unsigned w = read32(header.data() + 16), h = read32(header.data() + 12);
    if (!isSize(w) || !isSize(h)) return false;
    const auto levels = std::max<uint32_t>(1, read32(header.data() + 28));
    const unsigned blockSize = dxt5 ? 16 : 8;
    unsigned fileOffset = unsigned(header.size());
    for (unsigned level = 0; level < levels && w >= 8 && h >= 8; ++level, w /= 2, h /= 2) {
        const unsigned mipBytes = (w / 4) * (h / 4) * blockSize;
        const auto [x, width] = window(bounds.low.u, bounds.high.u, w);
        const auto [y, height] = window(bounds.low.v, bounds.high.v, h);
        if (width * height > maxTexels) {
            fileOffset += mipBytes;
            continue;
        }
        std::vector<uint8_t> encoded(mipBytes);
        if (std::fseek(file.get(), long(fileOffset), SEEK_SET) != 0 ||
            std::fread(encoded.data(), 1, mipBytes, file.get()) != mipBytes) return false;
        crop = {w, h, x, y, width, height, {}};
        crop.pixels.resize(width * height);
        for (unsigned by = y / 4; by <= (y + height - 1) / 4; ++by) {
            for (unsigned bx = x / 4; bx <= (x + width - 1) / 4; ++bx) {
                Texel block[16];
                decodeBlock(encoded.data() + (by * w / 4 + bx) * blockSize, dxt5, block);
                for (unsigned py = std::max(y, 4*by); py < std::min(y + height, 4*by + 4); ++py) {
                    for (unsigned px = std::max(x, 4*bx); px < std::min(x + width, 4*bx + 4); ++px) {
                        crop.pixels[(py - y) * width + px - x] = block[(py - 4*by) * 4 + px - 4*bx];
                    }
                }
            }
        }
        return true;
    }
    return false;
}

}  // namespace coast
