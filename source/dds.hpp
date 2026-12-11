#pragma once

#include "mesh.hpp"

namespace coast {

struct Texel { uint8_t r, g, b, a; };

struct TextureCrop {
    unsigned sourceWidth = 0, sourceHeight = 0;
    unsigned x = 0, y = 0, width = 0, height = 0;
    std::vector<Texel> pixels;
};

// Reads the finest DDS mip whose used rectangle fits the specified texel budget.
bool readTextureCrop(const char* fileName, UvBounds bounds, unsigned maxTexels, TextureCrop& crop);

}  // namespace coast
