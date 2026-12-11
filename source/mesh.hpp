#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace coast {

struct Vec3 { float x, y, z; };
struct Point { int16_t x, y, z; };
struct Uv { float u, v; };
struct Vertex {
    Point position;
    Uv uv;
    Point worldPosition;
    uint16_t sourceIndex;
};

struct UvBounds {
    Uv low{1.0f, 1.0f};
    Uv high{0.0f, 0.0f};
};

struct Triangle {
    std::array<Vertex, 3> vertices;
};

struct Mesh {
    std::vector<Triangle> faces;
    UvBounds uvBounds;

    Vertex vertex(Vec3 p, Uv uv, Vec3 source, uint16_t index) {
        uvBounds.low = {std::min(uvBounds.low.u, uv.u), std::min(uvBounds.low.v, uv.v)};
        uvBounds.high = {std::max(uvBounds.high.u, uv.u), std::max(uvBounds.high.v, uv.v)};
        constexpr float factor = 512.0f;
        constexpr float cityScale = 4096.0f / 3200;
        return {{int16_t(std::lround(p.x * factor)), int16_t(std::lround(p.y * factor)),
                 int16_t(std::lround(p.z * factor))}, uv,
                {int16_t(std::lround(source.x * cityScale)), int16_t(std::lround(source.y * cityScale)),
                 int16_t(std::lround(-source.z * cityScale))}, index};
    }
};

}  // namespace coast
