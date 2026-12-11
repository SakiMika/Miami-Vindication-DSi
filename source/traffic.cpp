#include "traffic.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kPi = 3.1415926536f;
constexpr float square(float n) { return n * n; }
constexpr float kTargetRange = 2000;
constexpr u8 kHidden = 0, kLod = 1, kFull = 2;

float bearing(const StreetPosition& from, const StreetPosition& to) {
    return std::atan2(to.x - from.x, to.y - from.y);
}

}  // namespace

bool Traffic::load() {
    if (!model.load()) return false;
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/civilians.bin", "rb"), std::fclose);
    char magic[4];
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MCP2", 4)) return false;
    for (auto& model : civilians) if (!model.load(file.get())) return false;
    return std::fgetc(file.get()) == EOF;
}

void Traffic::reset(const City& city) {
    cars = {};
    people = {};
    controlled = -1;
    clearTarget();
    tick = noticeFrames = 0;
    auto start = city.player();
    start.yaw -= 6 * .038f;
    for (float distance : {510.0f, 720.0f, 880.0f}) {
        auto p = streetOffset(start, 0, distance);
        if (city.placeVehicle(p)) {
            cars[0].car.position = p;
            cars[0].state = InCar::Parked;
            break;
        }
    }
    const float lane[]{315, -385, 422}, along[]{880, 1680, 2460};
    for (unsigned i = 1; i < cars.size(); ++i) {
        auto p = streetOffset(start, lane[i - 1], along[i - 1]);
        if (i == 1) p.yaw += kPi;
        if (!city.placeVehicle(p) || !vehicleRoom(p, i, 165)) continue;
        cars[i] = {Vehicle{p}, InCar::Driver, i % 2, 1800.0f + i * 275, 0};
    }
    const float walkSide[]{-19, 176, -210, 510}, walkAlong[]{121, 630, 1280, 1470};
    for (unsigned i = 0; i < kWalkers; ++i) {
        auto p = streetOffset(start, walkSide[i], walkAlong[i]);
        if (i == 0) p.yaw += kPi / 2;
        if (!city.placeOnFoot(p) || !vehicleRoom(p, cars.size(), 35)) continue;
        auto& person = people[i];
        person.position = p;
        person.kind = i % 2;
        person.active = true;
        person.wait = i == 0 ? 22 : 0;
        person.remaining = 410 + i * 72;
    }
}

bool Traffic::vehicleRoom(const StreetPosition& point, unsigned ignore, float padding) const {
    for (unsigned i = 0; i < cars.size(); ++i) {
        if (i != ignore && cars[i].state != InCar::Missing && cars[i].car.overlaps(point, padding)) return false;
    }
    return true;
}

bool Traffic::blocksOnFoot(const StreetPosition& p) const {
    return blocksRoadVehicle(p, 23);
}

bool Traffic::blocksRoadVehicle(const StreetPosition& p, float padding) const {
    return !vehicleRoom(p, cars.size(), padding);
}

int Traffic::closestCar(const StreetPosition& player) const {
    int found = -1;
    float closest = square(381);
    for (unsigned i = 0; i < cars.size(); ++i) {
        if (cars[i].state == InCar::Missing || !cars[i].car.inReach(player)) continue;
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
    if (locked >= 0 && driver == people.begin() + locked) clearTarget();
    p.yaw = bearing(slot.car.position, p);
    *driver = {};
    driver->position = p;
    driver->kind = slot.kind;
    driver->active = true;
    driver->fleeing = 170;
    driver->remaining = 680;
    return true;
}

Traffic::CarUse Traffic::useCar(City& city) {
    if (driving()) {
        auto& slot = cars[controlled];
        StreetPosition p;
        if (!doorSpot(city, controlled, p)) return CarUse::None;
        city.setPlayer(p);
        slot.car.speed = slot.car.steering = 0;
        slot.state = InCar::Parked;
        controlled = -1;
        noticeFrames = 0;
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
    return impact;
}

const StreetPosition* Traffic::target(const StreetPosition& player) const {
    if (locked < 0 || driving()) return nullptr;
    const auto& person = people[locked];
    if (!person.active || streetDistanceSquared(person.position, player) > square(kTargetRange)) return nullptr;
    return &person.position;
}

bool Traffic::toggleTarget(const City& city) {
    if (locked >= 0) {
        clearTarget();
        return false;
    }
    if (driving()) return false;
    const auto& player = city.player();
    float best = square(kTargetRange) + 1;
    for (unsigned i = 0; i < people.size(); ++i) {
        const auto& p = people[i];
        const float distance = streetDistanceSquared(p.position, player);
        if (!p.active || distance > square(kTargetRange) || distance >= best ||
            !city.clearSight(player, p.position)) continue;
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

bool Traffic::hitTarget(const City& city) {
    const auto* point = target(city.player());
    if (!point || !city.clearSight(city.player(), *point)) return false;
    react(people[locked], city.player());
    notice = "Target hit";
#ifdef CITY_VERIFY
    ++targetHits;
#endif
    return true;
}

bool Traffic::punch(const City& city, float facing) {
    const auto& player = city.player();
    unsigned nearest = people.size();
    float score = square(153);
    for (unsigned i = 0; i < people.size(); ++i) {
        const auto& person = people[i];
        if (locked >= 0 && int(i) != locked) continue;
        if (!person.active || person.hurt || std::abs(person.position.height - player.height) > 65) continue;
        const float dist = streetDistanceSquared(player, person.position);
        if (dist >= score || std::abs(std::remainder(bearing(player, person.position) - facing, 2 * kPi)) > .85f ||
            !city.clearSight(player, person.position)) continue;
        nearest = i;
        score = dist;
    }
    if (nearest == people.size()) return false;
    react(people[nearest], player);
    notice = "Pedestrian hit";
#ifdef CITY_VERIFY
    ++hitCount;
#endif
    return true;
}

void Traffic::advancePerson(const City& city, Person& person) {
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

void Traffic::advanceCar(const City& city, unsigned index) {
    auto& slot = cars[index];
    auto& car = slot.car;
    const float stride = 12.0f + 3 * index;
    const auto before = car.position;
    const float oldRoll = car.roll;
    const float turn = slot.remaining <= 0 ? .07f : 0;
    if (car.advance(city, stride, before.yaw + turn) &&
        vehicleRoom(car.position, index, 173) && (driving() || !car.overlaps(city.player(), 77))) {
        car.speed = stride / 2;
        car.steering = turn * 6;
        slot.remaining -= stride;
        slot.blocked = 0;
        if (slot.remaining < -530) slot.remaining = 1600;
    } else {
        car.position = before;
        car.roll = oldRoll;
        car.speed = 0;
        if (++slot.blocked % 26 == 0 && !car.inReach(city.player())) {
            auto turned = streetOffset(before, 0, -32);
            turned.yaw = std::remainder(before.yaw + (index % 2 ? -.24f : .24f), 2 * kPi);
            if (city.placeVehicle(turned) && vehicleRoom(turned, index, 165)) car.position = turned;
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
    if (slot < kCars) {
        auto& car = cars[slot];
        if (car.state != InCar::Missing || !vehicleRoom(point, slot, 280) || !city.placeVehicle(point)) return;
        auto ahead = streetOffset(point, 0, 460);
        if (!city.placeVehicle(ahead)) return;
        car = {Vehicle{point}, InCar::Driver, salt % 2, 960.0f + salt % 1300, 0};
#ifdef CITY_VERIFY
        ++driverRespawns;
#endif
    } else {
        auto& person = people[slot - kCars];
        if (person.active || !city.placeOnFoot(point) || !vehicleRoom(point, kCars, 65)) return;
        person = {};
        person.position = point;
        person.active = true;
        person.kind = salt % 2;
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
    for (unsigned i = 0; i < cars.size(); ++i) {
        auto& slot = cars[i];
        if (slot.state == InCar::Missing || slot.state == InCar::Player) continue;
        if (streetDistanceSquared(slot.car.position, city.player()) > square(5950)) {
            slot.state = InCar::Missing;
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
    if (nearby >= 0) return cars[nearby].state == InCar::Driver ? "X  Take occupied taxi" : "X  Take parked taxi";
    return "";
}

Traffic::DrawPlan Traffic::plan(const StreetCamera& camera, unsigned budget) const {
    DrawPlan result;
    const unsigned lowCar = model.triangleCount(true), fullCar = model.triangleCount(false);
    if (driving()) {
        result.cars[controlled] = kFull;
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
        const unsigned faces = item.car ? lowCar : civilians[people[i].kind].triangleCount(true);
        if (faces > budget) continue;
        budget -= faces;
        if (item.car) {
            result.cars[i] = kLod;
            result.carFaces += faces;
            ++result.carCount;
            if (cars[i].state == InCar::Driver && item.dist < square(1980)) {
                const unsigned seat = civilians[cars[i].kind].driverTriangles();
                if (seat <= budget) {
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
            if (distance < square(1250) && fullCar - lowCar <= budget) {
                budget -= fullCar - lowCar;
                result.carFaces += fullCar - lowCar;
                result.cars[i] = kFull;
            }
        } else if (result.people[i] && distance < square(1250)) {
            const auto& model = civilians[people[i].kind];
            const unsigned extra = model.triangleCount(false) - model.triangleCount(true);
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
        if (plan.drivers[i]) civilians[slot.kind].drawDriver(slot.car.position, originX, originY);
        model.draw(slot.car, originX, originY, 49 + i, plan.cars[i] == kLod, plan.drivers[i]);
    }
    for (unsigned i = 0; i < people.size(); ++i) {
        if (plan.people[i] == kHidden) continue;
        const auto& p = people[i];
        civilians[p.kind].draw(p.position, originX, originY, plan.people[i] == kLod, p.pose());
    }
}

#ifdef CITY_VERIFY
unsigned Traffic::fleeingDrivers() const {
    return std::count_if(people.begin() + kWalkers, people.end(), [](const Person& person) {
        return person.active && person.fleeing;
    });
}
#endif
