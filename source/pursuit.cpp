#include "pursuit.hpp"

#include <algorithm>
#include <cmath>

namespace {

constexpr float kCircle = 6.283185307f;
constexpr unsigned kResponseFrames = 48;
constexpr unsigned kEscapeFrames = 720;
constexpr float square(float n) { return n * n; }

float heading(const StreetPosition& from, const StreetPosition& to) {
    return std::atan2(to.x - from.x, to.y - from.y);
}

}  // namespace

void Pursuit::reset() {
    stars = unseen = ticks = blocked = reverse = detourFrames = 0;
    trailNext = trailCount = 0;
    waypoint = -1;
    detour = 0;
    active = sight = false;
}

void Pursuit::report(const StreetPosition& player) {
    if (!stars) ticks = 0;
    stars = std::min(3u, stars + 1);
    unseen = 0;
    target = player;
}

bool Pursuit::spawn(const City& city, const Traffic& traffic, const StreetCamera& camera) {
    // Only use the player-centered resident cells. Vary the approach on each retry.
    const unsigned attempt = (ticks - kResponseFrames) / 12;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned sample = attempt * 4 + i;
        auto approach = target;
        approach.yaw = camera.yaw + kCircle * (sample % 19) / 19;
        auto point = streetOffset(approach, 0, -900.0f - 300.0f * (sample % 5));
        point.yaw = heading(point, target);
        if (streetVisible(camera, point, 330, 5700) || traffic.blocksRoadVehicle(point, 265) ||
            !city.placeVehicle(point)) continue;
        auto ahead = streetOffset(point, 0, 345);
        if (!city.placeVehicle(ahead)) continue;
        car = Vehicle{point};
        waypoint = -1;
        blocked = reverse = detourFrames = 0;
        detour = 0;
        return true;
    }
    return false;
}

bool Pursuit::move(const City& city, const Traffic& traffic, float speed, float turn) {
    auto next = car;
    if (!next.advance(city, speed, car.position.yaw + turn) ||
        traffic.blocksRoadVehicle(next.position, 150) ||
        next.overlaps(city.player(), 38)) return false;
    next.steering = std::clamp(turn * (speed < 0 ? -5.5f : 5.5f), -.47f, .47f);
    next.speed = speed;
    car = next;
    return true;
}

void Pursuit::follow(const City& city, const Traffic& traffic, const StreetPosition& destination,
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
        if (move(city, traffic, -12, -.056f * detour)) return;
        reverse = 0;
    }
    const float speedLimit = std::max(8.0f, (36 + 5 * stars) - 11 * std::abs(angle));
    const float speed = std::min({std::max(4.0f, car.speed + .8f), speedLimit,
                                  (distance - stoppingDistance + 65) * .11f});
    const float maxTurn = .052f + speed * .0012f;
    const float turn = detourFrames ? detour * maxTurn : std::clamp(angle, -maxTurn, maxTurn);
    if (move(city, traffic, speed, turn)) {
        if (detourFrames) --detourFrames;
        return;
    }
    // A short steering bias takes the cruiser around parked cars and street corners.
    const int side = detourFrames ? -detour : angle >= 0 ? 1 : -1;
    for (int direction : {side, -side}) {
        if (!move(city, traffic, std::min(speed, 12.0f), maxTurn * direction)) continue;
        detour = direction;
        detourFrames = 22;
        return;
    }
    car.speed = car.steering = 0;
    detour = side;
    reverse = 24;
}

void Pursuit::update(const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand) {
    if (!stars) return;
    ++ticks;
    const auto& player = city.player();
    if (onLand) {
        target = player;
        const unsigned last = (trailNext + trail.size() - 1) % trail.size();
        if ((!trailCount || streetDistanceSquared(trail[last], target) >= square(380)) &&
            ticks % 6 == 0) {
            auto road = target;
            if (city.placeVehicle(road)) {
                if (waypoint == int(trailNext)) waypoint = -1;
                trail[trailNext] = road;
                trailNext = (trailNext + 1) % trail.size();
                trailCount = std::min(trailCount + 1, unsigned(trail.size()));
            }
        }
    }

    if (active) {
        if (waypoint >= 0 && streetDistanceSquared(car.position, trail[waypoint]) < square(235)) waypoint = -1;
        if (ticks % 20 == 0) {
            const bool direct = streetDistanceSquared(car.position, target) < square(2600) &&
                                city.clearSight(car.position, target);
            sight = onLand && direct;
            waypoint = -1;
            // When a corner hides the player, try the newest reachable point on the route they took.
            if (!direct) {
                unsigned probes = 0;
                for (unsigned i = 0; i < trailCount && probes < 3; ++i) {
                    const unsigned index = (trailNext + trail.size() - 1 - i) % trail.size();
                    const float distance = streetDistanceSquared(car.position, trail[index]);
                    if (distance < square(240) || distance > square(1250)) continue;
                    ++probes;
                    if (!city.clearSight(car.position, trail[index])) continue;
                    waypoint = index;
                    break;
                }
            }
        }
        const auto previous = car.position;
        const auto& destination = waypoint < 0 ? target : trail[waypoint];
        follow(city, traffic, destination, waypoint < 0 ? 445 : 225);
        blocked = streetDistanceSquared(previous, car.position) >= 1 ||
                  streetDistanceSquared(car.position, target) < square(445) ? 0 : blocked + 1;
        const float distance = streetDistanceSquared(car.position, player);
        if (distance > square(6400) ||
            (blocked > 150 && distance > square(1700) && !streetVisible(camera, car.position, 350, 5700))) {
            active = sight = false;
        }
    }
    if (!active && onLand && unseen < kEscapeFrames / 2 &&
        ticks >= kResponseFrames && (ticks - kResponseFrames) % 12 == 0) {
        active = spawn(city, traffic, camera);
        sight = active && city.clearSight(car.position, player);
    }
    if (active && sight) unseen = 0;
    else if (++unseen >= kEscapeFrames) reset();
}

Pursuit::DrawPlan Pursuit::plan(const StreetCamera& camera, unsigned budget) const {
    if (!active || !streetVisible(camera, car.position, 370, 5700)) return {};
    const bool lod = streetDistanceSquared({camera.x, camera.y}, car.position) > square(1850) ||
                     model.triangleCount(false) > budget;
    const unsigned faces = model.triangleCount(lod);
    return faces <= budget ? DrawPlan{faces, lod} : DrawPlan{};
}

void Pursuit::draw(DrawPlan drawPlan, int originX, int originY) const {
    if (drawPlan.faces) model.draw(car, originX, originY, 44, drawPlan.lod, false);
}
