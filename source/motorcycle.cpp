#include "motorcycle.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "traffic.hpp"
#include "vehicle-fires.hpp"

namespace {

constexpr float kPi = 3.1415926536f;
constexpr float kWorldFixed = 4096.0f / 3200;

int angle(float radians) {
    return int(radians * (DEGREES_IN_CIRCLE / (2 * kPi)));
}

}  // namespace

bool Motorcycle::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/motorcycle.bin", "rb"), std::fclose);
    char magic[4];
    int textures[2]{};
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MBK1", 4) ||
        std::fread(pivots.data(), sizeof(coast::Point), pivots.size(), file.get()) != pivots.size() ||
        std::fread(seat.data(), sizeof(s16), seat.size(), file.get()) != seat.size() ||
        !glGenTextures(2, textures) ||
        !loadIndexedVehicleTexture(file.get(), textures[0], 64, 64, 256) ||
        !body.readGeometry(file.get(), textures[0]) ||
        !loadIndexedVehicleTexture(file.get(), textures[1], 32, 64, 16) ||
        !wheel.readGeometry(file.get(), textures[1]) || std::fgetc(file.get()) != EOF) return false;
    reset();
    return true;
}

void Motorcycle::reset() {
    bike = {};
    lean = 0;
    placed = mounted = false;
    visual = nullptr;
    variantId = Roster::kNone;
}

bool Motorcycle::assignSpawn(const City& city, const Traffic& traffic, const SpawnMap& spawns, Roster::Id id) {
    if (mounted || burning()) return false;
    if (id == Roster::kNone && placed &&
        streetDistanceSquared(bike.position, city.player()) < 4900 * 4900) return true;
    const auto choice = spawns.nearest(city.player(), Roster::Kind::Bike, 270, 4300, false, id,
        [&](const SpawnMap::Point&, StreetPosition& p, Roster::Id) {
            return city.placeVehicle(p, RoadVehicle::Motorcycle) && !traffic.blocksRoadVehicle(p, 85);
        });
    if (!choice.point) {
        if (id == Roster::kNone) reset();
        return false;
    }
    bike = Vehicle{choice.position};
    lean = 0;
    placed = true;
    variantId = choice.asset;
    return true;
}

bool Motorcycle::aroundBike(const StreetPosition& p, float width, float length) const {
    const auto& parked = bike.position;
    if (std::abs(p.height - parked.height) > 65) return false;
    const float dx = p.x - parked.x, dy = p.y - parked.y;
    const float sine = std::sin(parked.yaw), cosine = std::cos(parked.yaw);
    return std::abs(dx * cosine - dy * sine) <= width &&
           std::abs(dx * sine + dy * cosine) <= length;
}

bool Motorcycle::inReach(const StreetPosition& person) const {
    return placed && !mounted && !bike.disabled() && aroundBike(person, 168, 236);
}

bool Motorcycle::blocksWalker(const StreetPosition& person) const {
    return placed && !mounted && aroundBike(person, 59, 127);
}

bool Motorcycle::mount(City& city) {
    if (city.swimming() || !inReach(city.player())) return false;
    mounted = true;
    city.setPlayer(bike.position);
    return true;
}

bool Motorcycle::dismount(City& city, const Traffic& traffic) {
    for (auto p : {streetOffset(bike.position, -108, -22), streetOffset(bike.position, 108, -22),
                   streetOffset(bike.position, 0, -159), streetOffset(bike.position, 0, 164)}) {
        if (!city.placeOnFoot(p) || traffic.blocksOnFoot(p)) continue;
        park();
        city.setPlayer(p);
        return true;
    }
    return false;
}

void Motorcycle::park() {
    mounted = false;
    bike.speed = bike.steering = lean = 0;
}

float Motorcycle::ride(City& city, const Traffic& traffic, unsigned held) {
    const auto before = bike.position;
    const float oldRoll = bike.roll;
    float impact = bike.drive(city, held, RoadVehicle::Motorcycle);
    const auto front = streetOffset(bike.position, 0, 75);
    if (bike.speed && (traffic.blocksRoadVehicle(bike.position, 53) || traffic.blocksRoadVehicle(front, 42))) {
        impact = std::abs(bike.speed);
        bike.position = before;
        bike.roll = oldRoll;
        bike.speed = 0;
        city.setPlayer(before);
    }
    const float target = .72f * bike.steering * std::min(std::abs(bike.speed) / 18, 1.0f);
    lean += std::clamp(target - lean, -.044f, .044f);
    bike.damageFromImpact(impact);
    return impact;
}

void Motorcycle::collectVehicles(VehicleFires& fires) {
    if (placed) fires.add(bike);
}

bool Motorcycle::visible(const City&, const StreetCamera& camera) {
    distant = !mounted && streetDistanceSquared(bike.position, {camera.x, camera.y}) > 2100 * 2100;
    return visual && placed && (mounted || streetVisible(camera, bike.position, 165, 6200));
}

StreetPosition Motorcycle::rider() const {
    const auto& chair = visual ? visual->riderOffset() : seat;
    const float s = std::sin(lean), c = std::cos(lean);
    auto p = streetOffset(bike.position, chair[0] * c + chair[2] * s, chair[1]);
    p.height += chair[2] * c - chair[0] * s;
    return p;
}

void Motorcycle::draw(int originX, int originY) const {
    const auto& p = bike.position;
    if (visual) {
        visual->draw(p, originX, originY, 45, distant, 0, bike.roll, bike.steering, lean, bike.tint());
        return;
    }
    glPushMatrix();
    glTranslatef32(std::lround((p.x - originX) * kWorldFixed),
                   std::lround((p.height + 1) * kWorldFixed), std::lround((originY - p.y) * kWorldFixed));
    glRotateYi(angle(-p.yaw));
    if (lean) glRotateZi(angle(-lean));
    glColor(bike.tint());
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(45) | POLY_CULL_NONE);
    body.draw();
    for (unsigned i = 0; i < pivots.size(); ++i) {
        glPushMatrix();
        const auto w = pivots[i];
        glTranslatef32(w.x, w.y, w.z);
        if (i == 0) glRotateYi(angle(-bike.steering));
        glRotateXi(angle(bike.roll));
        wheel.draw();
        glPopMatrix(1);
    }
    glPopMatrix(1);
}
