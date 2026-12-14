#include "avatar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#include "bdae.hpp"
#include "dds.hpp"

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFrameMs = 1000.0f / 60;
constexpr unsigned kBlendFrames = 6;

struct PackHeader {
    char magic[4];
    u16 vertices, clips, width, height, atlasWidth, atlasHeight, x, y, flags, reserved;
};
struct ClipHeader {
    u16 poses, duration;
    u32 travel256;
};
static_assert(sizeof(PackHeader) == 24 && sizeof(ClipHeader) == 8 && sizeof(coast::Point) == 6);

template <class T>
bool read(FILE* file, T& data) {
    return std::fread(&data, sizeof(data), 1, file) == 1;
}

int textureSize(unsigned pixels) {
    int size = TEXTURE_SIZE_8;
    for (unsigned n = 8; n < pixels; n *= 2) ++size;
    return size;
}

bool uploadShadow(int id, const coast::TextureCrop& crop) {
    std::vector<u8> pixels;
    pixels.reserve(crop.pixels.size());
    for (const auto& color : crop.pixels) {
        const unsigned gray = (unsigned(color.r) + color.g + color.b + 1) / 3;
        const unsigned shade = std::min(7u, (gray + 8) / 16);
        const unsigned alpha = (unsigned(color.a) * 31 + 127) / 255;
        pixels.push_back(u8((alpha << 3) | shade));
    }
    glBindTexture(GL_TEXTURE_2D, id);
    if (!glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8_A5, textureSize(crop.width), textureSize(crop.height),
                      0, TEXGEN_OFF, pixels.data())) return false;
    alignas(4) std::array<u16, 8> palette{};
    for (unsigned i = 0; i < palette.size(); ++i) palette[i] = RGB15(2 * i, 2 * i, 2 * i);
    glColorTableEXT(GL_TEXTURE_2D, 0, palette.size(), 0, 0, palette.data());
    return true;
}

u32 packedXY(coast::Point p) {
    return u16(p.x) | (u32(u16(p.y)) << 16);
}

coast::Point mix(coast::Point a, coast::Point b, unsigned fraction) {
    const auto interpolate = [fraction](int a, int b) {
        return s16(a + ((int(fraction) * (b - a) + 128) >> 8));
    };
    return {interpolate(a.x, b.x), interpolate(a.y, b.y), interpolate(a.z, b.z)};
}

}  // namespace

Motion motionForKeys(unsigned held) {
    const bool sprint = held & KEY_B;
    if ((held & KEY_DOWN) && !(held & KEY_UP)) return sprint ? Motion::BackRun : Motion::BackWalk;
    if (held & (KEY_UP | KEY_L | KEY_R)) return sprint ? Motion::Run : Motion::Walk;
    return Motion::Idle;
}

const char* motionName(Motion motion) {
    constexpr const char* names[]{"Idle", "Walk", "Run", "Backwalk", "Backrun", "Punch", "Jump",
                                  "Treading", "Swim", "Climb", "Seated", "Bike ride", "Bike reverse", "Reload",
                                  "Rifle reload", "High rifle reload", "Fuel reload", "Rocket reload", "Throw"};
    return names[unsigned(motion)];
}

Motion reloadMotion(Weapon weapon) {
    if (weapon == Weapon::RPG) return Motion::ReloadRocket;
    switch (weaponSpec(weapon).pose) {
        case WeaponPose::Rifle: return Motion::ReloadRifle;
        case WeaponPose::HighRifle: return Motion::ReloadHigh;
        case WeaponPose::Flame: return Motion::ReloadFlame;
        default: return Motion::Reload;
    }
}

u32 Avatar::UvWindow::fixed(coast::Uv uv) const {
    const auto axis = [](float uv, unsigned source, unsigned origin, unsigned size) {
        const auto texel = std::clamp(uv * source - origin, 0.0f, float(size) - .0625f);
        return u16(std::lround(texel * 16));
    };
    return axis(uv.u, sourceWidth, x, width) | (u32(axis(uv.v, sourceHeight, y, height)) << 16);
}

void Avatar::Mesh::build(const coast::Mesh& mesh, const UvWindow& atlas, bool world,
                         std::vector<CommandVertex>* targets) {
    commands.reserve(3 + 11 * mesh.faces.size());
    commands.push_back(2 + 11 * mesh.faces.size());
    commands.push_back(FIFO_COMMAND_PACK(FIFO_BEGIN, FIFO_NOP, FIFO_NOP, FIFO_NOP));
    commands.push_back(GL_TRIANGLES);
    const auto append = [&](const coast::Vertex& vertex) {
        const auto p = world ? vertex.worldPosition : vertex.position;
        commands.push_back(atlas.fixed(vertex.uv));
        if (targets) targets->push_back({unsigned(commands.size()), vertex.sourceIndex});
        commands.push_back(packedXY(p));
        commands.push_back(u16(p.z));
    };
    for (const auto& face : mesh.faces) {
        commands.push_back(FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD, FIFO_VERTEX16));
        append(face.vertices[0]);
        append(face.vertices[1]);
        commands.push_back(FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_NOP, FIFO_NOP));
        append(face.vertices[2]);
    }
}

void Avatar::Mesh::draw() const {
    glBindTexture(GL_TEXTURE_2D, texture);
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(polygonId) | POLY_CULL_NONE);
    glCallList(commands.data());
}

bool Avatar::load() {
    coast::LocalModel model;
    if (coast::loadBdae("nitro:/models/char_main_character.bdae", model) != coast::ModelStatus::Ready ||
        model.parts.size() != inspection.size() || model.triangles != 598) return false;

    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/locomotion.bin", "rb"), std::fclose);
    PackHeader header{};
    if (!file || !read(file.get(), header) || std::memcmp(header.magic, "MVAA", 4) != 0 ||
        header.vertices != kVertices || header.clips != kClipCount || header.width != 128 ||
        header.height != 128 || header.atlasWidth != 512 || header.atlasHeight != 512 ||
        header.x + header.width > header.atlasWidth || header.y + header.height > header.atlasHeight ||
        header.flags > 1) return false;

    std::array<ClipHeader, kClipCount> meta{};
    alignas(4) std::array<u16, 256> palette{};
    std::vector<u8> pixels(header.width * header.height);
    if (!read(file.get(), meta) || !read(file.get(), palette) ||
        std::fread(pixels.data(), 1, pixels.size(), file.get()) != pixels.size()) return false;
    for (unsigned i = 0; i < clips.size(); ++i) {
        const auto info = meta[i];
        const bool locomotion = (i > unsigned(Motion::Idle) && i < unsigned(Motion::Punch)) ||
                                i == unsigned(Motion::Swim);
        if (!info.poses || info.poses > 90 || !info.duration ||
            (locomotion ? info.travel256 < 256 : info.travel256 != 0)) return false;
        auto& clip = clips[i];
        clip.duration = info.duration;
        clip.travel256 = info.travel256;
        clip.poses.resize(info.poses);
        if (std::fread(clip.poses.data(), sizeof(Pose), info.poses, file.get()) != info.poses) return false;
    }
    u16 lodFaces;
    if (!read(file.get(), lodFaces) || lodFaces < 240 || lodFaces > 345) return false;
    std::array<const coast::Vertex*, kVertices> source{};
    for (const auto& face : model.parts[0].faces) {
        for (const auto& vertex : face.vertices) {
            if (vertex.sourceIndex >= source.size()) return false;
            source[vertex.sourceIndex] = &vertex;
        }
    }
    coast::Mesh reduced;
    reduced.faces.resize(lodFaces);
    for (auto& face : reduced.faces) {
        for (auto& vertex : face.vertices) {
            u16 corner[2];
            if (!read(file.get(), corner) || corner[0] >= source.size() || !source[corner[0]] ||
                corner[1] >= source.size()) return false;
            vertex = *source[corner[0]];
            vertex.sourceIndex = corner[1];
        }
    }
    if (!read(file.get(), aims) || !read(file.get(), raisedAims)) return false;
    for (unsigned i = unsigned(Motion::Reload); i < clips.size(); ++i) {
        auto& clip = clips[i];
        clip.grips.resize(clip.poses.size());
        if (std::fread(clip.grips.data(), sizeof(Grip), clip.grips.size(), file.get()) != clip.grips.size()) return false;
    }
    if (std::fgetc(file.get()) != EOF) return false;

    int ids[2]{};
    if (!glGenTextures(2, ids)) return false;
    glBindTexture(GL_TEXTURE_2D, ids[0]);
    const int flags = TEXGEN_OFF | (header.flags ? GL_TEXTURE_COLOR0_TRANSPARENT : 0);
    if (!glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB256, TEXTURE_SIZE_128, TEXTURE_SIZE_128, 0, flags, pixels.data())) {
        return false;
    }
    glColorTableEXT(GL_TEXTURE_2D, 0, palette.size(), 0, 0, palette.data());
    coast::TextureCrop crop;
    if (!coast::readTextureCrop("nitro:/textures/props_alpha_02.tga", model.parts[1].uvBounds, 4096, crop) ||
        !uploadShadow(ids[1], crop)) return false;

    const UvWindow windows[]{
        {header.atlasWidth, header.atlasHeight, header.x, header.y, header.width, header.height},
        {crop.sourceWidth, crop.sourceHeight, crop.x, crop.y, crop.width, crop.height}
    };
    for (unsigned i = 0; i < inspection.size(); ++i) {
        inspection[i].build(model.parts[i], windows[i], false);
        inspection[i].texture = ids[i];
        inspection[i].polygonId = 60 + i;
    }
    body[0].build(model.parts[0], windows[0], true, &targets[0]);
    body[1].build(reduced, windows[0], true, &targets[1]);
    shadow.build(model.parts[1], windows[1], true);
    for (auto& mesh : body) {
        mesh.texture = ids[0];
        mesh.polygonId = 60;
    }
    shadow.texture = ids[1];
    shadow.polygonId = 61;
    triangles = model.triangles;
    reset();
    return true;
}

void Avatar::reset() {
    active = Motion::Idle;
    progress = 0;
    blendRemaining = 0;
    current = clips[unsigned(active)].poses.front();
}

float Avatar::step(Motion motion) const {
    const auto& clip = clips[unsigned(motion)];
    return float(clip.travel256) * kFrameMs / (256 * clip.duration);
}

unsigned Avatar::durationFrames(Motion motion) const {
    return (clips[unsigned(motion)].duration * 60 + 999) / 1000;
}

void Avatar::update(Motion motion, float moved, float actionProgress) {
    const bool action = motion == Motion::Punch || motion == Motion::Jump || motion == Motion::Climb ||
                        motion >= Motion::Reload;
    if (active != motion) {
        blendFrom = current;
        const bool mount = motion >= Motion::BikeRide && active < Motion::BikeRide;
        blendRemaining = action || mount ? 0 : kBlendFrames;
        if (active == Motion::Idle || motion == Motion::Idle ||
            active >= Motion::Punch || motion >= Motion::Punch) progress = 0;
        active = motion;
    }
    const auto& clip = clips[unsigned(active)];
    if (!action) {
        progress += clip.travel256 ? (moved * 256) / clip.travel256 : kFrameMs / clip.duration;
        if (progress >= 1) progress -= std::floor(progress);
    }
    const unsigned phase = action ? unsigned(actionProgress * (clip.poses.size() - 1) * 256)
                                  : unsigned(progress * clip.poses.size() * 256);
    const unsigned first = (phase >> 8) % clip.poses.size(), next = (first + 1) % clip.poses.size();
    const auto& a = clip.poses[first];
    const auto& b = clip.poses[next];
    const unsigned blend = blendRemaining ? (kBlendFrames + 1 - blendRemaining) * 256 / kBlendFrames : 256;
    for (unsigned i = 0; i < current.size(); ++i) {
        auto point = mix(a[i], b[i], phase & 255);
        current[i] = blendRemaining ? mix(blendFrom[i], point, blend) : point;
    }
    if (!clip.grips.empty()) {
        for (unsigned i = 0; i < clip.grips[first].size(); ++i) {
            const int a = clip.grips[first][i], b = clip.grips[next][i];
            actionGrip.m[i] = a + (((b - a) * int(phase & 255) + 128) >> 8);
        }
    }
    if (blendRemaining) --blendRemaining;
}

void Avatar::drawWorld(float x, float y, float height, float yaw, float lift, bool lod,
                       const Roster::Model* weapon, WeaponPose pose, bool aiming, unsigned recoil, bool flash,
                       float lean, bool elevatedAim) {
    constexpr float fixed = 4096.0f / 3200;
    glPushMatrix();
    glTranslatef32(std::lround(x * fixed), std::lround((height + 1) * fixed), std::lround(-y * fixed));
    glRotateYi(int(-yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
    if (lean) glRotateZi(int(-lean * DEGREES_IN_CIRCLE / (2 * kPi)));
    glColor(RGB15(31, 31, 31));
    auto& mesh = body[lod];
    const unsigned group = unsigned(pose);
    const auto& aim = elevatedAim && group < raisedAims.size() ? raisedAims[group] : aims[group];
    for (const auto& target : targets[lod]) {
        auto p = current[target.source];
        if (aiming) {
            auto upperBody = aim.pose[target.source];
            const unsigned upper = std::clamp((int(upperBody.y) - 111) * 8, 0, 256);
            upperBody.z += int(recoil / 2);
            p = mix(p, upperBody, upper);
        }
        mesh.commands[target.word] = packedXY(p);
        mesh.commands[target.word + 1] = u16(p.z);
    }
    if (groundShadow()) shadow.draw();
    if (lift > 0) glTranslatef32(0, std::lround(lift * fixed), 0);
    mesh.draw();
    if (weapon) {
        if (active >= Motion::Reload) {
            glMultMatrix4x3(&actionGrip);
        } else {
            m4x3 grip;
            std::copy(aim.grip.begin(), aim.grip.end(), grip.m);
            grip.m[11] += int(recoil / 2);
            glMultMatrix4x3(&grip);
        }
        const auto& center = weapon->weaponCenter();
        glPushMatrix();
        glRotateYi(DEGREES_IN_CIRCLE / 4);
        glTranslatef32(std::lround(center[0] * fixed), std::lround(center[1] * fixed),
                       std::lround(center[2] * fixed));
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(59) | POLY_CULL_NONE);
        weapon->drawHere(true);
        glPopMatrix(1);
        if (flash) {
            glTranslatef32(0, std::lround(center[1] * fixed), -std::lround((center[0] + weapon->radius()) * fixed));
            glBindTexture(GL_TEXTURE_2D, 0);
            glPolyFmt(POLY_ALPHA(31) | POLY_ID(58) | POLY_CULL_NONE);
            glColor(pose == WeaponPose::Flame ? RGB15(31, 12, 3) : RGB15(31, 25, 5));
            const int tip = pose == WeaponPose::Flame ? -116 : -34;
            glBegin(GL_TRIANGLES);
            glVertex3v16(-11, 10, -18); glVertex3v16(0, 21, tip); glVertex3v16(11, 10, -18);
            glVertex3v16(-11, 10, -18); glVertex3v16(11, 10, -18); glVertex3v16(0, -1, tip);
            glEnd();
        }
    }
    glPopMatrix(1);
}

unsigned Avatar::worldTriangleCount(bool lod) const {
    return body[lod].count() + (groundShadow() ? shadow.count() : 0);
}

unsigned Avatar::drawInspection(unsigned part) const {
    glColor(RGB15(31, 31, 31));
    if (part) {
        inspection[part - 1].draw();
        return inspection[part - 1].count();
    }
    for (const auto& mesh : inspection) mesh.draw();
    return triangles;
}

#ifdef CITY_VERIFY
unsigned Avatar::poseSample() const {
    const auto vertex = current[256];
    return packedXY(vertex) ^ (unsigned(u16(vertex.z)) << 7);
}
#endif
