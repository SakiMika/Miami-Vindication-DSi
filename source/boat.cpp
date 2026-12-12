#include "boat.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kPi = 3.1415926536f;
constexpr float kWorldFixed = 4096.0f / 3200;

}  // namespace

bool Boat::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/speedboat.bin", "rb"), std::fclose);
    char magic[4];
    int texture = 0;
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MBO1", 4) ||
        std::fread(seat.data(), sizeof(s16), seat.size(), file.get()) != seat.size() ||
        !glGenTextures(1, &texture) || !loadIndexedVehicleTexture(file.get(), texture, 64, 128, 256) ||
        !hull.readGeometry(file.get(), texture) || std::fgetc(file.get()) != EOF) return false;
    reset();
    return true;
}

void Boat::reset() {
    position = {};
    speed = rudder = 0;
    boarded = placed = false;
    halfLength = 466;
    variantId = Roster::kNone;
    visual = nullptr;
}

bool Boat::assignSpawn(const City& city, const SpawnMap& spawns, Roster::Id id) {
    if (boarded) return false;
    if (id == Roster::kNone && placed &&
        streetDistanceSquared(position, city.player()) < 6100 * 6100) return true;
    const auto choice = spawns.nearest(city.player(), Roster::Kind::Boat, 500, 5500, false, id,
        [&](const SpawnMap::Point&, StreetPosition& p, Roster::Id) {
            return city.placeOnWater(p, 90);
        });
    if (!choice.point) {
        if (id == Roster::kNone) reset();
        return false;
    }
    position = choice.position;
    variantId = choice.asset;
    placed = true;
    speed = rudder = 0;
    return true;
}

void Boat::appearance(const Roster::Model* model) {
    visual = model;
    if (model) halfLength = std::clamp(model->radius() * .88f, 105.0f, 710.0f);
}

bool Boat::aroundHull(const StreetPosition& point, float side, float length) const {
    const float dx = point.x - position.x, dy = point.y - position.y;
    const float sine = std::sin(position.yaw), cosine = std::cos(position.yaw);
    return std::abs(dx * cosine - dy * sine) <= side && std::abs(dx * sine + dy * cosine) <= length;
}

bool Boat::inReach(const StreetPosition& swimmer) const {
    return placed && !boarded && std::abs(swimmer.height - position.height) < 150 &&
           aroundHull(swimmer, 268, halfLength + 144);
}

bool Boat::blocksSwimmer(const StreetPosition& swimmer) const {
    return placed && !boarded && std::abs(swimmer.height - position.height) < 100 &&
           aroundHull(swimmer, 133, halfLength + 18);
}

bool Boat::placeHull(const City& city, StreetPosition& candidate) const {
    if (!city.placeOnWater(candidate, 116)) return false;
    for (float longitudinal : {-halfLength * .78f, halfLength * .78f}) {
        auto edge = streetOffset(candidate, 0, longitudinal);
        if (!city.placeOnWater(edge, 108)) return false;
    }
    for (float lateral : {-95.0f, 95.0f}) {
        auto edge = streetOffset(candidate, lateral, 0);
        if (!city.placeOnWater(edge, 29)) return false;
    }
    return true;
}

bool Boat::board(City& city) {
    if (!city.swimming() || !inReach(city.player())) return false;
    auto ready = position;
    if (!placeHull(city, ready)) return false;
    position = ready;
    boarded = true;
    city.setWaterPlayer(position, false);
    return true;
}

bool Boat::disembark(City& city) {
    const auto& chair = visual ? visual->riderOffset() : seat;
    for (auto swimmer : {streetOffset(position, -205, chair[1]), streetOffset(position, 205, chair[1]),
                         streetOffset(position, 0, -halfLength - 91)}) {
        if (!city.placeOnWater(swimmer, 26)) continue;
        city.setWaterPlayer(swimmer, true);
        abandon();
        return true;
    }
    return false;
}

void Boat::drive(City& city, unsigned held) {
    const int throttle = bool(held & KEY_UP) - bool(held & KEY_DOWN);
    const int turn = bool(held & KEY_RIGHT) - bool(held & KEY_LEFT);
    rudder += std::clamp(float(turn) - rudder, -.12f, .12f);
    if (throttle) {
        const bool braking = speed * throttle < 0;
        const float delta = (braking ? 1.8f : throttle > 0 ? .69f : .41f) * throttle;
        speed = std::clamp(speed + delta, -13.0f, 36.0f);
        if (braking && speed * throttle > 0) speed = 0;
    } else {
        speed -= std::clamp(speed, -.24f, .24f);
    }
    if (!speed) return;
    auto heading = position;
    heading.yaw = std::remainder(heading.yaw + rudder * speed * .00128f, 2 * kPi);
    auto next = streetOffset(heading, 0, speed);
    if (!placeHull(city, next)) {
        speed = 0;
        return;
    }
    position = next;
    city.setWaterPlayer(position, false);
}

bool Boat::visible(const City& city, const StreetCamera& camera) {
    distant = !boarded && streetDistanceSquared(position, {camera.x, camera.y}) > 2700 * 2700;
    return visual && placed && (boarded || (streetVisible(camera, position, 580, 11500) && city.placeOnWater(position, 24)));
}

bool Boat::moving() const {
    return std::abs(speed) > .75f;
}

int Boat::speedKmh() const {
    return std::lround(std::abs(speed) * 2.16f);
}

float Boat::bob(unsigned frame) const {
    return 3.5f * std::sin(frame * .075f);
}

StreetPosition Boat::rider(unsigned frame) const {
    const auto& chair = visual ? visual->riderOffset() : seat;
    auto pose = streetOffset(position, chair[0], chair[1]);
    pose.height += chair[2] + bob(frame);
    return pose;
}

StreetPosition Boat::wake() const {
    auto movingDirection = position;
    if (reversing()) movingDirection.yaw += kPi;
    return streetOffset(movingDirection, 0, -halfLength - 24);
}

void Boat::draw(int originX, int originY, unsigned frame) const {
    if (visual) {
        auto p = position;
        p.height += bob(frame);
        visual->draw(p, originX, originY, 48, distant, 0, frame * .21f);
        return;
    }
    glPushMatrix();
    glTranslatef32(std::lround((position.x - originX) * kWorldFixed),
                   std::lround((position.height + bob(frame)) * kWorldFixed),
                   std::lround((originY - position.y) * kWorldFixed));
    glRotateYi(int(-position.yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(48) | POLY_CULL_NONE);
    hull.draw();
    glPopMatrix(1);
}
