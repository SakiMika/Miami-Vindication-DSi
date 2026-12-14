#include "vehicle.hpp"
#include "blast.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kCircle = 6.283185307f;
constexpr float kWorldFixed = 4096.0f / 3200;

template <class T>
bool read(FILE* file, T& value) {
    return std::fread(&value, sizeof(value), 1, file) == 1;
}

int textureSize(unsigned pixels) {
    int size = TEXTURE_SIZE_8;
    for (unsigned n = 8; n < pixels; n *= 2) ++size;
    return size;
}

int dsAngle(float radians) {
    return int(radians * DEGREES_IN_CIRCLE / kCircle);
}

}  // namespace

StreetPosition streetOffset(const StreetPosition& from, float side, float forward) {
    const float sine = std::sin(from.yaw), cosine = std::cos(from.yaw);
    return {from.x + forward * sine + side * cosine, from.y + forward * cosine - side * sine,
            from.height, from.yaw};
}

float streetDistanceSquared(const StreetPosition& a, const StreetPosition& b) {
    const float x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}

bool streetVisible(const StreetCamera& camera, const StreetPosition& position, float radius, float limit) {
    const float x = position.x - camera.x, y = position.y - camera.y;
    const float sine = std::sin(camera.yaw), cosine = std::cos(camera.yaw);
    const float forward = sine * x + cosine * y;
    return forward > -radius && forward < limit && std::abs(cosine * x - sine * y) < radius + .9f * forward;
}

bool TexturedMesh::readGeometry(FILE* file, int id) {
    struct Vertex { u16 u, v; s16 x, y, z; };
    static_assert(sizeof(Vertex) == 10);
    u16 faces;
    if (!read(file, faces) || !faces || faces > 256) return false;
    triangles = faces;
    texture = id;
    commands.reserve(3 + 11 * triangles);
    commands.push_back(2 + 11 * triangles);
    commands.push_back(FIFO_COMMAND_PACK(FIFO_BEGIN, FIFO_NOP, FIFO_NOP, FIFO_NOP));
    commands.push_back(GL_TRIANGLES);
    for (unsigned triangle = 0; triangle < triangles; ++triangle) {
        Vertex vertices[3];
        if (!read(file, vertices)) return false;
        commands.push_back(FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD, FIFO_VERTEX16));
        for (unsigned i = 0; i < 3; ++i) {
            if (i == 2) commands.push_back(FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_NOP, FIFO_NOP));
            const auto v = vertices[i];
            commands.push_back(v.u | (u32(v.v) << 16));
            commands.push_back(u16(v.x) | (u32(u16(v.y)) << 16));
            commands.push_back(u16(v.z));
        }
    }

    return true;
}

void TexturedMesh::draw() const {
    glBindTexture(GL_TEXTURE_2D, texture);
    glCallList(commands.data());
}

bool loadIndexedVehicleTexture(FILE* file, int id, unsigned width, unsigned height, unsigned colors) {
    u16 transparent;
    alignas(4) std::array<u16, 256> palette{};
    std::vector<u8> pixels(width * height / (colors == 16 ? 2 : 1));
    if (!read(file, transparent) || transparent > 1 ||
        std::fread(palette.data(), sizeof(u16), colors, file) != colors ||
        std::fread(pixels.data(), 1, pixels.size(), file) != pixels.size()) return false;
    glBindTexture(GL_TEXTURE_2D, id);
    const int flags = TEXGEN_OFF | (transparent ? GL_TEXTURE_COLOR0_TRANSPARENT : 0);
    if (!glTexImage2D(GL_TEXTURE_2D, 0, colors == 16 ? GL_RGB16 : GL_RGB256,
                      textureSize(width), textureSize(height), 0, flags, pixels.data())) return false;
    glColorTableEXT(GL_TEXTURE_2D, 0, colors, 0, 0, palette.data());
    return true;
}

bool VehicleModel::loadPart(FILE* file, int id, unsigned width, unsigned height, unsigned colors,
                            std::array<TexturedMesh, 2>& levels, std::array<TexturedMesh, 2>* glass) {
    return loadIndexedVehicleTexture(file, id, width, height, colors) &&
           levels[0].readGeometry(file, id) && levels[1].readGeometry(file, id) &&
           (!glass || ((*glass)[0].readGeometry(file, id) && (*glass)[1].readGeometry(file, id)));
}

bool VehicleModel::load(Skin skin) {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    const bool police = skin == Skin::Police;
    File file(std::fopen(police ? "nitro:/models/police.bin" : "nitro:/models/taxi.bin", "rb"), std::fclose);
    char magic[4];
    int textures[2]{};
    return file && read(file.get(), magic) && std::memcmp(magic, police ? "MPC1" : "MTX2", 4) == 0 &&
           read(file.get(), wheels) && glGenTextures(2, textures) &&
           loadPart(file.get(), textures[0], police ? 64 : 128, 64, 256, bodies, police ? nullptr : &windows) &&
           loadPart(file.get(), textures[1], 32, 64, 16, tires) && std::fgetc(file.get()) == EOF;
}

bool Vehicle::inReach(const StreetPosition& pedestrian) const {
    return streetDistanceSquared(pedestrian, position) <= 380 * 380 &&
           std::abs(pedestrian.height - position.height) < 75;
}

bool Vehicle::overlaps(const StreetPosition& point, float padding) const {
    const float dx = point.x - position.x, dy = point.y - position.y;
    if (dx * dx + dy * dy > (270 + padding) * (270 + padding) ||
        std::abs(point.height - position.height) > 100) return false;
    const float sine = std::sin(position.yaw), cosine = std::cos(position.yaw);
    const float along = dx * sine + dy * cosine;
    return along > -237 - padding && along < 201 + padding && std::abs(dx * cosine - dy * sine) < 107 + padding;
}

bool Vehicle::advance(const City& city, float stride, float yaw, RoadVehicle type) {
    auto heading = position;
    heading.yaw = std::remainder(yaw, kCircle);
    auto next = streetOffset(heading, 0, stride);
    if (!city.placeVehicle(next, type)) return false;
    roll = std::remainder(roll - stride / (type == RoadVehicle::Motorcycle ? 29.5631f : 34.0f), kCircle);
    position = next;
    return true;
}

void Vehicle::damageFromBlast(const City& city, const Blast& blast) {
    if (disabled()) return;
    auto body = position;
    body.height += 65;
    damage(blast.damage(city, body, blast.vehiclePower));
}

void Vehicle::damageFromImpact(float impact) {
    if (impact >= 12) damage(std::lround((impact - 8) * 2.1f));
}

void Vehicle::damage(unsigned amount) {
    integrity -= std::min(integrity, amount);
    if (disabled()) speed = steering = 0;
}

namespace {
constexpr unsigned kBlastFxFrames = 65;
}

bool Vehicle::updateFire() {
    return disabled() && fireAge < kBurnFrames + kBlastFxFrames && ++fireAge == kBurnFrames;
}

Vehicle::Fire Vehicle::fire() const {
    if (!disabled()) return integrity <= 30 ? Fire::Smoke : Fire::None;
    if (fireAge < kBurnFrames) return Fire::Burning;
    return fireAge < kBurnFrames + kBlastFxFrames ? Fire::Blast : Fire::None;
}
float Vehicle::drive(City& city, unsigned held, RoadVehicle type) {
    if (disabled()) return 0;
    const bool motorcycle = type == RoadVehicle::Motorcycle;
    const int throttle = bool(held & KEY_UP) - bool(held & KEY_DOWN);
    const int turn = bool(held & KEY_RIGHT) - bool(held & KEY_LEFT);
    steering += std::clamp(.48f * turn - steering, -.10f, .10f);
    if (throttle) {
        const bool braking = speed * throttle < 0;
        const float delta = (braking ? 1.7f : throttle > 0 ? .58f : .38f) * throttle;
        const float scale = speedScale();
        speed = std::clamp(speed + delta, (motorcycle ? -5.0f : -12.0f) * scale,
                           (motorcycle ? 38.0f : 32.0f) * scale);
        if (braking && speed * throttle > 0) speed = 0;
    } else {
        speed -= std::clamp(speed, -.26f, .26f);
    }
    if (speed == 0) return 0;

    const float yawScale = motorcycle ? .0056f : .0038f;
    const float maxTurn = motorcycle ? .112f : .088f;
    const float yaw = position.yaw + steering * std::clamp(yawScale * speed, -maxTurn, maxTurn);
    if (advance(city, speed, yaw, type)) {
        city.setPlayer(position);
        return 0;
    }
    const float impact = std::abs(speed);
    speed = 0;
    return impact;
}

int Vehicle::speedKmh() const {
    return std::lround(std::abs(speed) * (60 * 3.6f / 100));
}

unsigned VehicleModel::triangleCount(bool lod) const {
    return bodies[lod].triangles + wheels.size() * tires[lod].triangles + windows[lod].triangles;
}

void VehicleModel::draw(const Vehicle& car, int originX, int originY, unsigned id, bool lod, bool tintedGlass) const {
    const auto& p = car.position;
    glPushMatrix();
    glTranslatef32(std::lround((p.x - originX) * kWorldFixed), std::lround((p.height + 3) * kWorldFixed),
                   std::lround((originY - p.y) * kWorldFixed));
    glRotateYi(dsAngle(-p.yaw));
    glColor(car.tint());
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(id) | POLY_CULL_NONE);
    bodies[lod].draw();
    for (unsigned i = 0; i < wheels.size(); ++i) {
        glPushMatrix();
        const auto center = wheels[i];
        glTranslatef32(center.x, center.y, center.z);
        if (i < 2) glRotateYi(dsAngle(-car.steering));
        glRotateXi(dsAngle(car.roll));
        tires[lod].draw();
        glPopMatrix(1);
    }
    if (windows[lod].triangles) {
        glPolyFmt(POLY_ALPHA(tintedGlass ? 16 : 31) | POLY_ID(id) | POLY_CULL_NONE);
        windows[lod].draw();
    }
    glPopMatrix(1);
}
