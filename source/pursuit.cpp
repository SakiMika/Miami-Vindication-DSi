#include "pursuit.hpp"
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
constexpr float kShotRange = 1160;
constexpr u8 kLod = 1, kFull = 2;
constexpr float square(float n) { return n * n; }

float heading(const StreetPosition& from, const StreetPosition& to) {
    return std::atan2(to.x - from.x, to.y - from.y);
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

}  // namespace

bool Pursuit::load(Roads& network, Roster& roster, Pickups& pickups) {
    roads = &network;
    models = &roster;
    drops = &pickups;
    for (unsigned id = 0; id < roster.size(); ++id) {
        const auto& entry = roster.entry(id);
        if (entry.kind == Roster::Kind::Helicopter && !std::strcmp(entry.name, "heli_police")) {
            aircraftId = id;
        }
        if (entry.kind == Roster::Kind::Person && !std::strcmp(entry.name, "char_fat_cop")) officerIds[0] = id;
        if (entry.kind == Roster::Kind::Person && !std::strcmp(entry.name, "char_skinny_cop")) officerIds[1] = id;
        if (entry.kind == Roster::Kind::Weapon && !std::strcmp(entry.name, "gun_beretta")) pistolId = id;
    }
    return aircraftId != Roster::kNone && pistolId != Roster::kNone && officerIds[0] != Roster::kNone &&
           officerIds[1] != Roster::kNone && model.load(VehicleModel::Skin::Police);
}

void Pursuit::reset() {
    stars = unseen = ticks = 0;
    trailNext = trailCount = 0;
    cruisers = {};
    air = {};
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

const StreetPosition* Pursuit::officer(unsigned index) const {
    const auto& unit = cruisers[index];
    return unit.active && unit.officer.onFoot() && unit.officer.health ? &unit.officer.position : nullptr;
}

bool Pursuit::hitOfficer(unsigned index, unsigned damage) {
    if (!officer(index)) return false;
    auto& person = cruisers[index].officer;
    person.health -= std::min(person.health, damage);
    person.stunned = 30;
    person.aim = person.flash = 0;
    if (!person.health) {
        person.phase = Cruiser::Officer::Phase::Down;
        person.stunned = person.timer = 0;
        person.engaged = false;
        person.pose = kDownPose;
        drops->dropWeapon(person.position, pistolId, person.rounds);
#ifdef CITY_VERIFY
        ++officerKills;
        lastDropRounds = person.rounds;
#endif
        person.rounds = 0;
    }
#ifdef CITY_VERIFY
    ++officerHits;
#endif
    return true;
}

bool Pursuit::closingIn() const {
    return (air.active && air.sight) || std::any_of(cruisers.begin(), cruisers.end(), [](const Cruiser& unit) {
        return unit.active && (unit.officer.onFoot() ? unit.officer.aiming() : unit.sight);
    });
}

const Vehicle* Pursuit::roadObstacle(const StreetPosition& point, float padding, const Vehicle* ignore) const {
    for (const auto& unit : cruisers) {
        if (unit.active && &unit.car != ignore && unit.car.overlaps(point, padding)) return &unit.car;
    }
    return nullptr;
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
    const bool approachOnFoot = ticks >= 115 && distance <= square(3000);
    if ((!nearPlayer && !approachOnFoot) ||
        std::abs(p.height - city.player().height) > 160) return false;
    for (auto door : {streetOffset(p, -172, -25), streetOffset(p, 172, -25),
                      streetOffset(p, 0, -285)}) {
        if (streetDistanceSquared(door, city.player()) < square(80) ||
            !city.placeOnFoot(door) || traffic.blocksRoadVehicle(door, 30)) continue;
        if (std::abs(car.speed) > 8) {
            car.speed *= .42f;
            return false;
        }
        door.yaw = heading(door, city.player());
        officer.position = officer.door = door;
        officer.phase = Officer::Phase::Exit;
        officer.timer = 24;
        officer.pose = 30;
        car.speed = car.steering = 0;
#ifdef CITY_VERIFY
        ++fleet.exits;
#endif
        return true;
    }
    return false;
}

unsigned Pursuit::Cruiser::updateOfficer(Pursuit& fleet, const City& city, const Traffic& traffic,
                                           const StreetPosition* exposed, unsigned variation) {
    using Phase = Officer::Phase;
    auto& p = officer.position;
    if (officer.flash) --officer.flash;
    if (officer.stunned) {
        officer.pose = 16 + (30 - officer.stunned) / 5;
        --officer.stunned;
        return 0;
    }
    const float distance = streetDistanceSquared(p, city.player());
    if (officer.phase == Phase::Down) {
        officer.pose = kDownPose + officer.timer * (kDownPoses - 1) / kDownFrames;
        if (officer.timer < kDownFrames) ++officer.timer;
        if (distance > square(2700)) active = false;
        return 0;
    }
    if (officer.phase == Phase::Exit) {
        officer.pose = 30 + (24 - officer.timer) / 4;
        if (!--officer.timer) {
            officer.phase = Phase::Fight;
            officer.timer = 10 + 5 * variation;
        }
        return 0;
    }
    if (!exposed || distance > square(3650) || std::abs(exposed->height - p.height) > 390) {
        if (officer.phase != Phase::Return) {
            officer.phase = Phase::Return;
            officer.timer = 205;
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
            officer.pose = (ticks / 3) % 16;
            return;
        }
        officer.pose = 28;
    };
    if (officer.phase == Phase::Return) {
        officer.engaged = false;
        officer.aim = 0;
        if (streetDistanceSquared(p, officer.door) < square(90)) {
            officer.phase = Phase::Seated;
            officer.flash = officer.stunned = officer.timer = 0;
        } else if (!--officer.timer) {
            active = false;
        } else {
            stepToward(officer.door);
        }
        return 0;
    }

    if (!officer.rounds) {
        officer.engaged = false;
        officer.aim = 0;
        officer.pose = 28;
        return 0;
    }
    auto eye = p;
    eye.height += 139;
    if (distance >= square(kShotRange) || !city.collisionReady(p)) {
        officer.engaged = false;
    } else if ((ticks + variation) % 4 == 0) {
        officer.engaged = !city.projectileBlocked(eye, *exposed);
    }
    if (!officer.engaged) {
        officer.aim = 0;
        if (distance > square(135)) stepToward(city.player());
        else officer.pose = 28;
        return 0;
    }
    p.yaw = heading(p, *exposed);
    officer.pose = 29;
    if (officer.timer) {
        --officer.timer;
        return 0;
    }
    if (++officer.aim == 17) officer.aimPoint = *exposed;
    if (officer.aim < 24) return 0;
    officer.aim = 0;
    --officer.rounds;
    officer.timer = 42 - 3 * fleet.stars + 6 * variation;
    officer.flash = 4;
#ifdef CITY_VERIFY
    ++fleet.shots;
#endif
    if (streetDistanceSquared(officer.aimPoint, *exposed) > square(91) ||
        std::abs(officer.aimPoint.height - exposed->height) > 60 ||
        city.projectileBlocked(eye, officer.aimPoint) || city.projectileBlocked(eye, *exposed)) return 0;
#ifdef CITY_VERIFY
    ++fleet.hits;
#endif
    return 8 + 2 * fleet.stars;
}

void Pursuit::updateAircraft(const City& city, const StreetCamera& camera) {
    const auto& player = city.player();
    if (air.active && streetDistanceSquared(air.position, player) > square(14500)) air = {};
    if (!air.active) {
        if (unseen >= kEscapeFrames / 2 || ticks % 18 != 0) return;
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
    const auto goal = streetOffset(player, air.side * 720, 2240);
    const float dx = goal.x - p.x, dy = goal.y - p.y;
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
        const float height = std::max(player.height + 620, floor + 535);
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
    const float turn = std::remainder(heading(p, player) - p.yaw, kCircle);
    p.yaw += std::clamp(turn, -.067f, .067f);
    air.rotor = std::fmod(air.rotor + .34f, kCircle);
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

unsigned Pursuit::update(const City& city, const Traffic& traffic, const StreetCamera& camera,
                         bool onLand, const StreetPosition* exposed) {
    if (!stars) return 0;
    ++ticks;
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
    unsigned damage = 0;
    unsigned deployed = std::count_if(cruisers.begin(), cruisers.end(), [](const Cruiser& unit) {
        return unit.active && unit.officer.onFoot() && unit.officer.health;
    });
    for (unsigned i = 0; i < stars; ++i) {
        auto& unit = cruisers[i];
        if (unit.active && unit.officer.onFoot()) {
            ++unit.ticks;
            damage += unit.updateOfficer(*this, city, traffic, exposed, i);
            if (unit.officer.aiming()) tracking = true;
        } else if (unit.active) {
            if (unit.update(*this, city, traffic, camera, onLand)) tracking = true;
            if (unit.active && onLand && exposed && deployed < kFootUnits && unit.disembark(*this, city, traffic)) {
                ++deployed;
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
    if (stars == kMaxLevel) updateAircraft(city, camera);
    if (tracking || (air.active && air.sight)) unseen = 0;
    else if (++unseen >= kEscapeFrames) reset();
    return damage;
}

Pursuit::DrawPlan Pursuit::plan(const StreetCamera& camera, unsigned budget) const {
    DrawPlan plan;
    for (unsigned i = 0; i < stars; ++i) {
        const auto& unit = cruisers[i];
        const auto& officer = unit.officer;
        if (!unit.active || !officer.onFoot() || !streetVisible(camera, officer.position, 165, 3250)) continue;
        const auto* actor = models->get(officerIds[i % officerIds.size()], true);
        if (!actor || actor->frames() < kDownPose + kDownPoses || actor->faces(true) > budget - plan.faces) continue;
        auto& ped = plan.foot[i];
        ped.model = actor;
        ped.pose = officer.pose;
        plan.faces += actor->faces(true);
        if (officer.aiming()) {
            if (!plan.sidearm) plan.sidearm = models->get(pistolId, true);
            if (plan.sidearm && plan.sidearm->faces(true) <= budget - plan.faces) {
                plan.faces += plan.sidearm->faces(true);
                ped.armed = true;
                if (officer.flash && kShotFaces <= budget - plan.faces) {
                    ped.flash = true;
                    plan.faces += kShotFaces;
                }
            }
        }
    }
    const StreetPosition eye{camera.x, camera.y};
    const float airDistance = streetDistanceSquared(eye, air.position);
    if (air.active && streetVisible(camera, air.position, 500, 9300)) {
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
    const unsigned lowFaces = model.triangleCount(true), highFaces = model.triangleCount(false);
    while (plan.cars < count && lowFaces <= budget - plan.faces) {
        plan.ground[visible[plan.cars++].index] = kLod;
        plan.faces += lowFaces;
    }
    // Fit visible units at low detail first. Spend remaining triangles on the nearest model.
    if (plan.cars && visible.front().distance < square(1850) && highFaces - lowFaces <= budget - plan.faces) {
        plan.ground[visible.front().index] = kFull;
        plan.faces += highFaces - lowFaces;
    }
    if (plan.air && airDistance < square(2400)) {
        const unsigned upgrade = plan.air->faces(false) - plan.air->faces(true);
        if (upgrade <= budget - plan.faces) {
            plan.airLod = false;
            plan.faces += upgrade;
        }
    }
    for (unsigned i = 0; i < plan.cars; ++i) if (plan.ground[visible[i].index] == kLod) plan.lod = true;
    plan.lod |= plan.airLod;
    return plan;
}

void Pursuit::draw(DrawPlan plan, int originX, int originY) const {
    for (unsigned i = 0; i < plan.ground.size(); ++i) {
        if (plan.ground[i]) model.draw(cruisers[i].car, originX, originY, 44, plan.ground[i] == kLod, false);
    }
    if (plan.air) plan.air->draw(air.position, originX, originY, 45, plan.airLod, 0, air.rotor);
    for (unsigned i = 0; i < plan.foot.size(); ++i) {
        const auto& ped = plan.foot[i];
        if (!ped.model) continue;
        const auto& p = cruisers[i].officer.position;
        glPushMatrix();
        glTranslatef32(std::lround((p.x - originX) * kFixed), std::lround(p.height * kFixed),
                       std::lround(-(p.y - originY) * kFixed));
        glRotateYi(int(-p.yaw * (DEGREES_IN_CIRCLE / kCircle)));
        glColor(RGB15(31, 31, 31));
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(48) | POLY_CULL_NONE);
        ped.model->drawHere(true, ped.pose);
        if (ped.armed) {
            const auto& grip = ped.model->handgunGrip();
            const auto& center = plan.sidearm->weaponCenter();
            glTranslatef32(std::lround((grip[0] + center[2]) * kFixed), std::lround((grip[1] + center[1]) * kFixed),
                           std::lround((grip[2] - center[0]) * kFixed));
            glPushMatrix();
            glRotateYi(DEGREES_IN_CIRCLE / 4);
            plan.sidearm->drawHere(true);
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

