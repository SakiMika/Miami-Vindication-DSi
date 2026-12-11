#include "bdae.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace coast {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr size_t kMaxFileBytes = 1024 * 1024;
constexpr uint32_t kZipRecord = 0x04034b50;
constexpr uint32_t kBres = 0x53455242;

uint16_t u16(const uint8_t* p) {
    return uint16_t(p[0] | (unsigned(p[1]) << 8));
}

uint32_t u32(const uint8_t* p) {
    return u16(p) | (uint32_t(u16(p + 2)) << 16);
}

float readFloat(const uint8_t* p) {
    const auto bits = u32(p);
    float value;
    static_assert(sizeof(value) == sizeof(bits));
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool rangeFits(size_t start, size_t size, size_t whole) {
    return start <= whole && size <= whole - start;
}

struct Blob {
    const uint8_t* data = nullptr;
    size_t size = 0;
};

ModelStatus getPayload(const Bytes& file, Blob& blob) {
    if (file.size() < 4) return ModelStatus::Damaged;
    if (u32(file.data()) == kBres) {
        blob = {file.data(), file.size()};
        return ModelStatus::Ready;
    }
    constexpr char entry[] = "little_endian_quantized.bdae";
    size_t offset = 0;
    while (rangeFits(offset, 30, file.size()) && u32(file.data() + offset) == kZipRecord) {
        const uint8_t* h = file.data() + offset;
        const unsigned flags = u16(h + 6);
        const unsigned nameLength = u16(h + 26);
        if (flags & (1u | 8u)) return ModelStatus::Unsupported;
        const size_t packedSize = u32(h + 18);
        const size_t start = offset + 30 + nameLength + u16(h + 28);
        if (!rangeFits(start, packedSize, file.size())) return ModelStatus::Damaged;
        if (nameLength == sizeof(entry) - 1 && std::memcmp(h + 30, entry, nameLength) == 0) {
            if (u16(h + 8) != 0 || u32(h + 22) != packedSize) return ModelStatus::Unsupported;
            blob = {file.data() + start, packedSize};
            return ModelStatus::Ready;
        }
        offset = start + packedSize;
    }
    return ModelStatus::Unsupported;
}

struct Part {
    const uint8_t* vertices;
    const uint8_t* indices;
    size_t stride;
    unsigned indexCount;
    unsigned vertexCount;
};

bool readPart(const Blob& b, size_t at, size_t& previousEnd, Part& part) {
    const auto* descriptor = b.data + at;
    const size_t vertexBytes = u32(descriptor);
    const size_t vertexOffset = u32(descriptor + 4);
    const size_t indexBytes = u32(descriptor + 8);
    const size_t indexOffset = u32(descriptor + 12);
    if (vertexOffset < previousEnd || !rangeFits(vertexOffset, vertexBytes, b.size) ||
        indexOffset != vertexOffset + vertexBytes || !rangeFits(indexOffset, indexBytes, b.size) ||
        indexBytes < 8 || (indexBytes % 12 != 0 && indexBytes % 12 != 8)) {
        return false;
    }
    previousEnd = indexOffset + indexBytes;
    const auto* indices = b.data + indexOffset;
    const unsigned indexCount = unsigned(indexBytes / 6) * 3;
    if (indexBytes != 2 * indexCount && u16(indices + 2 * indexCount) != 0) return false;
    unsigned maxIndex = 0;
    for (unsigned i = 0; i < indexCount; ++i) maxIndex = std::max(maxIndex, unsigned(u16(indices + 2 * i)));
    const unsigned vertexCount = maxIndex + 1;
    const size_t stride = vertexBytes / vertexCount;
    // The bundled character uses float3 position, float3 normal and float2 UV.
    if (vertexBytes % vertexCount != 0 || stride != 32) {
        return false;
    }
    part = {b.data + vertexOffset, indices, stride, indexCount, vertexCount};
    return true;
}

Vec3 position(const Part& p, unsigned i) {
    const auto* vertex = p.vertices + i * p.stride;
    return {readFloat(vertex), readFloat(vertex + 8), -readFloat(vertex + 4)};
}

Uv textureCoordinate(const Part& p, unsigned i) {
    const auto* vertex = p.vertices + i * p.stride;
    return {readFloat(vertex + 24), readFloat(vertex + 28)};
}

bool validPoint(Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
           std::abs(v.x) < 1e7f && std::abs(v.y) < 1e7f && std::abs(v.z) < 1e7f;
}

ModelStatus decode(Blob blob, LocalModel& output) {
    if (blob.size < 0x2C || u32(blob.data) != kBres || u16(blob.data + 4) != 0xfffe) {
        return ModelStatus::Unsupported;
    }
    const size_t table = u32(blob.data + 0x28);
    if (!rangeFits(table, 16, blob.size) || table < 0x2C) return ModelStatus::Unsupported;
    const size_t end = u32(blob.data + table + 4);
    if (end > blob.size || end <= table || (end - table) % 16 != 0) return ModelStatus::Damaged;
    const size_t count = (end - table) / 16;
    if (count > 512) return ModelStatus::Unsupported;

    size_t previousEnd = end;
    std::vector<Part> parts;
    parts.reserve(count);
    for (size_t p = table; p < end; p += 16) {
        Part part{};
        if (!readPart(blob, p, previousEnd, part)) return ModelStatus::Damaged;
        output.triangles += part.indexCount / 3;
        parts.push_back(part);
    }
    if (output.triangles > kModelTriangleLimit) return ModelStatus::OverBudget;
    if (output.triangles == 0) return ModelStatus::Unsupported;
    constexpr float inf = std::numeric_limits<float>::infinity();
    Vec3 lo{inf,inf,inf}, hi{-inf,-inf,-inf};
    for (const auto& part : parts) {
        for (unsigned i = 0; i < part.vertexCount; ++i) {
            const Vec3 v = position(part, i);
            if (!validPoint(v)) return ModelStatus::Damaged;
            const auto uv = textureCoordinate(part, i);
            if (!std::isfinite(uv.u) || !std::isfinite(uv.v) ||
                uv.u < -.01f || uv.u > 1.01f || uv.v < -.01f || uv.v > 1.01f) {
                return ModelStatus::Unsupported;
            }
            lo = {std::min(lo.x,v.x), std::min(lo.y,v.y), std::min(lo.z,v.z)};
            hi = {std::max(hi.x,v.x), std::max(hi.y,v.y), std::max(hi.z,v.z)};
        }
    }
    const float span = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
    if (span < 0.0001f) return ModelStatus::Damaged;
    const Vec3 center{(lo.x + hi.x) * .5f, (lo.y + hi.y) * .5f, (lo.z + hi.z) * .5f};
    const float scale = 3.75f / span;
    const auto centered = [&](Vec3 p) {
        return Vec3{(p.x - center.x) * scale, (p.y - center.y) * scale, (p.z - center.z) * scale};
    };
    output.parts.resize(parts.size());
    for (size_t i = 0; i < parts.size(); ++i) {
        auto& mesh = output.parts[i];
        const auto& p = parts[i];
        mesh.faces.reserve(p.indexCount / 3);
        for (unsigned j = 0; j < p.indexCount; j += 3) {
            Triangle triangle;
            for (unsigned k = 0; k < triangle.vertices.size(); ++k) {
                const unsigned index = u16(p.indices + (j + k) * 2);
                const auto raw = position(p, index);
                triangle.vertices[k] = mesh.vertex(centered(raw), textureCoordinate(p, index), raw, uint16_t(index));
            }
            mesh.faces.push_back(triangle);
        }
    }
    return ModelStatus::Ready;
}

}  // namespace

ModelStatus loadBdae(const char* fileName, LocalModel& output) {
    output = {};
    FILE* file = std::fopen(fileName, "rb");
    if (!file) return ModelStatus::ReadFailed;
    const long size = std::fseek(file, 0, SEEK_END) == 0 ? std::ftell(file) : -1;
    if (size < 0 || std::fseek(file, 0, SEEK_SET) != 0) {
        std::fclose(file);
        return ModelStatus::ReadFailed;
    }
    if (size_t(size) > kMaxFileBytes) {
        std::fclose(file);
        return ModelStatus::Unsupported;
    }
    Bytes data(static_cast<size_t>(size));
    const size_t read = std::fread(data.data(), 1, data.size(), file);
    std::fclose(file);
    if (read != data.size()) return ModelStatus::ReadFailed;
    Blob blob;
    const auto status = getPayload(data, blob);
    return status == ModelStatus::Ready ? decode(blob, output) : status;
}

const char* modelStatusText(ModelStatus status) {
    switch (status) {
        case ModelStatus::Ready: return "Ready";
        case ModelStatus::ReadFailed: return "Cannot read file";
        case ModelStatus::Unsupported: return "BDAE format not supported";
        case ModelStatus::Damaged: return "Invalid mesh or layout";
        case ModelStatus::OverBudget: return "Over the viewer budget";
    }
    return "Unknown model status";
}

}  // namespace coast
