#include "helicopter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kPi = 3.1415926536f;
constexpr float kWorldFixed = 4096.0f / 3200;
constexpr float kCeiling = 10400;

}  // namespace

bool Helicopter::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/helicopter.bin", "rb"), std::fclose);
    char magic[4];
    int texture = 0;
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MHL1", 4) ||
        std::fread(pivots.data(), 6, pivots.size(), file.get()) != pivots.size() ||
        std::fread(seat.data(), sizeof(s16), seat.size(), file.get()) != seat.size() ||
        !glGenTextures(1, &texture) || !loadIndexedVehicleTexture(file.get(), texture, 64, 128, 256) ||
        !body.readGeometry(file.get(), texture) || !rotor.readGeometry(file.get(), texture) ||
        !tailRotor.readGeometry(file.get(), texture) || std::fgetc(file.get()) != EOF) return false;
    reset();
    return true;
}

void Helicopter::reset() {
    position = {-1600, 0, 0, -kPi / 2};
    forward = vertical = 0;
    blades = 2200;
    placed = piloted = false;
    grounded = true;
}

bool Helicopter::fit(const City& city, StreetPosition& location, float ceiling, bool& onGround) const {
    float lowest = kCeiling, highest = -32768;
    bool dry = true;
    for (const auto& skid : {streetOffset(location, -67, 95), streetOffset(location, 67, 95),
                            streetOffset(location, -67, -120), streetOffset(location, 67, -120)}) {
        float level;
        bool solid;
        if (!city.aircraftFloor(skid, ceiling, level, solid)) return false;
        lowest = std::min(lowest, level);
        highest = std::max(highest, level);
        dry &= solid;
    }
    location.height = std::max(location.height, highest);
    onGround = dry && highest - lowest <= 42 && location.height - highest <= 1.5f;

    const auto nose = streetOffset(location, 0, 172);
    const auto tail = streetOffset(location, 0, -476);
    return city.aircraftClear(location, 38, 116) && city.aircraftClear(nose, 132, 100) &&
           city.aircraftClear(location, 249, 367) && city.aircraftClear(tail, 242, 103);
}

bool Helicopter::settleOnPad(const City& city) {
    if (placed) return true;
    auto pad = position;
    pad.height -= 25;
    bool onGround;
    if (!fit(city, pad, position.height + 45, onGround) || !onGround) return false;
    position = pad;
    placed = true;
    return true;
}

bool Helicopter::aroundCabin(const StreetPosition& p, float width, float length) const {
    const float dx = p.x - position.x, dy = p.y - position.y;
    if (std::abs(p.height - position.height) > 85) return false;
    const float sine = std::sin(position.yaw), cosine = std::cos(position.yaw);
    return std::abs(dx * cosine - dy * sine) <= width &&
           std::abs(dx * sine + dy * cosine) <= length;
}

bool Helicopter::inReach(const StreetPosition& person) const {
    return !piloted && aroundCabin(person, 288, 368);
}

bool Helicopter::blocksWalker(const StreetPosition& person) const {
    return placed && !piloted && aroundCabin(person, 112, 258);
}

bool Helicopter::board(City& city) {
    if (city.swimming() || !inReach(city.player()) || !settleOnPad(city)) return false;
    piloted = true;
    city.setPlayer(position);
    return true;
}

bool Helicopter::disembark(City& city) {
    if (!grounded || std::abs(forward) > 1 || std::abs(vertical) > 1) return false;
    for (auto person : {streetOffset(position, -168, 80), streetOffset(position, 168, 80),
                        streetOffset(position, 0, 309)}) {
        if (!city.placeOnFoot(person)) continue;
        piloted = false;
        forward = vertical = 0;
        city.setPlayer(person);
        return true;
    }
    return false;
}

void Helicopter::fly(City& city, unsigned held) {
    blades = (blades + 1720) & 32767;
    const int climb = bool(held & KEY_B) - bool(held & KEY_Y);
    const int throttle = bool(held & KEY_UP) - bool(held & KEY_DOWN);
    const int turn = bool(held & KEY_RIGHT) - bool(held & KEY_LEFT);
    const float targetVertical = climb > 0 ? 18.0f : climb < 0 ? -16.0f : 0.0f;
    const float targetForward = grounded ? 0.0f : throttle > 0 ? 38.0f : throttle < 0 ? -22.0f : 0.0f;
    vertical += std::clamp(targetVertical - vertical, -.85f, .85f);
    forward += std::clamp(targetForward - forward, -1.05f, 1.05f);
    if (!vertical && !forward && (!turn || grounded)) return;

    auto heading = position;
    heading.height = std::min(heading.height + vertical, kCeiling);
    if (!grounded) heading.yaw = std::remainder(heading.yaw + turn * .030f, 2 * kPi);
    auto next = streetOffset(heading, 0, forward);
    const float ceiling = std::max(next.height, position.height) + 14;
    bool nextGrounded;
    if (!fit(city, next, ceiling, nextGrounded)) {
        forward = 0;
        next = position;
        next.height = heading.height;
        if (!fit(city, next, ceiling, nextGrounded)) {
            vertical = 0;
            return;
        }
    }
    if (nextGrounded || next.height > heading.height + .01f || next.height >= kCeiling) vertical = 0;
    if (nextGrounded) forward = 0;
    position = next;
    grounded = nextGrounded;
    city.setPlayer(position);
}

bool Helicopter::visible(const City& city, const StreetCamera& camera) {
    return piloted || (streetVisible(camera, position, 650, 12300) && settleOnPad(city));
}

StreetPosition Helicopter::rider() const {
    auto p = streetOffset(position, seat[0], seat[1]);
    p.height += seat[2];
    return p;
}

int Helicopter::altitudeMeters() const {
    return std::lround(position.height / 100.0f);
}

unsigned Helicopter::triangleCount() const {
    return body.triangles + rotor.triangles + tailRotor.triangles;
}

void Helicopter::draw(int originX, int originY) const {
    glPushMatrix();
    glTranslatef32(std::lround((position.x - originX) * kWorldFixed),
                   std::lround((position.height + 1) * kWorldFixed),
                   std::lround((originY - position.y) * kWorldFixed));
    glRotateYi(int(-position.yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(46) | POLY_CULL_NONE);
    body.draw();
    glPushMatrix();
    const auto mast = pivots[0];
    glTranslatef32(mast.x, mast.y, mast.z);
    glRotateYi(blades);
    rotor.draw();
    glPopMatrix(1);
    const auto tail = pivots[1];
    glTranslatef32(tail.x, tail.y, tail.z);
    glRotateXi((blades * 3) & 32767);
    tailRotor.draw();
    glPopMatrix(1);
}
