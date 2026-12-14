#include "roster.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kFixed = 4096.0f / 3200;
constexpr float kCircle = 6.283185307f;
int angle(float radians) { return int(radians * DEGREES_IN_CIRCLE / kCircle); }

template <class T> bool read(FILE* file, T& value) {
    return std::fread(&value, sizeof(value), 1, file) == 1;
}

void atPosition(const StreetPosition& p, int originX, int originY, unsigned polyId, u16 tint = RGB15(31, 31, 31)) {
    glTranslatef32(std::lround((p.x - originX) * kFixed), std::lround(p.height * kFixed),
                   std::lround((originY - p.y) * kFixed));
    glRotateYi(angle(-p.yaw));
    glColor(tint);
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(polyId) | POLY_CULL_NONE);
}
}

bool Roster::load() {
    struct Header { char magic[4]; u16 count, reserved; };
    static_assert(sizeof(Header) == 8);
    Header header{};
    file.reset(std::fopen("nitro:/roster/models.bin", "rb"));
    if (!file || !read(file.get(), header) || std::memcmp(header.magic, "MRB1", 4) ||
        !header.count || header.count >= kNone || header.reserved) return false;
    entries.resize(header.count);
    if (std::fread(entries.data(), sizeof(Entry), entries.size(), file.get()) != entries.size() ||
        std::fseek(file.get(), 0, SEEK_END) != 0) return false;
    const long bytes = std::ftell(file.get());
    u32 offset = sizeof(Header) + sizeof(Entry) * entries.size();
    if (bytes < 0) return false;
    for (unsigned i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        if (entry.kind >= Kind::Count || entry.female > 1 || !entry.name[0] || entry.name[29] ||
            entry.offset != offset || !entry.bytes || entry.bytes > 256 * 1024 ||
            offset > u32(bytes) || entry.bytes > u32(bytes) - offset) return false;
        offset += entry.bytes;
        byKind[static_cast<unsigned>(entry.kind)].push_back(i);
    }
    return offset == u32(bytes) && std::all_of(byKind.begin(), byKind.end(), [](const auto& kind) { return !kind.empty(); });
}

Roster::Id Roster::pick(Kind kind, unsigned variation) const {
    const auto& choices = byKind[static_cast<unsigned>(kind)];
    return choices.empty() ? kNone : choices[variation % choices.size()];
}

const Roster::Model* Roster::get(Id id, bool immediate) {
    if (id >= entries.size()) return nullptr;
    for (auto& slot : slots) {
        if (slot.id != id) continue;
        slot.used = frame;
        return &slot.model;
    }
    if (!immediate && loadedThisFrame) return nullptr;
    auto& slot = *std::min_element(slots.begin(), slots.end(), [](const auto& a, const auto& b) {
        return a.used < b.used;
    });
    if (slot.used == frame) return nullptr;
    loadedThisFrame = true;
    Model model;
    if (!slot.texture && !glGenTextures(1, &slot.texture)) {
        ++errors;
        return nullptr;
    }
    if (!model.load(file.get(), entries[id], slot.texture)) {
        // A failed texture upload may have modified the old slot.
        slot.id = kNone;
        slot.model = {};
        ++errors;
        return nullptr;
    }
    slot.id = id;
    slot.used = frame;
    slot.model = std::move(model);
    ++loads;
    return &slot.model;
}

bool Roster::Model::PoseMesh::load(FILE* file, unsigned poses) {
    u16 count;
    if (!read(file, count) || !count || count > 150) return false;
    faces = count;
    uv.resize(3 * count);
    positions.resize(9 * count * poses);
    return std::fread(uv.data(), sizeof(u32), uv.size(), file) == uv.size() &&
           std::fread(positions.data(), sizeof(s16), positions.size(), file) == positions.size();
}

void Roster::Model::PoseMesh::draw(unsigned pose) const {
    if (displayed != pose) {
        const s16* point = positions.data() + pose * 9 * faces;
        commands.resize(3 + 11 * faces);
        u32* out = commands.data();
        *out++ = commands.size() - 1;
        *out++ = FIFO_COMMAND_PACK(FIFO_BEGIN, FIFO_NOP, FIFO_NOP, FIFO_NOP);
        *out++ = GL_TRIANGLES;
        const auto vertex = [&](unsigned i) {
            *out++ = uv[i];
            *out++ = u16(point[0]) | (u32(u16(point[1])) << 16);
            *out++ = u16(point[2]);
            point += 3;
        };
        for (unsigned i = 0; i < 3 * faces; i += 3) {
            *out++ = FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD, FIFO_VERTEX16);
            vertex(i);
            vertex(i + 1);
            *out++ = FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_NOP, FIFO_NOP);
            vertex(i + 2);
        }
        displayed = pose;
    }
    glCallList(commands.data());
}

bool Roster::Model::load(FILE* file, const Entry& entry, int textureId) {
    struct Header { char magic[4]; u8 parts, poses; std::array<s16, 3> seat; u16 size; };
    struct PartHeader { u8 axis, poses; std::array<s16, 3> pivot; };
    static_assert(sizeof(Header) == 14 && sizeof(PartHeader) == 8);
    constexpr unsigned textureBytes = 2 + 512 + 2048;
    Header header{};
    if (std::fseek(file, entry.offset, SEEK_SET) != 0 || !read(file, header)) return false;
    const bool twoGrips = !std::memcmp(header.magic, "RMD2", 4);
    if ((!twoGrips && std::memcmp(header.magic, "RMD1", 4)) || !header.parts || header.parts > 6 ||
        !header.poses || header.poses > 59 || !header.size || header.size > 4000) return false;
    if (twoGrips && !read(file, rifleGrip)) return false;
    const long textureOffset = std::ftell(file);
    if (textureOffset < 0 || std::fseek(file, textureBytes, SEEK_CUR) != 0) return false;
    poseCount = header.poses;
    seat = header.seat;
    extent = header.size;
    parts.resize(header.parts);
    for (auto& part : parts) {
        PartHeader info{};
        if (!read(file, info) || info.axis > 5 ||
            info.poses != (info.axis == 5 ? 1 : poseCount)) return false;
        part.axis = info.axis;
        part.poses = info.poses;
        part.pivot = info.pivot;
        if (!part.lod[0].load(file, part.poses) || !part.lod[1].load(file, part.poses) ||
            part.lod[1].faces > part.lod[0].faces) return false;
        if (part.axis == 5) seated += part.lod[0].faces;
        else for (unsigned i = 0; i < total.size(); ++i) total[i] += part.lod[i].faces;
    }
    if (total[0] > 350 || std::ftell(file) != long(entry.offset + entry.bytes) ||
        std::fseek(file, textureOffset, SEEK_SET) != 0 ||
        !loadIndexedVehicleTexture(file, textureId, 64, 32, 256)) return false;
    texture = textureId;
    return true;
}

void Roster::Model::drawHere(bool lod, unsigned pose, float roll, float steer) const {
    glBindTexture(GL_TEXTURE_2D, texture);
    for (const auto& part : parts) {
        if (part.axis == 5) continue;
        if (part.axis) {
            glPushMatrix();
            glTranslatef32(part.pivot[0], part.pivot[1], part.pivot[2]);
            if (part.axis == 2) glRotateYi(angle(-steer));
            if (part.axis == 3) glRotateYi(angle(roll));
            else glRotateXi(angle(part.axis == 4 ? roll * 2.3f : roll));
        }
        part.lod[lod].draw(pose % part.poses);
        if (part.axis) glPopMatrix(1);
    }
}

void Roster::Model::draw(const StreetPosition& p, int originX, int originY, unsigned polyId, bool lod,
                         unsigned pose, float roll, float steer, float bank, u16 tint) const {
    glPushMatrix();
    atPosition(p, originX, originY, polyId, tint);
    if (bank) glRotateZi(angle(-bank));
    drawHere(lod, pose, roll, steer);
    glPopMatrix(1);
}

void Roster::Model::drawDriver(const StreetPosition& p, int originX, int originY) const {
    if (!seated) return;
    glPushMatrix();
    atPosition(p, originX, originY, 56);
    glBindTexture(GL_TEXTURE_2D, texture);
    for (const auto& part : parts) if (part.axis == 5) part.lod[0].draw(0);
    glPopMatrix(1);
}
