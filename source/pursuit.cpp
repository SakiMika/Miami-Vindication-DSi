#include "pursuit.hpp"
#include "blast.hpp"
#include "vehicle-fires.hpp"
#include "pickups.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kCircle = 6.283185307f;
constexpr float kFixed = 4096.0f / 3200;
constexpr unsigned kResponseFrames = 48;
constexpr unsigned kEscapeFrames = 720;
constexpr unsigned kFootUnits = 3;
constexpr unsigned kShotFaces = 2;
constexpr unsigned kDownPose = 36, kDownPoses = 8, kDownFrames = 48;
constexpr unsigned kRifleAimPose = kDownPose + kDownPoses;
constexpr unsigned kRappelPose = kRifleAimPose + 1, kRappelPoses = 8;
constexpr unsigned kLandingPose = kRappelPose + kRappelPoses, kLandingPoses = 6;
constexpr unsigned kLandingFrames = 24, kRopeFaces = 2;
constexpr unsigned kAirDropCooldown = 900;
constexpr unsigned kWreckFrames = 65, kAircraftRespawnDelay = 560;
constexpr float kRopeGripHeight = 190;
constexpr unsigned kSwatLevel = Roadblocks::kMinStars;
constexpr float kGuardExitRange = 2350;
constexpr std::array kPoliceWeapons{Weapon::Pistol, Weapon::Shotgun, Weapon::Uzi};
constexpr u8 kLod = 1, kFull = 2;
constexpr float square(float n) { return n * n; }

struct Gunfire {
    float range, tolerance;
    unsigned windup, pause, burst;
};

Gunfire gunfire(Weapon weapon) {
    switch (weapon) {
        case Weapon::Shotgun: return {1060, 125, 32, 58, 1};
        case Weapon::Uzi: return {1380, 89, 20, 42, 3};
        default: return {1160, 91, 24, 42, 1};
    }
}

float heading(const StreetPosition& from, const StreetPosition& to) {
    return std::atan2(to.x - from.x, to.y - from.y);
}

bool exitPosition(const City& city, const Traffic& traffic, const StreetPosition& car, StreetPosition& door,
                  const StreetPosition* partner = nullptr) {
    for (auto p : {streetOffset(car, -172, -25), streetOffset(car, 172, -25), streetOffset(car, 0, -285)}) {
        if (streetDistanceSquared(p, city.player()) < square(80) ||
            (partner && streetDistanceSquared(p, *partner) < square(130)) ||
            !city.placeOnFoot(p) || traffic.blocksRoadVehicle(p, 30)) continue;
        p.yaw = heading(p, city.player());
        door = p;
        return true;
    }
    return false;
}

bool flightFloor(const City& city, const StreetPosition& p, float& floor) {
    bool dry;
    if (!city.aircraftFloor(p, 15000, floor, dry)) return false;
    for (const auto& edge : {streetOffset(p, 295, 0), streetOffset(p, -295, 0),
                             streetOffset(p, 0, 295), streetOffset(p, 0, -295)}) {
        float level;
        if (!city.aircraftFloor(edge, 15000, level, dry)) return false;
        floor = std::max(floor, level);
    }
    return true;
}

bool dropPoint(const City& city, const Traffic& traffic, StreetPosition& p) {
    bool dry;
    float floor;
    if (!city.collisionReady(p) || !city.aircraftFloor(p, 15000, floor, dry) || !dry ||
        std::abs(floor - p.height) > 70) return false;
    p.height = floor;
    return city.placeOnFoot(p) && !traffic.blocksRoadVehicle(p, 65);
}

}  // namespace

bool Pursuit::load(Roads& network, Roster& roster, Pickups& pickups) {
    roads = &network;
    models = &roster;
    drops = &pickups;
    weaponIds.fill(Roster::kNone);
    for (unsigned id = 0; id < roster.size(); ++id) {
        const auto& entry = roster.entry(id);
        if (entry.kind == Roster::Kind::Helicopter && !std::strcmp(entry.name, "heli_police")) {
            aircraftId = id;
        }
        if (entry.kind == Roster::Kind::Person && !std::strcmp(entry.name, "char_fat_cop")) officerIds[0] = id;
        if (entry.kind == Roster::Kind::Person && !std::strcmp(entry.name, "char_skinny_cop")) officerIds[1] = id;
        if (entry.kind == Roster::Kind::Person && !std::strcmp(entry.name, "char_swat")) swatId = id;
        if (entry.kind == Roster::Kind::Car && !std::strcmp(entry.name, "car_suv_cop")) swatVehicleId = id;
        if (entry.kind == Roster::Kind::Weapon) {
            for (const auto weapon : kPoliceWeapons) {
                if (!std::strcmp(entry.name, weaponSpec(weapon).model)) weaponIds[unsigned(weapon)] = id;
            }
        }
    }
    const bool armed = std::all_of(kPoliceWeapons.begin(), kPoliceWeapons.end(), [&](Weapon weapon) {
        return weaponIds[unsigned(weapon)] != Roster::kNone;
    });
    return armed && aircraftId != Roster::kNone && swatId != Roster::kNone && swatVehicleId != Roster::kNone &&
           officerIds[0] != Roster::kNone && officerIds[1] != Roster::kNone && blocks.load(network) &&
           model.load(VehicleModel::Skin::Police);
}

void Pursuit::reset() {
    stars = unseen = ticks = 0;
    swatDeployments = 0;
    trailNext = trailCount = 0;
    cruisers = {};
    air = {};
    airTeam = {};
    nextAirDrop = kResponseFrames;
    aircraftRespawn = 0;
    blocks.reset();
    guards = {};
}

void Pursuit::report(const StreetPosition& player) {
    if (!stars) ticks = 0;
    stars = std::min(kMaxLevel, stars + 1);
    unseen = 0;
    target = player;
}

const StreetPosition* Pursuit::cruiser(unsigned index) const {
    return cruisers[index].active ? &cruisers[index].car.position : nullptr;
}

const Pursuit::Officer* Pursuit::officerAt(unsigned index) const {
    if (index < kMaxLevel) return cruisers[index].active ? &cruisers[index].officer : nullptr;
    if (index >= kOfficerSlots) return nullptr;
    if (index >= kAirTeamStart) return &airTeam[index - kAirTeamStart];
    const unsigned slot = index - kMaxLevel;
    const unsigned post = slot / Roadblocks::kCarsPer;
    const auto& guard = guards[post];
    return guard.dispatch && guard.dispatch == blocks.dispatch(post) ?
        &guard.officers[slot % Roadblocks::kCarsPer] : nullptr;
}

const StreetPosition* Pursuit::officer(unsigned index) const {
    const auto* person = officerAt(index);
    return person && person->onFoot() && person->health ? &person->position : nullptr;
}

bool Pursuit::hitAircraft(unsigned damage) {
    if (!airTarget() || !damage) return false;
    air.health -= std::min(air.health, damage);
#ifdef HELI_CRASH_VERIFY
    ++aircraftHits;
#endif
    if (air.health) return true;
    if (air.mode == AirSupport::Mode::Approach || air.mode == AirSupport::Mode::Hover) finishDrop(true);
    air.mode = AirSupport::Mode::Falling;
    air.sight = false;
    air.maneuver = 0;
    air.descent = 3;
    air.vx = std::clamp(air.vx + air.side * 12 * std::cos(air.position.yaw), -32.0f, 32.0f);
    air.vy = std::clamp(air.vy - air.side * 12 * std::sin(air.position.yaw), -32.0f, 32.0f);
#ifdef HELI_CRASH_VERIFY
    ++aircraftDowns;
#endif
    return true;
}

void Pursuit::damageFromBlast(const City& city, const Blast& blast) {
    const auto officerDamage = [&](StreetPosition p) {
        p.height += 108;
        return (3 * blast.damage(city, p, blast.personPower) + 99) / 100;
    };
    for (unsigned i = 0; i < kOfficerSlots; ++i) {
        if (const auto* position = officer(i)) hitOfficer(i, officerDamage(*position));
    }
    const auto damageSeated = [&](Officer& officer, const Vehicle& car) {
        if (officer.phase == Officer::Phase::Seated && officer.health) {
            officer.health -= std::min(officer.health, officerDamage(car.position));
        }
    };
    for (auto& unit : cruisers) {
        if (!unit.active) continue;
        unit.car.damageFromBlast(city, blast);
        damageSeated(unit.officer, unit.car);
        if (unit.car.disabled() || !unit.officer.health) {
            unit.car.speed = unit.car.steering = 0;
            unit.sight = false;
        }
    }
    blocks.damageFromBlast(city, blast);
    for (unsigned i = 0; i < guards.size(); ++i) {
        if (!guards[i].dispatch) continue;
        for (unsigned j = 0; j < guards[i].officers.size(); ++j) {
            if (const auto* car = blocks.vehicle(i, j)) damageSeated(guards[i].officers[j], *car);
        }
    }
}

void Pursuit::collectVehicles(VehicleFires& fires) {
    for (auto& unit : cruisers) {
        if (unit.active) fires.add(unit.car);
    }
    blocks.collectVehicles(fires);
}

bool Pursuit::hitOfficer(unsigned index, unsigned damage) {
    if (!damage || !officer(index)) return false;
    auto& person = *const_cast<Officer*>(officerAt(index));
    person.health -= std::min(person.health, damage);
    person.stunned = 30;
    person.aim = person.burst = person.flash = 0;
    if (!person.health) {
        person.phase = Officer::Phase::Down;
        person.stunned = person.timer = 0;
        person.engaged = false;
        person.pose = kDownPose;
        drops->dropWeapon(person.position, weaponIds[unsigned(person.weapon)], person.rounds);
#ifdef CITY_VERIFY
        ++officerKills;
        lastDropRounds = person.rounds;
#endif

#ifdef SWAT_VERIFY
        lastDropWeapon = person.weapon;
#endif
        person.rounds = 0;
    }
#ifdef CITY_VERIFY
    ++officerHits;
#endif
    return true;
}

#ifdef AIRDROP_VERIFY
const StreetPosition* Pursuit::testAirborne(unsigned index) const {
    return airTeam[index].phase == Officer::Phase::Rappel ? &airTeam[index].position : nullptr;
}
#endif

#ifdef GUARDS_VERIFY
Weapon Pursuit::testGuardWeapon(unsigned index) const {
    const auto* guard = officerAt(index);
    return guard ? guard->weapon : Weapon::Fists;
}

unsigned Pursuit::testGuardRounds(unsigned index) const {
    const auto* guard = officerAt(index);
    return guard ? guard->rounds : 0;
}
#endif

#ifdef SWAT_VERIFY
Weapon Pursuit::testOfficerWeapon(unsigned index) const { return cruisers[index].officer.weapon; }
unsigned Pursuit::testOfficerRounds(unsigned index) const { return cruisers[index].officer.rounds; }
bool Pursuit::testDispatch(const City& city, const Traffic& traffic, unsigned index, Roads::Id lane, float along) {
    auto p = roads->point(lane, along);
    if (index >= stars || cruisers[index].active || !city.placeVehicle(p) ||
        roadObstacle(p, 15) || traffic.roadObstacle(p, 15)) return false;
    auto& unit = cruisers[index];
    unit = {};
    unit.active = true;
    unit.car = Vehicle{p};
    unit.lane = lane;
    unit.swatTransport = stars >= kSwatLevel;
    return true;
}
#endif

bool Pursuit::closingIn() const {
    for (const auto& officer : airTeam) if (officer.aiming()) return true;
    for (const auto& guard : guards) {
        for (const auto& officer : guard.officers) if (officer.aiming()) return true;
    }
    return (air.active && air.sight) || std::any_of(cruisers.begin(), cruisers.end(), [](const Cruiser& unit) {
        return unit.active && (unit.officer.onFoot() ? unit.officer.aiming() : unit.sight);
    });
}

const Vehicle* Pursuit::roadObstacle(const StreetPosition& point, float padding, const Vehicle* ignore) const {
    for (const auto& unit : cruisers) {
        if (unit.active && &unit.car != ignore && unit.car.overlaps(point, padding)) return &unit.car;
    }
    return blocks.obstacle(point, padding, ignore);
}

const Vehicle* Pursuit::Cruiser::obstacle(const Pursuit& fleet, const Traffic& traffic, const StreetPosition& point,
                                        float padding) const {
    const auto* civilian = traffic.roadObstacle(point, padding);
    return civilian ? civilian : fleet.roadObstacle(point, padding, &car);
}

#ifdef LANES_VERIFY
bool Pursuit::testStart(const City& city, Roads::Id road, float along) {
    auto p = roads->point(road, along);
    if (!city.placeVehicle(p)) return false;
    reset();
    report(city.player());
    auto& lead = cruisers.front();
    lead.car = Vehicle{p};
    lead.lane = road;
    lead.active = true;
    ++spawns;
    return true;
}
#endif

bool Pursuit::Cruiser::spawn(Pursuit& fleet, const City& city, const Traffic& traffic,
                             const StreetCamera& camera, unsigned sampleBase) {
    const auto* roads = fleet.roads;
    const auto& target = fleet.target;
    // Only use the player-centered resident cells. Vary the approach on each retry.
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned sample = sampleBase + i;
        auto approach = target;
        approach.yaw = camera.yaw + kCircle * (sample % 19) / 19;
        auto point = streetOffset(approach, 0, -900.0f - 300.0f * (sample % 5));
        point.yaw = heading(point, target);
        const auto match = roads->nearest(point, 1150, true);
        if (match.lane != Roads::kNone) {
            if (roads->next(match.lane, sample) == Roads::kNone) continue;
            point = roads->point(match.lane, match.along);
        }
        if (streetDistanceSquared(point, target) < square(690)) continue;
        if (streetVisible(camera, point, 330, 5700) || obstacle(fleet, traffic, point, 265) ||
            !city.placeVehicle(point)) continue;
        auto ahead = streetOffset(point, 0, 345);
        if (!city.placeVehicle(ahead) || obstacle(fleet, traffic, ahead, 165)) continue;
        car = Vehicle{point};
        officer = {};
        swatTransport = fleet.stars >= kSwatLevel;
        lane = match.lane;
        nextLane = Roads::kNone;
        route.count = routeStep = lastPlan = ticks = 0;
        passing = {};
        waypoint = -1;
        blocked = reverse = detourFrames = 0;
        detour = 0;
#ifdef CITY_VERIFY
        ++fleet.spawns;
#endif
        return true;
    }
    return false;
}

StreetPosition Pursuit::Cruiser::passingPoint(const Roads& roads, const Pass& pass, float along) const {
    const auto smooth = [](float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    };
    float side = pass.side;
    if (along < pass.enter) side = pass.initial + (side - pass.initial) * smooth((along - pass.from) / (pass.enter - pass.from));
    if (along > pass.leave) side *= 1 - smooth((along - pass.leave) / (pass.end - pass.leave));
    return roads.point(lane, along, side);
}

void Pursuit::Cruiser::findPassingLane(Pursuit& fleet, const City& city, const Traffic& traffic) {
    const auto* roads = fleet.roads;
    const auto& target = fleet.target;
    const auto& edge = roads->lane(lane);
    const float here = roads->along(lane, car.position);
    const float limit = std::min(here + 1050, edge.length - 760);
    for (float i = here + 340; i <= limit; i += 120) {
        const auto point = roads->point(lane, i);
        const auto* blocker = obstacle(fleet, traffic, point, 155);
        if (!blocker) continue;
        if (streetDistanceSquared(blocker->position, target) < square(365)) return;
        const float at = roads->along(lane, blocker->position);
        const Pass candidate{here, at - 390, at + 408, at + 760,
                             roads->lateral(lane, car.position), 0};
        if (candidate.enter - here < 260 || candidate.end > edge.length - 20) return;
        for (float side : {-365.0f, 360.0f}) {
            auto detour = candidate;
            detour.side = side;
            bool clear = true;
            const unsigned steps = std::ceil((detour.end - here) / 85);
            for (unsigned j = 1; j <= steps; ++j) {
                const float step = here + (detour.end - here) * j / steps;
                auto probe = passingPoint(*roads, detour, step);
                probe.yaw = heading(passingPoint(*roads, detour, step - 18), passingPoint(*roads, detour, step + 18));
                if (!city.placeVehicle(probe) || obstacle(fleet, traffic, probe, 150)) {
                    clear = false;
                    break;
                }
            }
            if (!clear) continue;
            passing = detour;
#ifdef CITY_VERIFY
            ++fleet.passes;
#endif
            return;
        }
        return;
    }
}

void Pursuit::Cruiser::passObstacle(const Pursuit& fleet, const City& city, const Traffic& traffic) {
    const auto* roads = fleet.roads;
    const float progress = roads->along(lane, car.position);
    const auto goal = passingPoint(*roads, passing, std::min(progress + 17, passing.end));
    const float distance = std::sqrt(streetDistanceSquared(car.position, goal));
    const float turn = std::remainder(heading(car.position, goal) - car.position.yaw, kCircle);
    if (!move(fleet, city, traffic, distance, turn)) car.speed = 0;
}

void Pursuit::Cruiser::planRoute(Pursuit& fleet, const Traffic& traffic, Roads::Match match) {
    auto* roads = fleet.roads;
    const auto& target = fleet.target;
    nextLane = Roads::kNone;
    routeStep = 0;
    route.count = 0;
    if (match.lane == lane && match.along >= roads->along(lane, car.position)) return;
    auto goal = match.lane;
    if (!roads->route(lane, goal, Roads::kNone, route)) {
        // A road may be reachable in the other direction first.
        goal = roads->reverseOf(goal);
        if (!roads->route(lane, goal, Roads::kNone, route)) return;
    }

    const auto first = route.lanes[0];
    for (float distance : {310.0f, 680.0f}) {
        const auto probe = roads->point(first, std::min(distance, roads->lane(first).length * .8f));
        const auto* blocker = obstacle(fleet, traffic, probe, 153);
        if (!blocker || streetDistanceSquared(blocker->position, target) < square(365)) continue;
        Roads::Route alternative;
        if (roads->route(lane, goal, first, alternative)) route = alternative;
        break;
    }
    nextLane = route.lanes[0];
#ifdef CITY_VERIFY
    ++fleet.routesFound;
#endif
}

bool Pursuit::Cruiser::followRoad(Pursuit& fleet, const City& city, const Traffic& traffic) {
    const auto* roads = fleet.roads;
    const auto& target = fleet.target;
    if (lane == Roads::kNone) return false;
    if (passing.side && roads->along(lane, car.position) >= passing.end - 1) {
        passing = {};
#ifdef CITY_VERIFY
        ++fleet.completedPasses;
#endif
    }
    if (blocked > 95) {
        lane = nextLane = Roads::kNone;
        passing = {};
        lastPlan = 0;
        return false;
    }
    if (!passing.side && nextLane != Roads::kNone && roads->reached(lane, nextLane, car.position)) {
        lane = nextLane;
        if (routeStep < route.count && route.lanes[routeStep] == lane) ++routeStep;
        nextLane = routeStep < route.count ? route.lanes[routeStep] : Roads::kNone;
#ifdef CITY_VERIFY
        ++fleet.laneChanges;
#endif
    }
    if (!passing.side && (!lastPlan || ticks - lastPlan >= 34)) {
        lastPlan = ticks;
        const auto match = roads->nearest(target, 2500, true);
        if (match.lane == Roads::kNone) {
            lane = Roads::kNone;
            return false;
        }
        planRoute(fleet, traffic, match);
        if (nextLane == Roads::kNone && lane != match.lane) {
            if (sight) {
                lane = nextLane = Roads::kNone;
                return false;
            }
            nextLane = roads->next(lane, ticks);
        }
    }
    if (sight && streetDistanceSquared(car.position, target) < square(455)) {
        car.speed = 0;
        return true;
    }
    const float remaining = roads->lane(lane).length - roads->along(lane, car.position);
    if (!passing.side && nextLane == Roads::kNone && remaining < 160) return false;
    if (!passing.side && ticks % 6 == 1) findPassingLane(fleet, city, traffic);
    if (passing.side) {
        passObstacle(fleet, city, traffic);
        return true;
    }
    const auto goal = roads->aim(lane, nextLane, car.position, 455);
    const float angle = std::remainder(heading(car.position, goal) - car.position.yaw, kCircle);
    const float limit = std::max(7.0f, 32.0f + 5 * fleet.stars - 20 * std::abs(angle));
    const float speed = std::min(std::max(5.0f, car.speed + 1.25f), limit);
    const float maxTurn = .057f + speed * .0013f;
    if (!move(fleet, city, traffic, speed, std::clamp(angle, -maxTurn, maxTurn))) car.speed = 0;
    return true;
}

bool Pursuit::Cruiser::move(const Pursuit& fleet, const City& city, const Traffic& traffic, float speed, float turn) {
    auto next = car;
    speed *= car.speedScale();
    const float yaw = car.position.yaw + turn;
    if (!next.advance(city, speed, yaw)) {
        auto heading = car.position;
        heading.yaw = yaw;
        waitingForCollision = city.vehicleCollisionPending(streetOffset(heading, 0, speed));
        return false;
    }
    if (obstacle(fleet, traffic, next.position, 150) ||
        next.overlaps(city.player(), 38)) return false;
    next.steering = std::clamp(turn * (speed < 0 ? -5.5f : 5.5f), -.47f, .47f);
    next.speed = speed;
    car = next;
    return true;
}

void Pursuit::Cruiser::follow(const Pursuit& fleet, const City& city, const Traffic& traffic, const StreetPosition& destination,
                     float stoppingDistance) {
    const float distance = std::sqrt(streetDistanceSquared(car.position, destination));
    const float angle = std::remainder(heading(car.position, destination) - car.position.yaw, kCircle);
    if (distance < stoppingDistance) {
        car.speed = car.steering = 0;
        blocked = reverse = detourFrames = 0;
        return;
    }
    if (reverse) {
        --reverse;
        if (move(fleet, city, traffic, -12, -.056f * detour)) return;
        if (waitingForCollision) return;
        reverse = 0;
    }
    const float speedLimit = std::max(8.0f, (36 + 5 * fleet.stars) - 11 * std::abs(angle));
    const float speed = std::min({std::max(4.0f, car.speed + .8f), speedLimit,
                                  (distance - stoppingDistance + 65) * .11f});
    const float maxTurn = .052f + speed * .0012f;
    const float turn = detourFrames ? detour * maxTurn : std::clamp(angle, -maxTurn, maxTurn);
    if (move(fleet, city, traffic, speed, turn)) {
        if (detourFrames) --detourFrames;
        return;
    }
    if (waitingForCollision) {
        car.speed = car.steering = 0;
        return;
    }
    // A short steering bias takes the cruiser around parked cars and street corners.
    const int side = detourFrames ? -detour : angle >= 0 ? 1 : -1;
    for (int direction : {side, -side}) {
        if (!move(fleet, city, traffic, std::min(speed, 12.0f), maxTurn * direction)) continue;
        detour = direction;
        detourFrames = 22;
        return;
    }
    car.speed = car.steering = 0;
    detour = side;
    reverse = 24;
}

bool Pursuit::Cruiser::update(Pursuit& fleet, const City& city, const Traffic& traffic,
                               const StreetCamera& camera, bool onLand) {
    ++ticks;
    const auto& target = fleet.target;
    const auto* roads = fleet.roads;
    const auto& player = city.player();
    if (waypoint >= 0 && streetDistanceSquared(car.position, fleet.trail[waypoint]) < square(235)) waypoint = -1;
    if (ticks % 20 == 0) {
        const bool direct = streetDistanceSquared(car.position, target) < square(2600) &&
                            city.clearSight(car.position, target);
        sight = onLand && direct;
        waypoint = -1;
        if (!direct) {
            unsigned probes = 0;
            for (unsigned i = 0; i < fleet.trailCount && probes < 3; ++i) {
                const unsigned index = (fleet.trailNext + fleet.trail.size() - 1 - i) % fleet.trail.size();
                const float distance = streetDistanceSquared(car.position, fleet.trail[index]);
                if (distance < square(240) || distance > square(1250)) continue;
                ++probes;
                if (!city.clearSight(car.position, fleet.trail[index])) continue;
                waypoint = index;
                break;
            }
        }
    }
    const auto previous = car.position;
    waitingForCollision = false;
    if (lane == Roads::kNone && ticks % 24 == 0) {
        const auto match = roads->nearest(car.position, 540, true);
        if (match.lane != Roads::kNone && match.along + 180 < roads->lane(match.lane).length) {
            lane = match.lane;
            nextLane = Roads::kNone;
            lastPlan = 0;
        }
    }
    if (!followRoad(fleet, city, traffic)) {
        const auto& destination = waypoint < 0 ? target : fleet.trail[waypoint];
        follow(fleet, city, traffic, destination, waypoint < 0 ? 445 : 225);
    }
    if (!waitingForCollision) {
        const bool movingOrAtTarget = streetDistanceSquared(previous, car.position) >= 1 ||
                                      (sight && streetDistanceSquared(car.position, target) < square(445));
        blocked = movingOrAtTarget ? 0 : blocked + 1;
    }
    const float distance = streetDistanceSquared(car.position, player);
    if (distance > square(13800) ||
        (blocked > 300 && distance > square(4800) && !streetVisible(camera, car.position, 350, 5700))) {
        active = sight = false;
    }
    return active && (onLand && (sight || (lane != Roads::kNone && blocked < 90 &&
                                          streetDistanceSquared(car.position, target) < square(4800))));
}

bool Pursuit::Cruiser::disembark(Pursuit& fleet, const City& city, const Traffic& traffic) {
    const auto& p = car.position;
    const float distance = streetDistanceSquared(p, city.player());
    const bool nearPlayer = distance <= square(1350) && (sight || blocked >= 22 || distance <= square(780));
    const bool approachOnFoot = (ticks >= 115 || car.disabled()) && distance <= square(3000);
    if ((!nearPlayer && !approachOnFoot) ||
        std::abs(p.height - city.player().height) > 160) return false;
    StreetPosition door;
    if (!exitPosition(city, traffic, p, door)) return false;
    if (std::abs(car.speed) > 8) {
        car.speed *= .42f;
        return false;
    }
    Weapon issued = Weapon::Pistol;
    if (officer.weapon == Weapon::Fists && swatTransport) {
        issued = fleet.swatDeployments++ % 2 ? Weapon::Uzi : Weapon::Shotgun;
    }
    officer.beginExit(door, issued);
    car.speed = car.steering = 0;
#ifdef CITY_VERIFY
    ++fleet.exits;
#endif
    return true;
}

void Pursuit::Officer::beginExit(const StreetPosition& at, Weapon issued) {
    if (weapon == Weapon::Fists) equip(issued);
    position = door = at;
    phase = Phase::Exit;
    timer = 24;
    pose = 30;
}

void Pursuit::Officer::equip(Weapon issued) {
    weapon = issued;
    rounds = 2 * weaponSpec(issued).capacity;
}

unsigned Pursuit::Officer::update(Pursuit& fleet, const City& city, const Traffic& traffic,
                                  const StreetPosition* exposed, unsigned variation, unsigned ticks, Duty duty) {
    auto& p = position;
    if (flash) --flash;
    if (stunned) {
        pose = 16 + (30 - stunned) / 5;
        --stunned;
        return 0;
    }
    const float distance = streetDistanceSquared(p, city.player());
    if (phase == Phase::Down) {
        pose = kDownPose + timer * (kDownPoses - 1) / kDownFrames;
        if (timer < kDownFrames) ++timer;
        if (distance > square(2700)) phase = Phase::Retired;
        return 0;
    }
    if (phase == Phase::Exit) {
        pose = 30 + (24 - timer) / 4;
        if (!--timer) {
            phase = Phase::Fight;
            timer = 10 + 5 * variation;
        }
        return 0;
    }
    if (phase == Phase::Land) {
        pose = kLandingPose + (kLandingFrames - timer) / (kLandingFrames / kLandingPoses);
        if (!--timer) {
            phase = Phase::Fight;
            timer = 14;
        }
        return 0;
    }
    const bool absent = !exposed || distance > square(3650) || std::abs(exposed->height - p.height) > 390;
    if (duty == Duty::Airborne && distance > square(4650)) {
        phase = Phase::Retired;
        engaged = false;
        return 0;
    }
    if (duty == Duty::Patrol && absent) {
        if (phase != Phase::Return) {
            phase = Phase::Return;
            timer = 205;
        }
    }
    const auto stepToward = [&](const StreetPosition& destination) {
        const float direction = heading(p, destination);
        for (float offset : {0.0f, -.72f, .72f}) {
            auto next = p;
            next.yaw = direction + offset;
            next = streetOffset(next, 0, 5.2f);
            if (!city.placeOnFoot(next) || traffic.blocksRoadVehicle(next, 25)) continue;
            p = next;
            pose = (ticks / 3) % 16;
            return;
        }
        pose = 28;
    };
    if (phase == Phase::Return) {
        engaged = false;
        aim = burst = 0;
        if (streetDistanceSquared(p, door) < square(90)) {
            phase = Phase::Seated;
            flash = stunned = timer = 0;
        } else if (!--timer) {
            phase = Phase::Retired;
        } else {
            stepToward(door);
        }
        return 0;
    }

    if (!rounds || absent) {
        engaged = false;
        aim = burst = 0;
        pose = 28;
        return 0;
    }
    const auto fire = gunfire(weapon);
    auto eye = p;
    eye.height += 139;
    if (distance >= square(fire.range) || !city.collisionReady(p)) {
        engaged = false;
    } else if ((ticks + variation) % 4 == 0) {
        engaged = !city.projectileBlocked(eye, *exposed);
    }
    if (!engaged) {
        aim = burst = 0;
        if (duty != Duty::Guard && distance > square(135)) stepToward(city.player());
        else pose = 28;
        return 0;
    }
    p.yaw = heading(p, *exposed);
    pose = weapon == Weapon::Shotgun ? kRifleAimPose : 29;
    if (timer) {
        --timer;
        return 0;
    }
    if (!burst) {
        if (++aim == fire.windup - 7) aimPoint = *exposed;
        if (aim < fire.windup) return 0;
        aim = 0;
        burst = std::min(rounds, fire.burst);
    }
    --burst;
    --rounds;
    timer = burst ? 4 : fire.pause - 3 * fleet.stars + 6 * variation;
    flash = 4;
#ifdef CITY_VERIFY
    ++fleet.shots;
#endif
#ifdef SWAT_VERIFY
    ++fleet.shotsByWeapon[unsigned(weapon)];
#endif
    if (streetDistanceSquared(aimPoint, *exposed) > square(fire.tolerance) ||
        std::abs(aimPoint.height - exposed->height) > 60 ||
        city.projectileBlocked(eye, aimPoint) || city.projectileBlocked(eye, *exposed)) return 0;
#ifdef CITY_VERIFY
    ++fleet.hits;
#endif
    if (weapon == Weapon::Shotgun) return distance < square(620) ? 24 : 14;
    return weapon == Weapon::Uzi ? 6 : 8 + 2 * fleet.stars;
}

void Pursuit::findDrop(const City& city, const Traffic& traffic) {
    for (const auto& officer : airTeam) {
        if (officer.onFoot() && officer.health) return;
    }
    const auto& player = city.player();
    for (const float distance : {1020, 1430, 1780}) {
        for (const float side : {0.0f, air.side * 420.0f, -air.side * 420.0f}) {
            const auto aim = streetOffset(player, side, distance);
            const auto match = roads->nearest(aim, 850, true);
            if (match.lane == Roads::kNone) continue;
            auto center = roads->point(match.lane, match.along, -roads->lane(match.lane).width);
            if (streetDistanceSquared(center, player) < square(730) ||
                streetDistanceSquared(center, player) > square(2220) ||
                std::abs(center.height - player.height) > 170 || !dropPoint(city, traffic, center)) continue;
            if (!city.clearSight(player, center)) continue;
            auto left = streetOffset(center, -94, 0);
            auto right = streetOffset(center, 94, 0);
            float clearFloor;
            if (!dropPoint(city, traffic, left) || !dropPoint(city, traffic, right) ||
                !flightFloor(city, center, clearFloor) || clearFloor > center.height + 260) continue;
            airTeam = {};
            air.mode = AirSupport::Mode::Approach;
            air.landing = center;
            air.dropPoints = {left, right};
            air.member = air.maneuver = 0;
#ifdef AIRDROP_VERIFY
            ++dropApproaches;
#endif
            return;
        }
    }
}

void Pursuit::finishDrop(bool aborted) {
    for (auto& officer : airTeam) {
        if (officer.phase == Officer::Phase::Rappel) officer.phase = Officer::Phase::Retired;
    }
    nextAirDrop = ticks + (aborted ? 210 : kAirDropCooldown);
    air.mode = AirSupport::Mode::Follow;
#ifdef AIRDROP_VERIFY
    if (aborted) ++dropAborts;
#endif
}

void Pursuit::lowerTeam(const City& city, const Traffic& traffic) {
    if (++air.maneuver > 220 || streetDistanceSquared(air.landing, city.player()) > square(4050)) {
        finishDrop(true);
        return;
    }
    auto& officer = airTeam[air.member];
    auto ground = air.dropPoints[air.member];
    if (officer.phase == Officer::Phase::Seated) {
        if (!dropPoint(city, traffic, ground) || air.position.height > ground.height + 1000) return;
        officer.equip(air.member == 0 ? Weapon::Uzi : Weapon::Shotgun);
        officer.position = ground;
        officer.position.height = air.position.height - kRopeGripHeight;
        officer.position.yaw = heading(ground, city.player());
        officer.pose = kRappelPose;
        officer.phase = Officer::Phase::Rappel;
#ifdef AIRDROP_VERIFY
        ++descents;
#endif
    }
    officer.pose = kRappelPose + (++officer.timer / 5) % kRappelPoses;
    const float height = std::max(ground.height, officer.position.height - 7.5f);
    if (!city.collisionReady(ground) || !city.aircraftClear(ground, height - ground.height + 95, 33)) {
        finishDrop(true);
        return;
    }
    if (height == ground.height) {
        if (!dropPoint(city, traffic, ground)) return;
        officer.position = ground;
        officer.position.yaw = heading(ground, city.player());
        officer.phase = Officer::Phase::Land;
        officer.timer = kLandingFrames;
        officer.pose = kLandingPose;
#ifdef AIRDROP_VERIFY
        ++landings;
#endif
        if (++air.member == kAirTeamSize) finishDrop(false);
    } else {
        officer.position.height = height;
    }
}

unsigned Pursuit::updateAirTeam(const City& city, const Traffic& traffic, const StreetPosition* exposed, bool& tracking) {
    unsigned damage = 0;
    for (unsigned i = 0; i < airTeam.size(); ++i) {
        auto& officer = airTeam[i];
        if (!officer.onFoot()) continue;
#ifdef AIRDROP_VERIFY
        const auto before = officer.position;
        const auto rounds = officer.rounds;
#endif
        const unsigned hit = officer.update(*this, city, traffic, exposed, i, ticks, Officer::Duty::Airborne);
#ifdef AIRDROP_VERIFY
        if (streetDistanceSquared(before, officer.position) > 1) ++airTeamChase;
        airTeamShots += rounds - officer.rounds;
        if (hit) ++airTeamHits;
#endif
        if (officer.aiming()) tracking = true;
        damage += hit;
    }
    return damage;
}

void Pursuit::updateAircraftCrash(const City& city) {
    using Mode = AirSupport::Mode;
    ++air.maneuver;
    if (air.mode == Mode::Wreck) {
        if (air.maneuver >= kWreckFrames) {
            air = {};
            aircraftRespawn = ticks + kAircraftRespawnDelay;
        }
        return;
    }
    if (air.maneuver > 155) {
        air = {};
        aircraftRespawn = ticks + kAircraftRespawnDelay;
        return;
    }
    const auto& current = air.position;
    auto next = current;
    next.x += air.vx;
    next.y += air.vy;
    float surface;
    bool dry;
    if (!city.aircraftFloor(next, 15000, surface, dry) || surface > current.height + 50 ||
        !city.aircraftClear(next, 94, 120)) {
        next = current;
        air.vx *= .53f;
        air.vy *= .53f;
        if (!city.aircraftFloor(next, 15000, surface, dry)) return;
    }
    air.descent = std::min(42.0f, air.descent + 2.5f);
    next.height -= air.descent;
    next.yaw += .11f * air.side;
    air.bank = air.side * std::min(.91f, float(air.maneuver) * .037f);
    air.rotor = std::fmod(air.rotor + .26f, kCircle);
    if (next.height <= surface + 28) {
        next.height = surface + 21;
        air.mode = Mode::Wreck;
        air.maneuver = 0;
#ifdef HELI_CRASH_VERIFY
        ++aircraftImpacts;
#endif
    }
    air.position = next;
}

void Pursuit::updateAircraft(const City& city, const Traffic& traffic, const StreetCamera& camera, bool mayDeploy) {
    using Mode = AirSupport::Mode;
    if (air.active && !air.health) {
        updateAircraftCrash(city);
        return;
    }
    const auto& player = city.player();
    if (air.active && streetDistanceSquared(air.position, player) > square(14500)) {
        if (air.mode != Mode::Follow) finishDrop(true);
        air = {};
    }
    if (!air.active) {
        if (ticks < aircraftRespawn || unseen >= kEscapeFrames / 2 || ticks % 18 != 0) return;
        const int side = ticks / 18 % 2 ? 1 : -1;
        auto approach = player;
        approach.yaw = camera.yaw;
        for (const auto offset : {streetOffset(approach, side * 2450, 700),
                                  streetOffset(approach, side * 1950, -760)}) {
            auto spawn = offset;
            float floor;
            if (streetVisible(camera, spawn, 420, 9300) || !flightFloor(city, spawn, floor)) continue;
            spawn.height = std::max(player.height + 720, floor + 570);
            spawn.yaw = heading(spawn, player);
            air.position = spawn;
            air.hull = spawn;
            air.hull.height += 115;
            air.side = side;
            air.active = true;
#ifdef CITY_VERIFY
            ++airDispatches;
#endif
            break;
        }
        return;
    }

    auto& p = air.position;
    if (air.mode == Mode::Follow && mayDeploy && ticks >= kResponseFrames && ticks >= nextAirDrop &&
        ticks % 24 == 0 && streetDistanceSquared(p, player) < square(3350)) {
        findDrop(city, traffic);
    }
    if (air.mode == Mode::Approach && (!mayDeploy || ++air.maneuver > 270 ||
        streetDistanceSquared(air.landing, player) > square(3500))) finishDrop(true);
    const auto goal = air.mode == Mode::Follow ? streetOffset(player, air.side * 720, 2240) : air.landing;
    const float dx = goal.x - p.x, dy = goal.y - p.y;
    if (air.mode == Mode::Approach && dx * dx + dy * dy < square(85) &&
        air.vx * air.vx + air.vy * air.vy < square(6) &&
        p.height <= air.landing.height + 960 && p.height >= air.landing.height + 420) {
        air.mode = Mode::Hover;
        air.maneuver = 0;
        air.vx = air.vy = 0;
    }
    if (air.mode == Mode::Hover) {
        lowerTeam(city, traffic);
    } else {
        const float pace = std::min(.044f, 68 / std::max(1.0f, std::hypot(dx, dy)));
        air.vx += std::clamp(dx * pace - air.vx, -2.9f, 2.9f);
        air.vy += std::clamp(dy * pace - air.vy, -2.9f, 2.9f);
        StreetPosition next{p.x + air.vx, p.y + air.vy, p.height, p.yaw};
        float floor;
        if (flightFloor(city, next, floor)) {
            auto probe = next;
            probe.x += air.vx * 8;
            probe.y += air.vy * 8;
            float ahead;
            if (flightFloor(city, probe, ahead)) floor = std::max(floor, ahead);
            const float height = std::max(air.mode == Mode::Approach ? air.landing.height + 605 : player.height + 620,
                                          floor + 535);
            next.height += std::clamp(height - next.height, -16.0f, 34.0f);
            if (next.height >= floor + 255 && city.aircraftClear(next, 180, 300)) {
                p = next;
            } else {
                // Gain height over the safe position before moving through an obstruction.
                p.height = std::min(15600.0f, p.height + 34);
            }
        } else {
            air.vx *= .72f;
            air.vy *= .72f;
        }
    }
    const float turn = std::remainder(heading(p, player) - p.yaw, kCircle);
    p.yaw += std::clamp(turn, -.067f, .067f);
    air.rotor = std::fmod(air.rotor + .34f, kCircle);
    air.hull = p;
    air.hull.height += 115;
    if (ticks % 20 == 0) {
        auto eye = p;
        eye.height += 120;
        auto person = player;
        person.height += 105;
        float roof;
        bool dry;
        air.sight = streetDistanceSquared(p, player) < square(3150) && std::abs(p.height - player.height) < 2150 &&
                    city.aircraftFloor(player, 15000, roof, dry) && roof < person.height + 65 &&
                    !city.projectileBlocked(eye, person);
    }
}

unsigned Pursuit::updateGuards(const City& city, const Traffic& traffic, const StreetPosition* exposed, bool& tracking) {
    unsigned damage = 0;
    for (unsigned i = 0; i < guards.size(); ++i) {
        auto& post = guards[i];
        const unsigned dispatch = blocks.dispatch(i);
        if (post.dispatch != dispatch) post = {dispatch, {}};
        if (!dispatch) continue;
        for (unsigned j = 0; j < post.officers.size(); ++j) {
            auto& guard = post.officers[j];
            if (guard.onFoot()) {
#ifdef GUARDS_VERIFY
                const auto before = guard.rounds;
#endif
                const unsigned hit = guard.update(*this, city, traffic, exposed, j + i, ticks, Officer::Duty::Guard);
#ifdef GUARDS_VERIFY
                guardShots += before - guard.rounds;
                if (hit) ++guardHits;
#endif
                damage += hit;
                if (guard.aiming()) tracking = true;
            } else if (guard.phase == Officer::Phase::Seated && guard.health && exposed && (ticks + j * 3) % 6 == 0) {
                const auto& car = blocks.vehicle(i, j)->position;
                if (streetDistanceSquared(car, city.player()) > square(kGuardExitRange) ||
                    std::abs(car.height - city.player().height) > 160) continue;
                const auto& partner = post.officers[(j + 1) % post.officers.size()];
                StreetPosition door;
                if (!exitPosition(city, traffic, car, door, partner.onFoot() ? &partner.position : nullptr)) continue;
                guard.beginExit(door, j == 0 ? Weapon::Shotgun : Weapon::Uzi);
#ifdef GUARDS_VERIFY
                ++guardExits;
#endif
            }
        }
    }
    return damage;
}

unsigned Pursuit::update(const City& city, const Traffic& traffic, const StreetCamera& camera,
                         bool onLand, const StreetPosition* exposed) {
    if (!stars) return 0;
    ++ticks;
    blocks.update(city, traffic, *this, *roads, camera, stars, ticks, onLand);
    const auto& player = city.player();
    if (onLand) {
        target = player;
        const unsigned last = (trailNext + trail.size() - 1) % trail.size();
        if (ticks % 6 == 0 && (!trailCount || streetDistanceSquared(trail[last], target) >= square(380))) {
            auto road = target;
            if (city.placeVehicle(road)) {
                for (auto& unit : cruisers) if (unit.waypoint == int(trailNext)) unit.waypoint = -1;
                trail[trailNext] = road;
                trailNext = (trailNext + 1) % trail.size();
                trailCount = std::min(trailCount + 1, unsigned(trail.size()));
            }
        }
    }

    bool tracking = false;
    unsigned damage = updateGuards(city, traffic, onLand ? exposed : nullptr, tracking);
    const unsigned patrolLimit = stars < kSwatLevel ? kFootUnits : kFootUnits - (stars - kSwatLevel + 1);
    unsigned patrolFighting = 0;
    for (unsigned i = 0; i < stars; ++i) {
        auto& unit = cruisers[i];
        auto& officer = unit.officer;
        if (!unit.active || !officer.onFoot()) continue;
        const bool patrol = !officer.swat() && officer.health && officer.phase != Officer::Phase::Return;
        // Relieve patrol officers in their cars so SWAT can take over without changing weapons on foot.
        const bool relieved = patrol && patrolFighting >= patrolLimit;
        if (patrol && !relieved) ++patrolFighting;
        ++unit.ticks;
        damage += officer.update(*this, city, traffic, relieved ? nullptr : exposed, i, unit.ticks, Officer::Duty::Patrol);
        if (officer.phase == Officer::Phase::Retired && !unit.car.burning()) unit.active = false;
        if (officer.aiming()) tracking = true;
    }
    unsigned deployed = 0, patrolOut = 0;
    for (const auto& unit : cruisers) {
        if (!unit.active || !unit.officer.onFoot() || !unit.officer.health) continue;
        ++deployed;
        if (!unit.officer.swat()) ++patrolOut;
    }
    for (unsigned i = 0; i < stars; ++i) {
        auto& unit = cruisers[i];
        if (unit.active && !unit.officer.onFoot()) {
            if (!unit.officer.health || unit.car.disabled()) {
                if (!unit.car.burning() && streetDistanceSquared(unit.car.position, player) > square(3800)) {
                    unit.active = false;
                }
            } else if (unit.update(*this, city, traffic, camera, onLand)) {
                tracking = true;
            }
            const bool mayDeploy = unit.swatTransport || patrolOut < patrolLimit;
            if (unit.active && unit.officer.health && onLand && exposed && deployed < kFootUnits &&
                mayDeploy && unit.disembark(*this, city, traffic)) {
                ++deployed;
                if (!unit.officer.swat()) ++patrolOut;
            }
        }
        const unsigned dispatch = kResponseFrames + 15 * i;
        if (!unit.active && onLand && unseen < kEscapeFrames / 2 && ticks >= dispatch &&
            (ticks - dispatch) % 12 == 0) {
            const unsigned sample = (ticks - dispatch) / 12 * 4 + 7 * i;
            unit.active = unit.spawn(*this, city, traffic, camera, sample);
            unit.sight = unit.active && city.clearSight(unit.car.position, player);
            if (unit.sight) tracking = true;
        }
    }
    if (stars == kMaxLevel) {
        damage += updateAirTeam(city, traffic, onLand ? exposed : nullptr, tracking);
        updateAircraft(city, traffic, camera, onLand && exposed);
    }
    if (tracking || (air.active && air.sight)) unseen = 0;
    else if (++unseen >= kEscapeFrames && !crashImpact()) reset();
    return damage;
}

void Pursuit::planOfficer(DrawPlan& plan, const StreetCamera& camera, unsigned budget, unsigned index) const {
    const auto* officer = officerAt(index);
    if (!officer || (!officer->onFoot() && officer->phase != Officer::Phase::Rappel) ||
        !streetVisible(camera, officer->position, 165, 3250)) return;
    const auto* actor = models->get(officer->swat() ? swatId : officerIds[index % officerIds.size()], true);
    const unsigned frames = index >= kAirTeamStart ? kLandingPose + kLandingPoses :
                            officer->swat() ? kRifleAimPose + 1 : kDownPose + kDownPoses;
    if (!actor || actor->frames() < frames || actor->faces(true) > budget - plan.faces) return;
    auto& ped = plan.foot[index];
    ped.model = actor;
    ped.pose = officer->pose;
    plan.faces += actor->faces(true);
    if (!officer->aiming()) return;
    const auto* weapon = models->get(weaponIds[unsigned(officer->weapon)], true);
    if (!weapon || weapon->faces(true) > budget - plan.faces) return;
    plan.faces += weapon->faces(true);
    ped.weapon = weapon;
    ped.twoHanded = officer->weapon == Weapon::Shotgun;
    if (officer->flash && kShotFaces <= budget - plan.faces) {
        ped.flash = true;
        plan.faces += kShotFaces;
    }
}

Pursuit::DrawPlan Pursuit::plan(const StreetCamera& camera, unsigned budget, bool aircraftLocked) const {
    DrawPlan plan;
    const StreetPosition eye{camera.x, camera.y};
    if (air.mode == AirSupport::Mode::Hover && airTeam[air.member].phase == Officer::Phase::Rappel &&
        streetVisible(camera, air.position, 500, 9300)) {
        const auto* helicopter = models->get(aircraftId, true);
        if (helicopter && helicopter->faces(true) + kRopeFaces < budget) {
            const unsigned index = kAirTeamStart + air.member;
            planOfficer(plan, camera, budget - helicopter->faces(true) - kRopeFaces, index);
            if (plan.foot[index].model) {
                plan.air = helicopter;
                plan.airLod = true;
                plan.rope = index;
                plan.ropeYaw = camera.yaw;
                plan.faces += helicopter->faces(true) + kRopeFaces;
            }
        }
    }
    if (air.mode == AirSupport::Mode::Wreck && streetVisible(camera, air.position, 420, 7600)) {
        plan.crashFire = air.maneuver < 32 && WeaponProjectile::kEffectFaces <= budget - plan.faces;
        if (plan.crashFire) plan.faces += WeaponProjectile::kEffectFaces;
        plan.crashSmoke = WeaponProjectile::kEffectFaces <= budget - plan.faces;
        if (plan.crashSmoke) plan.faces += WeaponProjectile::kEffectFaces;
    }
    if (!plan.air && air.active && (aircraftLocked || !air.health) &&
        (air.mode != AirSupport::Mode::Wreck || air.maneuver < 45) && streetVisible(camera, air.position, 500, 9300)) {
        if (const auto* visual = models->get(aircraftId, true); visual && visual->faces(true) <= budget - plan.faces) {
            plan.air = visual;
            plan.airLod = true;
            plan.faces += visual->faces(true);
        }
    }
    std::array<unsigned, Roadblocks::kMax> orderedBlocks{0, 1};
    const auto* first = blocks.position(0);
    const auto* second = blocks.position(1);
    if (second && (!first || streetDistanceSquared(eye, *second) < streetDistanceSquared(eye, *first))) {
        std::swap(orderedBlocks[0], orderedBlocks[1]);
    }
    const auto planBarriers = [&](bool near) {
        for (const unsigned i : orderedBlocks) {
            for (unsigned j = 0; j < Roadblocks::kCarsPer; ++j) {
                const auto* barrier = blocks.vehicle(i, j);
                if (!barrier || !streetVisible(camera, barrier->position, 375, 5700) ||
                    (streetDistanceSquared(eye, barrier->position) < square(2700)) != near) continue;
                if (!plan.suv) plan.suv = models->get(swatVehicleId, true);
                if (!plan.suv || plan.suv->faces(true) > budget - plan.faces) continue;
                plan.barriers[i][j] = true;
                plan.faces += plan.suv->faces(true);
                plan.lod = true;
            }
        }
    };
    planBarriers(true);
    for (unsigned i = 0; i < airTeam.size(); ++i) {
        if (airTeam[i].onFoot()) planOfficer(plan, camera, budget, kAirTeamStart + i);
    }
    for (const unsigned i : orderedBlocks) {
        for (unsigned j = 0; j < Roadblocks::kCarsPer; ++j) {
            planOfficer(plan, camera, budget, kMaxLevel + i * Roadblocks::kCarsPer + j);
        }
    }
    planBarriers(false);
    for (unsigned i = 0; i < stars; ++i) planOfficer(plan, camera, budget, i);
    const float airDistance = streetDistanceSquared(eye, air.position);
    if (!plan.air && airTarget() && streetVisible(camera, air.position, 500, 9300)) {
        if (const auto* visual = models->get(aircraftId, true); visual && visual->faces(true) <= budget - plan.faces) {
            plan.air = visual;
            plan.airLod = true;
            plan.faces += visual->faces(true);
        }
    }
    struct Visible { unsigned index; float distance; };
    std::array<Visible, kMaxLevel> visible{};
    unsigned count = 0;
    for (unsigned i = 0; i < stars; ++i) {
        const auto* position = cruiser(i);
        if (position && streetVisible(camera, *position, 370, 5700)) {
            const float distance = streetDistanceSquared(eye, *position);
            const auto end = visible.begin() + count++;
            const auto place = std::upper_bound(visible.begin(), end, distance, [](float range, const Visible& unit) {
                return range < unit.distance;
            });
            std::move_backward(place, end, end + 1);
            *place = {i, distance};
        }
    }
    const auto faces = [&](unsigned index, bool lod) {
        return cruisers[index].swatTransport ? plan.suv->faces(lod) : model.triangleCount(lod);
    };
    unsigned nearest = count;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned index = visible[i].index;
        if (cruisers[index].swatTransport) {
            if (!plan.suv) plan.suv = models->get(swatVehicleId, true);
            if (!plan.suv) continue;
        }
        const unsigned lowFaces = faces(index, true);
        if (lowFaces > budget - plan.faces) continue;
        if (nearest == count) nearest = i;
        ++plan.cars;
        plan.ground[index] = kLod;
        plan.faces += lowFaces;
    }
    // Fit visible units at low detail first. Spend remaining triangles on the nearest model.
    if (nearest < count && visible[nearest].distance < square(1850)) {
        const unsigned index = visible[nearest].index;
        const unsigned upgrade = faces(index, false) - faces(index, true);
        if (upgrade <= budget - plan.faces) {
            plan.ground[index] = kFull;
            plan.faces += upgrade;
        }
    }
    if (plan.air && air.health && plan.rope == kOfficerSlots && airDistance < square(2400)) {
        const unsigned upgrade = plan.air->faces(false) - plan.air->faces(true);
        if (upgrade <= budget - plan.faces) {
            plan.airLod = false;
            plan.faces += upgrade;
        }
    }
    for (const auto mode : plan.ground) if (mode == kLod) plan.lod = true;
    plan.lod |= plan.airLod;
    return plan;
}

void Pursuit::draw(DrawPlan plan, int originX, int originY, const WeaponProjectile& effects) const {
    for (unsigned i = 0; i < plan.barriers.size(); ++i) {
        for (unsigned j = 0; j < plan.barriers[i].size(); ++j) {
            if (!plan.barriers[i][j]) continue;
            const auto& car = *blocks.vehicle(i, j);
            plan.suv->draw(car.position, originX, originY, 44, true, 0, 0, 0, 0, car.tint());
        }
    }
    for (unsigned i = 0; i < plan.ground.size(); ++i) {
        if (!plan.ground[i]) continue;
        const auto& unit = cruisers[i];
        const bool lod = plan.ground[i] == kLod;
        if (unit.swatTransport) {
            plan.suv->draw(unit.car.position, originX, originY, 44, lod, 0, unit.car.roll, unit.car.steering, 0,
                           unit.car.tint());
        } else {
            model.draw(unit.car, originX, originY, 44, lod, false);
        }
    }
    if (plan.air) plan.air->draw(air.position, originX, originY, 45, plan.airLod, 0, air.rotor, 0, air.bank);
    if (plan.crashFire || plan.crashSmoke) {
        effects.drawCrash(air.position, air.maneuver, originX, originY, plan.crashFire, plan.crashSmoke);
    }
    if (plan.rope != kOfficerSlots) {
        auto hand = officerAt(plan.rope)->position;
        hand.height += kRopeGripHeight;
        const float dx = 5.5f * std::cos(plan.ropeYaw), dy = -5.5f * std::sin(plan.ropeYaw);
        const auto vertex = [&](const StreetPosition& p, float side) {
            glVertex3v16(std::lround((p.x + side * dx - originX) * kFixed), std::lround(p.height * kFixed),
                         std::lround((originY - p.y - side * dy) * kFixed));
        };
        glBindTexture(GL_TEXTURE_2D, 0);
        glColor(RGB15(25, 23, 17));
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(47) | POLY_CULL_NONE);
        glBegin(GL_TRIANGLES);
        vertex(air.position, -1); vertex(air.position, 1); vertex(hand, 1);
        vertex(air.position, -1); vertex(hand, 1); vertex(hand, -1);
        glEnd();
    }
    for (unsigned i = 0; i < plan.foot.size(); ++i) {
        const auto& ped = plan.foot[i];
        if (!ped.model) continue;
        const auto& p = officerAt(i)->position;
        glPushMatrix();
        glTranslatef32(std::lround((p.x - originX) * kFixed), std::lround(p.height * kFixed),
                       std::lround(-(p.y - originY) * kFixed));
        glRotateYi(int(-p.yaw * (DEGREES_IN_CIRCLE / kCircle)));
        glColor(RGB15(31, 31, 31));
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(48) | POLY_CULL_NONE);
        ped.model->drawHere(true, ped.pose);
        if (ped.weapon) {
            const auto& grip = ped.twoHanded ? ped.model->twoHandedGrip() : ped.model->handgunGrip();
            const auto& center = ped.weapon->weaponCenter();
            glTranslatef32(std::lround((grip[0] + center[2]) * kFixed), std::lround((grip[1] + center[1]) * kFixed),
                           std::lround((grip[2] - center[0]) * kFixed));
            glPushMatrix();
            glRotateYi(DEGREES_IN_CIRCLE / 4);
            ped.weapon->drawHere(true);
            glPopMatrix(1);
            if (ped.flash) {
                glBindTexture(GL_TEXTURE_2D, 0);
                glColor(RGB15(31, 23, 4));
                glBegin(GL_TRIANGLES);
                glVertex3v16(-10, 0, -21); glVertex3v16(0, 12, -37); glVertex3v16(10, 0, -21);
                glVertex3v16(-10, 0, -21); glVertex3v16(10, 0, -21); glVertex3v16(0, -9, -37);
                glEnd();
            }
        }
        glPopMatrix(1);
    }
}

