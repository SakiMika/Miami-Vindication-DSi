#include "traffic.hpp"
#include "blast.hpp"
#include "pursuit.hpp"
#include "vehicle-fires.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kPi = 3.1415926536f;
constexpr float square(float n) { return n * n; }
constexpr float kTargetRange = 2000;
constexpr float kAircraftRange = 3700;
constexpr int kAircraftTarget = Traffic::kPeople + Pursuit::kOfficerSlots;
constexpr float kJunctionEntry = 700, kJunctionExit = 460;
constexpr u8 kHidden = 0, kLod = 1, kFull = 2;

float bearing(const StreetPosition& from, const StreetPosition& to) {
    return std::atan2(to.x - from.x, to.y - from.y);
}

float aimDistance(const StreetPosition& from, const StreetPosition& to) {
    return streetDistanceSquared(from, to) + square(from.height - to.height);
}

}  // namespace

bool Traffic::load(const Roads& network, Roster& models, const SpawnMap& locations, Pursuit& police) {
    roads = &network;
    roster = &models;
    spawns = &locations;
    pursuit = &police;
    if (!model.load()) return false;
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/civilians.bin", "rb"), std::fclose);
    char magic[4];
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MCP2", 4)) return false;
    for (auto& model : civilians) if (!model.load(file.get())) return false;
    return std::fgetc(file.get()) == EOF;
}

void Traffic::prepareModels(const StreetCamera& camera) {
    for (auto& slot : cars) slot.visual = slot.driverVisual = nullptr;
    if (driving()) cars[controlled].visual = roster->get(cars[controlled].asset, true);
    for (auto& slot : cars) {
        if (slot.state == InCar::Missing || slot.state == InCar::Player ||
            !streetVisible(camera, slot.car.position, 400, 5700)) continue;
        slot.visual = roster->get(slot.asset);
    }
    for (auto& person : people) {
        person.visual = person.active && streetVisible(camera, person.position, 210, 3100) ?
                        roster->get(person.asset) : nullptr;
    }
    for (auto& slot : cars) {
        if (slot.state == InCar::Driver && streetVisible(camera, slot.car.position, 400, 1980)) {
            slot.driverVisual = roster->get(slot.driver);
        }
    }
}

bool Traffic::placeCar(const City& city, Roster::Id id) {
    if (driving()) return false;
    unsigned available = kParked;
    const auto& player = city.player();
    for (unsigned i = 0; i < kParked; ++i) {
        if (int(i) == retained || cars[i].car.burning()) continue;
        if (cars[i].state == InCar::Missing) { available = i; break; }
        if (available == kParked ||
            streetDistanceSquared(cars[i].car.position, player) > streetDistanceSquared(cars[available].car.position, player)) {
            available = i;
        }
    }
    return available < kParked && parkAtSite(city, available, id);
}

bool Traffic::parkAtSite(const City& city, unsigned index, Roster::Id requested) {
    const auto fits = [&](const SpawnMap::Point& point, StreetPosition& p, Roster::Id) {
        for (unsigned i = 0; i < cars.size(); ++i) {
            if (i != index && cars[i].state != InCar::Missing && cars[i].home == point.source) return false;
        }
        return city.placeVehicle(p) && vehicleRoom(p, index, 130);
    };
    const auto choice = spawns->nearest(city.player(), Roster::Kind::Car, 330, 4700, false, requested, fits);
    if (!choice.point) return false;
    auto& slot = cars[index];
    slot = {Vehicle{choice.position}, InCar::Parked};
    slot.asset = choice.asset;
    slot.home = choice.point->source;
    return true;
}

bool Traffic::placePerson(const City& city, Roster::Id id) {
    for (float offset : {0.0f, 180.0f, -180.0f, 340.0f, -340.0f}) {
        auto p = streetOffset(city.player(), offset, 375);
        if (!city.placeOnFoot(p) || !vehicleRoom(p, cars.size(), 40)) continue;
        if (spawns->districtModel(SpawnMap::District::Pedestrian, Roster::Kind::Person, p, 0, id) == Roster::kNone) continue;
        auto slot = std::find_if(people.begin(), people.begin() + kWalkers, [](const auto& person) {
            return !person.active;
        });
        if (slot == people.begin() + kWalkers) slot = people.begin() + kWalkers - 1;
        *slot = {};
        slot->position = p;
        slot->active = true;
        slot->kind = roster->entry(id).female;
        slot->asset = id;
        slot->wait = 65;
        slot->remaining = 420;
        return true;
    }
    return false;
}

#ifdef SPAWNS_VERIFY
unsigned Traffic::testOriginalParking() const {
    unsigned count = 0;
    for (const auto& slot : cars) {
        if (slot.state != InCar::Parked || slot.taken) continue;
        const auto& pos = slot.car.position;
        const auto site = std::find_if(spawns->points().begin(), spawns->points().end(), [&](const auto& point) {
            const auto source = point.position();
            return slot.home == point.source && source.x == pos.x && source.y == pos.y && source.yaw == pos.yaw;
        });
        if (site != spawns->points().end()) ++count;
    }
    return count;
}
#endif

unsigned Traffic::carFaces(const CarSlot& slot, bool lod) const {
    return slot.visual ? slot.visual->faces(lod) : slot.asset == Roster::kNone ? model.triangleCount(lod) : 0;
}

unsigned Traffic::personFaces(const Person& person, bool lod) const {
    return person.visual ? person.visual->faces(lod) :
           person.asset == Roster::kNone ? civilians[person.kind].triangleCount(lod) : 0;
}

#ifdef LANES_VERIFY
bool Traffic::testPark(const City& city, StreetPosition spot) {
    if (!city.placeVehicle(spot)) return false;
    cars = {};
    cars[0] = {Vehicle{spot}, InCar::Parked};
    controlled = -1;
    retained = 0;
    return true;
}

bool Traffic::testDriver(const City& city, unsigned index, Roads::Id lane, Roads::Id next, float along) {
    auto spot = roads->point(lane, along);
    if (!city.placeVehicle(spot) || !vehicleRoom(spot, index, 145)) return false;
    cars[index] = {Vehicle{spot}, InCar::Driver, index % 2, lane, next};
    return true;
}

bool Traffic::testClearedJunction(unsigned index, Roads::Id lane) const {
    const auto& slot = cars[index];
    return slot.state == InCar::Driver && slot.lane != lane &&
           roads->junctionDistanceSquared(roads->junctionAtEnd(lane), slot.car.position) > square(kJunctionExit);
}

void Traffic::testPosition(unsigned index, volatile s32* out) const {
    const auto& slot = cars[index];
    out[0] = std::lround(slot.car.position.x);
    out[1] = std::lround(slot.car.position.y);
    out[2] = slot.lane;
}
#endif

void Traffic::reset(const City& city) {
    cars = {};
    people = {};
    controlled = retained = -1;
    clearTarget();
    tick = noticeFrames = 0;
    auto start = city.player();
    start.yaw -= 6 * .038f;
    for (unsigned i = 0; i < kParked; ++i) parkAtSite(city, i);
    for (unsigned i = kParked; i < cars.size(); ++i) {
        spawnDriver(city, i, 17 + i * 13);
    }
    const float walkSide[]{-19, 176, -210, 510}, walkAlong[]{121, 630, 1280, 1470};
    for (unsigned i = 0; i < kWalkers; ++i) {
        auto p = streetOffset(start, walkSide[i], walkAlong[i]);
        if (i == 0) p.yaw += kPi / 2;
        if (!city.placeOnFoot(p) || !vehicleRoom(p, cars.size(), 35)) continue;
        auto& person = people[i];
        person.position = p;
        person.asset = spawns->districtModel(SpawnMap::District::Pedestrian, Roster::Kind::Person, p, 11 + i * 9);
        if (person.asset == Roster::kNone) continue;
        person.kind = roster->entry(person.asset).female;
        person.active = true;
        person.wait = i == 0 ? 22 : 0;
        person.remaining = 410 + i * 72;
    }
}

bool Traffic::vehicleRoom(const StreetPosition& point, unsigned ignore, float padding) const {
    for (unsigned i = 0; i < cars.size(); ++i) {
        if (i != ignore && cars[i].state != InCar::Missing && cars[i].car.overlaps(point, padding)) return false;
    }
    return !pursuit->roadObstacle(point, padding);
}

bool Traffic::blocksOnFoot(const StreetPosition& p) const {
    return blocksRoadVehicle(p, 23);
}

bool Traffic::blocksRoadVehicle(const StreetPosition& p, float padding) const {
    return roadObstacle(p, padding) || pursuit->roadObstacle(p, padding);
}

const Vehicle* Traffic::roadObstacle(const StreetPosition& p, float padding) const {
    for (const auto& slot : cars) {
        if (slot.state != InCar::Missing && slot.car.overlaps(p, padding)) return &slot.car;
    }
    return nullptr;
}

int Traffic::closestCar(const StreetPosition& player) const {
    int found = -1;
    float closest = square(381);
    for (unsigned i = 0; i < cars.size(); ++i) {
        if (cars[i].state == InCar::Missing || cars[i].car.disabled() || !cars[i].car.inReach(player)) continue;
        const float dist = streetDistanceSquared(cars[i].car.position, player);
        if (dist < closest) {
            found = i;
            closest = dist;
        }
    }
    return found;
}

bool Traffic::doorSpot(const City& city, unsigned index, StreetPosition& pedestrian) const {
    const auto& p = cars[index].car.position;
    for (auto candidate : {streetOffset(p, -180, 0), streetOffset(p, 180, 0),
                           streetOffset(p, 0, -285), streetOffset(p, 0, 250)}) {
        if (city.placeOnFoot(candidate) && vehicleRoom(candidate, index, 25)) {
            pedestrian = candidate;
            return true;
        }
    }
    return false;
}

bool Traffic::sendDriverAway(const City& city, unsigned index) {
    const auto& slot = cars[index];
    StreetPosition p;
    if (!doorSpot(city, index, p)) return false;
    auto driver = std::find_if(people.begin() + kWalkers, people.end(), [](const Person& n) { return !n.active; });
    if (driver == people.end()) {
        driver = std::max_element(people.begin() + kWalkers, people.end(), [&](const Person& a, const Person& b) {
            return streetDistanceSquared(city.player(), a.position) < streetDistanceSquared(city.player(), b.position);
        });
    }
    if (locked >= 0 && unsigned(locked) < people.size() && driver == people.begin() + locked) clearTarget();
    p.yaw = bearing(slot.car.position, p);
    *driver = {};
    driver->position = p;
    driver->kind = slot.kind;
    driver->asset = slot.driver;
    driver->active = true;
    driver->health = slot.driverHealth;
    driver->fleeing = 170;
    driver->remaining = 680;
    return true;
}

Traffic::CarUse Traffic::useCar(City& city) {
    if (driving()) {
        StreetPosition p;
        if (!doorSpot(city, controlled, p)) return CarUse::None;
        city.setPlayer(p);
        parkControlled(false);
#ifdef CITY_VERIFY
        ++exitCount;
#endif
        return CarUse::Exit;
    }
    const int index = closestCar(city.player());
    if (index < 0) return CarUse::None;
    auto& slot = cars[index];
    if (slot.state == InCar::Driver) {
        if (!sendDriverAway(city, index)) return CarUse::None;
        notice = "Driver ran away";
        noticeFrames = 95;
#ifdef CITY_VERIFY
        ++hijackCount;
#endif
    } else {
        noticeFrames = 0;
    }
    slot.car.speed = slot.car.steering = 0;
    slot.state = InCar::Player;
    clearTarget();
    controlled = index;
    city.setPlayer(slot.car.position);
#ifdef CITY_VERIFY
    ++boardedCount;
#endif
    const bool theft = !slot.taken;
    slot.taken = true;
    return theft ? CarUse::Theft : CarUse::Board;
}

void Traffic::parkControlled(bool retain) {
    if (!driving()) return;
    auto& slot = cars[controlled];
    slot.car.speed = slot.car.steering = 0;
    slot.state = InCar::Parked;
    if (retain) retained = controlled;
    controlled = -1;
    noticeFrames = 0;
}

float Traffic::drive(City& city, unsigned held) {
    auto& car = cars[controlled].car;
    const auto previous = car.position;
    const float oldRoll = car.roll;
    float impact = car.drive(city, held);
    if (!vehicleRoom(car.position, controlled, 164)) {
        impact = std::max(impact, std::abs(car.speed));
        city.setPlayer(previous);
        car.position = previous;
        car.speed = 0;
        car.roll = oldRoll;
    }
    car.damageFromImpact(impact);
    return impact;
}

const StreetPosition* Traffic::combatant(unsigned index) const {
    if (index < people.size()) return people[index].active && people[index].health ? &people[index].position : nullptr;
    return pursuit->officer(index - people.size());
}

bool Traffic::strike(unsigned index, const StreetPosition& from, unsigned policeDamage) {
    if (index >= people.size()) return pursuit->hitOfficer(index - people.size(), policeDamage);
    react(people[index], from);
    return true;
}

const StreetPosition* Traffic::target(const StreetPosition& player) const {
    if (locked < 0 || driving()) return nullptr;
    if (locked == kAircraftTarget) {
        const auto* hull = pursuit->airTarget();
        return hull && aimDistance(player, *hull) <= square(kAircraftRange) ? hull : nullptr;
    }
    const auto* point = combatant(locked);
    return point && streetDistanceSquared(*point, player) <= square(kTargetRange) ? point : nullptr;
}

bool Traffic::toggleTarget(const City& city) {
    if (locked >= 0) {
        clearTarget();
        return false;
    }
    if (driving()) return false;
    const auto& player = city.player();
    if (const auto* hull = pursuit->airTarget(); hull && aimDistance(player, *hull) <= square(kAircraftRange) &&
        std::abs(std::remainder(bearing(player, *hull) - player.yaw, 2 * kPi)) < .37f) {
        auto eye = player;
        eye.height += 115;
        if (!city.projectileBlocked(eye, *hull)) {
            locked = kAircraftTarget;
            return true;
        }
    }
    float best = square(kTargetRange) + 1;
    for (unsigned i = 0; i < people.size() + Pursuit::kOfficerSlots; ++i) {
        const auto* point = combatant(i);
        if (!point) continue;
        const float distance = streetDistanceSquared(*point, player);
        if (distance > square(kTargetRange) || distance >= best || !city.clearSight(player, *point)) continue;
        locked = i;
        best = distance;
    }
    return locked >= 0;
}

void Traffic::react(Person& person, const StreetPosition& player) {
    person.position.yaw = bearing(person.position, player);
    person.hurt = 31;
    person.fleeing = 165;
    person.walking = false;
    person.wait = 0;
    noticeFrames = 75;
}

bool Traffic::shoot(const City& city, const WeaponSpec& weapon) {
    const auto& player = city.player();
    const auto* lockedPoint = target(player);
    if (lockedPoint && locked == kAircraftTarget) {
        auto muzzle = player;
        muzzle.height += 115;
        if (aimDistance(muzzle, *lockedPoint) > square(weapon.range) ||
            city.projectileBlocked(muzzle, *lockedPoint) || weapon.attack == Attack::None) return false;
        const unsigned damage = weapon.pose == WeaponPose::HighRifle ? 4 : weapon.attack == Attack::Spread ? 2 : 1;
        if (!pursuit->hitAircraft(damage)) return false;
        notice = pursuit->airTarget() ? "Police heli hit" : "Police heli down";
#ifdef CITY_VERIFY
        ++targetHits;
#endif
        return true;
    }
    const bool wide = weapon.attack == Attack::Spread || weapon.attack == Attack::Flame;
    const float yaw = lockedPoint ? bearing(player, *lockedPoint) : player.yaw;
    const float spread = weapon.attack == Attack::Flame ? .25f : wide ? .18f : .022f;
    int closest = -1;
    float near = square(weapon.range);
    bool hit = false;
    for (unsigned i = 0; i < people.size() + Pursuit::kOfficerSlots; ++i) {
        const auto* candidate = combatant(i);
        if (!candidate) continue;
        const auto& point = *candidate;
        const float distance = streetDistanceSquared(player, point);
        if (distance > square(weapon.range)) continue;
        if (&point != lockedPoint && std::abs(std::remainder(bearing(player, point) - yaw, 2 * kPi)) >
            spread + std::atan2(38.0f, std::sqrt(distance))) continue;
        if (!city.clearSight(player, point)) continue;
        if (wide) {
            if (strike(i, player, 2)) hit = true;
        } else if (distance <= near) {
            closest = i;
            near = distance;
        }
    }
    if (closest >= 0) hit = strike(closest, player, 2);
    if (hit) notice = "Target hit";
#ifdef CITY_VERIFY
    if (hit) ++targetHits;
#endif
    return hit;
}

bool Traffic::blast(const City& city, const StreetPosition& center, float radius, Attack attack) {
    auto feet = center;
    feet.height -= 23;
    bool hit = false;
    if (const auto* hull = pursuit->airTarget(); hull && aimDistance(center, *hull) <= square(radius) &&
        !city.projectileBlocked(center, *hull)) {
        const unsigned damage = attack == Attack::Rocket && aimDistance(center, *hull) < square(245) ?
                                Pursuit::kAircraftHealth : attack == Attack::Rocket ? 6 : 3;
        hit = pursuit->hitAircraft(damage);
    }
    for (unsigned i = 0; i < people.size() + Pursuit::kOfficerSlots; ++i) {
        const auto* point = combatant(i);
        if (!point || streetDistanceSquared(*point, center) > square(radius) || !city.clearSight(feet, *point)) continue;
        if (strike(i, center, 3)) hit = true;
    }
    if (hit) notice = "Target hit";
#ifdef CITY_VERIFY
    if (hit) ++targetHits;
#endif
    return hit;
}

void Traffic::damageFromBlast(const City& city, const Blast& blast) {
    // A driver who leaves a disabled car should receive the blast only once.
    for (auto& person : people) {
        if (!person.active || !person.health) continue;
        auto torso = person.position;
        torso.height += 108;
        const unsigned damage = blast.damage(city, torso, blast.personPower);
        if (!damage) continue;
        person.health -= std::min(person.health, damage);
        react(person, blast.center);
        notice = "Explosion nearby";
    }
    for (auto& slot : cars) {
        if (slot.state == InCar::Missing) continue;
        slot.car.damageFromBlast(city, blast);
        if (slot.state != InCar::Driver) continue;
        auto torso = slot.car.position;
        torso.height += 109;
        slot.driverHealth -= std::min(slot.driverHealth, blast.damage(city, torso, blast.personPower));
        if (!slot.driverHealth) {
            slot.state = InCar::Parked;
            slot.car.speed = slot.car.steering = 0;
            slot.crossing = Roads::kNone;
        }
    }
    if (!target(city.player())) clearTarget();
}

void Traffic::collectVehicles(VehicleFires& fires) {
    for (auto& slot : cars) {
        if (slot.state != InCar::Missing) fires.add(slot.car);
    }
}

#ifdef VEHICLE_CHAIN_VERIFY
bool Traffic::testStageChain(const City& city, const Blast& blast) {
    cars = {};
    for (unsigned direction = 0; direction < 24; ++direction) {
        auto anchor = blast.center;
        anchor.yaw = bearing(city.player(), blast.center) + direction * (2 * kPi / 24);
        std::array<StreetPosition, 3> sites{
            streetOffset(anchor, 0, 153), streetOffset(anchor, 0, 525), streetOffset(anchor, 0, 896)};
        bool fits = true;
        for (unsigned i = 0; i < sites.size(); ++i) {
            auto& p = sites[i];
            p.yaw = anchor.yaw + kPi / 2;
            if (!city.placeVehicle(p) || pursuit->roadObstacle(p, 110)) {
                fits = false;
                break;
            }
            auto hull = p;
            hull.height += 65;
            const unsigned shock = i ? Blast::fromVehicle(sites[i - 1]).damage(city, hull, 205) :
                                       blast.damage(city, hull, blast.vehiclePower);
            if (shock < 101) {
                fits = false;
                break;
            }
        }
        if (!fits) continue;
        for (unsigned i = 0; i < sites.size(); ++i) {
            cars[i] = {Vehicle{sites[i]}, InCar::Parked};
            cars[i].asset = roster->pick(Roster::Kind::Car, i);
        }
        cars[1].car.damage(18);
        for (const float side : {-1.0f, 1.0f}) {
            auto p = streetOffset(anchor, side * 285, 360);
            if (!city.placeOnFoot(p) || blocksOnFoot(p)) continue;
            auto& person = people[0];
            person = {};
            person.position = p;
            person.asset = roster->pick(Roster::Kind::Person, 0);
            person.kind = roster->entry(person.asset).female;
            person.wait = 150;
            person.active = true;
            break;
        }
        return true;
    }
    return false;
}
#endif

#ifdef CRASH_DAMAGE_VERIFY
void Traffic::testStageCrash(const City& city, const Blast& blast) {
    const auto around = [&](float distance, bool car, unsigned index, StreetPosition& result) {
        constexpr unsigned directions = 16;
        auto origin = blast.center;
        origin.height += 70;
        for (unsigned attempt = 0; attempt < directions; ++attempt) {
            auto anchor = blast.center;
            anchor.yaw += (attempt + (car ? 2 : 0)) * (2 * kPi / directions);
            auto p = streetOffset(anchor, 0, distance);
            if (car ? !city.placeVehicle(p) || !vehicleRoom(p, index, 106) :
                      !city.placeOnFoot(p) || blocksOnFoot(p)) continue;
            if (streetDistanceSquared(p, city.player()) < square(car ? 240 : 65)) continue;
            if (car && std::any_of(people.begin(), people.begin() + kParked, [&](const Person& person) {
                return person.active && Vehicle{p}.overlaps(person.position, 15);
            })) continue;
            auto sample = p;
            sample.height += car ? 65 : 108;
            if (city.projectileBlocked(origin, sample)) continue;
            result = p;
            return true;
        }
        return false;
    };
    for (unsigned i = 0; i < kParked; ++i) cars[i] = {};
    constexpr float carDistances[]{164, 640, 1195};
    constexpr float personDistances[]{95, 620, 1145};
    for (unsigned i = 0; i < std::size(personDistances); ++i) {
        auto& person = people[i];
        person = {};
        const bool placed = around(personDistances[i], false, cars.size(), person.position) ||
                            (i == 0 && (around(195, false, cars.size(), person.position) ||
                                        around(300, false, cars.size(), person.position)));
        if (!placed) continue;
        person.asset = roster->pick(Roster::Kind::Person, i);
        person.kind = roster->entry(person.asset).female;
        person.active = true;
    }
    for (unsigned i = 0; i < kParked; ++i) {
        StreetPosition p;
        if (!around(carDistances[i], true, i, p)) continue;
        cars[i] = {Vehicle{p}, InCar::Parked};
        cars[i].asset = roster->pick(Roster::Kind::Car, i);
    }
}

void Traffic::testCrashHealth(volatile s32* result) const {
    for (unsigned i = 0; i < kParked; ++i) {
        result[i] = people[i].active ? int(people[i].health) : -1;
        result[kParked + i] = cars[i].state != InCar::Missing ? int(cars[i].car.health()) : -1;
    }
}
#endif

bool Traffic::punch(const City& city, float facing) {
    const auto& player = city.player();
    int nearest = -1;
    float score = square(153);
    for (unsigned i = 0; i < people.size() + Pursuit::kOfficerSlots; ++i) {
        if (locked >= 0 && int(i) != locked) continue;
        const auto* point = combatant(i);
        if (!point || (i < people.size() && people[i].hurt) || std::abs(point->height - player.height) > 65) continue;
        const float dist = streetDistanceSquared(player, *point);
        if (dist >= score || std::abs(std::remainder(bearing(player, *point) - facing, 2 * kPi)) > .85f ||
            !city.clearSight(player, *point)) continue;
        nearest = i;
        score = dist;
    }
    if (nearest < 0 || !strike(nearest, player, 1)) return false;
    notice = "Pedestrian hit";
#ifdef CITY_VERIFY
    ++hitCount;
#endif
    return true;
}

void Traffic::advancePerson(const City& city, Person& person) {
    if (!person.health) {
        if (!person.hurt || !--person.hurt) person.active = false;
        return;
    }
    if (person.hurt) {
        if (--person.hurt == 0) {
            person.position.yaw += kPi;
            person.remaining = 560;
        }
        return;
    }
    person.walking = false;
    if (person.wait) {
        --person.wait;
        return;
    }
    const float stride = person.fleeing ? 5.4f : 1.85f + .25f * person.kind;
    if (person.fleeing) --person.fleeing;
    if (person.remaining <= 0) {
        person.position.yaw += (tick & 4) ? 1.12f : -1.22f;
        person.remaining = 360 + tick % 230;
    }
    auto p = streetOffset(person.position, 0, stride);
    if (!city.placeOnFoot(p) || !vehicleRoom(p, cars.size(), 27)) {
        person.position.yaw += 1.38f;
        person.wait = 9;
        return;
    }
    person.position = p;
    person.stride = std::fmod(person.stride + stride, 122.0f);
    person.remaining -= stride;
    person.walking = true;
}

bool Traffic::spawnDriver(const City& city, unsigned index, unsigned salt) {
    const auto& player = city.player();
    for (unsigned attempt = 0; attempt < 5; ++attempt) {
        auto anchor = player;
        anchor.yaw += (int((salt + attempt * 7) % 25) - 12) * .25f;
        auto probe = streetOffset(anchor, 0, 1080 + (salt + 419 * attempt) % 1950);
        if ((index + attempt) & 1) probe.yaw += kPi;
        const auto match = roads->nearest(probe, 1450, true);
        if (match.lane == Roads::kNone) continue;
        const auto next = roads->next(match.lane, salt);
        const float clearance = roads->junctionAtEnd(match.lane) == Roads::kNone ? 120 : kJunctionEntry;
        if (next == Roads::kNone || roads->lane(match.lane).length - match.along < clearance) continue;
        auto p = roads->point(match.lane, match.along);
        const float distance = streetDistanceSquared(player, p);
        if (distance < square(850) || distance > square(3900) || !vehicleRoom(p, index, 250) ||
            !city.placeVehicle(p)) continue;
        auto forward = streetOffset(p, 0, 260);
        if (!city.placeVehicle(forward)) continue;
        const auto asset = spawns->districtModel(SpawnMap::District::Road, Roster::Kind::Car, p, salt + attempt * 13);
        if (asset == Roster::kNone) continue;
        cars[index] = {Vehicle{p}, InCar::Driver, salt % 2, match.lane, next};
        auto& slot = cars[index];
        slot.asset = asset;
        slot.driver = spawns->districtModel(SpawnMap::District::Pedestrian, Roster::Kind::Person, p, salt * 7 + index);
        if (slot.driver != Roster::kNone) slot.kind = roster->entry(slot.driver).female;
        return true;
    }
    return false;
}

void Traffic::advanceCar(const City& city, unsigned index) {
    auto& slot = cars[index];
    auto& car = slot.car;
    if (car.disabled()) {
        slot.crossing = Roads::kNone;
        if (sendDriverAway(city, index)) slot.state = InCar::Parked;
        return;
    }
    if (slot.next != Roads::kNone && roads->reached(slot.lane, slot.next, car.position)) {
#ifdef CITY_VERIFY
        ++laneChanges;
        if (roads->junctionAtEnd(slot.lane) != Roads::kNone &&
            std::abs(std::remainder(roads->lane(slot.next).yaw - roads->lane(slot.lane).yaw, 2 * kPi)) > .38f) {
            ++junctionTurns;
        }
#endif
        slot.lane = slot.next;
        slot.next = roads->next(slot.lane, tick + index * 31);
    }
    const auto aim = roads->aim(slot.lane, slot.next, car.position, 370);
    const float angle = std::remainder(bearing(car.position, aim) - car.position.yaw, 2 * kPi);
    const float remaining = roads->lane(slot.lane).length - roads->along(slot.lane, car.position);
    const auto junction = roads->junctionAtEnd(slot.lane);
    const bool entering = slot.next != Roads::kNone && junction != Roads::kNone && remaining < kJunctionEntry;
    // Keep the crossing clear until the car already entering has left it behind.
    if (entering && std::any_of(cars.begin(), cars.end(), [&](const CarSlot& other) {
        return &other != &slot && other.crossing == junction;
    })) {
        car.speed = car.steering = 0;
#ifdef CITY_VERIFY
        ++junctionWaits;
#endif
        return;
    }
    const float desired = slot.next == Roads::kNone && remaining < 150 ? 0 :
                          std::clamp(15.0f - std::abs(angle) * 9, 4.0f, 15.0f) * car.speedScale();
    const float speed = car.speed + std::clamp(desired - car.speed, -2.5f, 1.0f);
    const float turn = std::clamp(angle, -.105f, .105f);
    auto probe = car;
    probe.position.yaw += turn;
    probe.position = streetOffset(probe.position, 0, 2 * speed + 88);
    if (desired && vehicleRoom(probe.position, index, 146) &&
        (driving() || !probe.overlaps(city.player(), 62)) &&
        car.advance(city, 2 * speed, probe.position.yaw)) {
        if (entering && slot.crossing == Roads::kNone) slot.crossing = junction;
        car.speed = speed;
        car.steering = turn * 4;
        slot.blocked = 0;
#ifdef CITY_VERIFY
        ++laneSamples;
#endif
    } else {
        car.speed = 0;
        if (++slot.blocked >= 150 && streetDistanceSquared(car.position, city.player()) > square(2950)) {
            slot.state = InCar::Missing;
        }
    }
}

void Traffic::populate(const City& city) {
    // One spawn probe per update, only using collision from resident NitroFS cells.
    const unsigned slot = (tick / 4) % (kCars + kWalkers);
    const unsigned salt = (tick / 32) * 37 + slot * 13 + city.sectorNumber() * 29;
    const auto& player = city.player();
    auto start = player;
    start.yaw += (int(salt % 21) - 10) * .16f;
    auto point = streetOffset(start, 0, 1100 + salt % 1000);
    point.yaw = player.yaw + (salt % 3 == 0 ? kPi : (int(salt % 7) - 3) * .19f);
    if (slot < kParked) {
        if (cars[slot].state == InCar::Missing) parkAtSite(city, slot);
    } else if (slot < kCars) {
        if (cars[slot].state != InCar::Missing || !spawnDriver(city, slot, salt)) return;
#ifdef CITY_VERIFY
        ++driverRespawns;
#endif
    } else {
        auto& person = people[slot - kCars];
        if (person.active || !city.placeOnFoot(point) || !vehicleRoom(point, kCars, 65)) return;
        const auto asset = spawns->districtModel(SpawnMap::District::Pedestrian, Roster::Kind::Person, point, salt);
        if (asset == Roster::kNone) return;
        person = {};
        person.position = point;
        person.active = true;
        person.asset = asset;
        person.kind = roster->entry(person.asset).female;
        person.remaining = 300 + salt % 550;
#ifdef CITY_VERIFY
        ++civilianRespawns;
#endif
    }
}

void Traffic::update(const City& city) {
    ++tick;
    if (noticeFrames) --noticeFrames;
#ifdef CITY_VERIFY
    movingCars = movingPeople = 0;
#endif
    for (auto& slot : cars) {
        if (slot.crossing == Roads::kNone) continue;
        const float distance = roads->junctionDistanceSquared(slot.crossing, slot.car.position);
        if (slot.state != InCar::Driver ||
            (roads->junctionAtEnd(slot.lane) != slot.crossing && distance > square(kJunctionExit)) ||
            (slot.blocked > 45 && distance > square(405))) slot.crossing = Roads::kNone;
    }
    for (unsigned i = 0; i < cars.size(); ++i) {
        auto& slot = cars[i];
        if (slot.state == InCar::Missing || slot.state == InCar::Player) continue;
        if (streetDistanceSquared(slot.car.position, city.player()) > square(5950)) {
            if (int(i) != retained && !slot.car.burning()) {
                slot.state = InCar::Missing;
                slot.crossing = Roads::kNone;
            }
            continue;
        }
        if (slot.state != InCar::Driver) continue;
        if ((tick + i) % 2 == 0) advanceCar(city, i);
#ifdef CITY_VERIFY
        if (slot.car.speed > 0) ++movingCars;
#endif
    }
    for (unsigned i = 0; i < people.size(); ++i) {
        auto& person = people[i];
        if (!person.active) continue;
        if (streetDistanceSquared(person.position, city.player()) > square(3600) ||
            (i >= kWalkers && !person.fleeing && !person.hurt)) {
            person.active = false;
            continue;
        }
        advancePerson(city, person);
#ifdef CITY_VERIFY
        if (person.walking) ++movingPeople;
#endif
    }
    if (!target(city.player())) clearTarget();
    if (tick % 4 == 0) populate(city);
}

unsigned Traffic::Person::pose() const {
    if (hurt) return CivilianModel::kWalkFrames + (31 - hurt) * CivilianModel::kHitFrames / 31;
    if (!walking) return CivilianModel::kIdlePose;
    return unsigned(stride * CivilianModel::kWalkFrames / 122) % CivilianModel::kWalkFrames;
}

const char* Traffic::prompt(const StreetPosition& player) const {
    if (noticeFrames) return notice;
    if (driving()) return "";
    const int nearby = closestCar(player);
    if (nearby >= 0) return cars[nearby].state == InCar::Driver ? "X TAKE OCCUPIED CAR" : "X TAKE PARKED CAR";
    return "";
}

Traffic::DrawPlan Traffic::plan(const StreetCamera& camera, unsigned budget) const {
    DrawPlan result;
    if (driving()) {
        const unsigned fullCar = carFaces(cars[controlled], false);
        result.cars[controlled] = fullCar ? kFull : kHidden;
        result.carFaces = fullCar;
        ++result.carCount;
        budget -= std::min(budget, fullCar);
    }
    struct Candidate { float dist; unsigned index; bool car; };
    std::array<Candidate, kCars + kPeople> queue;
    unsigned count = 0;
    const auto dist = [&](const StreetPosition& p) {
        return square(camera.x - p.x) + square(camera.y - p.y);
    };
    for (unsigned i = 0; i < people.size(); ++i) {
        const auto& p = people[i];
        if (p.active && streetVisible(camera, p.position, 210, 3100)) {
            queue[count++] = {int(i) == locked ? -1.0f : dist(p.position), i, false};
        }
    }
    for (unsigned i = 0; i < cars.size(); ++i) {
        const auto& slot = cars[i];
        if (slot.state == InCar::Missing || slot.state == InCar::Player) continue;
        if (streetVisible(camera, slot.car.position, 370, 5700)) queue[count++] = {dist(slot.car.position), i, true};
    }
    std::sort(queue.begin(), queue.begin() + count, [](const auto& a, const auto& b) { return a.dist < b.dist; });
    for (unsigned j = 0; j < count; ++j) {
        const auto item = queue[j];
        const unsigned i = item.index;
        const unsigned faces = item.car ? carFaces(cars[i], true) : personFaces(people[i], true);
        if (!faces || faces > budget) continue;
        budget -= faces;
        if (item.car) {
            result.cars[i] = kLod;
            result.carFaces += faces;
            ++result.carCount;
            if (cars[i].state == InCar::Driver && item.dist < square(1980)) {
                const auto& slot = cars[i];
                const unsigned seat = slot.driverVisual ? slot.driverVisual->driverFaces() :
                                      civilians[slot.kind].driverTriangles();
                if (seat && seat <= budget) {
                    budget -= seat;
                    result.personFaces += seat;
                    result.drivers[i] = 1;
                    ++result.driverCount;
                }
            }
        } else {
            result.people[i] = kLod;
            result.personFaces += faces;
            ++result.pedestrianCount;
        }
    }
    for (unsigned j = 0; j < count; ++j) {
        const auto [distance, i, car] = queue[j];
        if (car) {
            if (!result.cars[i] || distance > square(1980)) continue;
            const unsigned lowCar = carFaces(cars[i], true), fullCar = carFaces(cars[i], false);
            if (distance < square(1250) && fullCar - lowCar <= budget) {
                budget -= fullCar - lowCar;
                result.carFaces += fullCar - lowCar;
                result.cars[i] = kFull;
            }
        } else if (result.people[i] && distance < square(1250)) {
            const unsigned extra = personFaces(people[i], false) - personFaces(people[i], true);
            if (extra <= budget) {
                budget -= extra;
                result.personFaces += extra;
                result.people[i] = kFull;
            }
        }
    }
    return result;
}

void Traffic::draw(const DrawPlan& plan, int originX, int originY) const {
    for (unsigned i = 0; i < cars.size(); ++i) {
        if (plan.cars[i] == kHidden) continue;
        const auto& slot = cars[i];
        if (plan.drivers[i]) {
            if (slot.driverVisual) {
                const std::array<s16, 3> defaultSeat{29, 23, 103};
                const auto& seat = slot.visual ? slot.visual->riderOffset() : defaultSeat;
                auto p = streetOffset(slot.car.position, seat[0], seat[1]);
                p.height += seat[2];
                slot.driverVisual->drawDriver(p, originX, originY);
            } else {
                civilians[slot.kind].drawDriver(slot.car.position, originX, originY);
            }
        }
        if (slot.visual) slot.visual->draw(slot.car.position, originX, originY, 49 + i, plan.cars[i] == kLod, 0,
                                           slot.car.roll, slot.car.steering, 0, slot.car.tint());
        else model.draw(slot.car, originX, originY, 49 + i, plan.cars[i] == kLod, plan.drivers[i]);
    }
    for (unsigned i = 0; i < people.size(); ++i) {
        if (plan.people[i] == kHidden) continue;
        const auto& p = people[i];
        if (p.visual) p.visual->draw(p.position, originX, originY, 56, plan.people[i] == kLod, p.pose());
        else civilians[p.kind].draw(p.position, originX, originY, plan.people[i] == kLod, p.pose());
    }
}

#ifdef CITY_VERIFY
#ifdef ROSTER_VERIFY
const StreetPosition* Traffic::testPlacedCar(Roster::Id id) const {
    for (const auto& slot : cars) if (slot.asset == id && slot.state == InCar::Parked) return &slot.car.position;
    return nullptr;
}

unsigned Traffic::testVisibleCars(const DrawPlan& plan) const {
    unsigned count = 0;
    for (unsigned i = 0; i < cars.size(); ++i) if (cars[i].visual && plan.cars[i]) ++count;
    return count;
}

unsigned Traffic::testVisiblePeople(const DrawPlan& plan) const {
    unsigned count = 0;
    for (unsigned i = 0; i < people.size(); ++i) if (people[i].visual && plan.people[i]) ++count;
    return count;
}
#endif
unsigned Traffic::fleeingDrivers() const {
    return std::count_if(people.begin() + kWalkers, people.end(), [](const Person& person) {
        return person.active && person.fleeing;
    });
}
#endif
