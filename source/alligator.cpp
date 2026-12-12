#include "alligator.hpp"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kCircle = 6.283185307f;
constexpr float square(float n) { return n * n; }
}

bool Alligator::spawn(const City& city, const SpawnMap& spawns, unsigned variation) {
    const auto& player = city.player();
    for (const auto& zone : spawns.zones()) {
        if (zone.category != SpawnMap::District::Alligator) continue;
        const float x = std::clamp(player.x, float(zone.left), float(zone.right));
        const float y = std::clamp(player.y, float(zone.south), float(zone.north));
        if (streetDistanceSquared(player, {x, y}) > square(2800)) continue;
        for (float range : {650.0f, 1150.0f, 1720.0f, 2520.0f}) {
            for (unsigned i = 0; i < 12; ++i) {
                auto p = player;
                p.yaw += kCircle * (i + .125f * (variation % 8)) / 12;
                p = streetOffset(p, 0, range);
                if (!zone.contains(p)) continue;
                const bool wet = city.placeOnWater(p, 62);
                if (!wet && (range < 1150 || !city.placeOnFoot(p))) continue;
                if (!zone.contains(p)) continue;
                p.yaw = std::atan2(player.x - p.x, player.y - p.y);
                location = p;
                active = true;
                moving = false;
                inWater = wet;
                cooldown = 48;
                bite = 0;
                return true;
            }
        }
    }
    return false;
}

unsigned Alligator::update(const City& city, const SpawnMap& spawns, bool vulnerable, unsigned frame) {
    const auto& player = city.player();
    if (active && streetDistanceSquared(location, player) > square(5150)) reset();
    if (!active && vulnerable && frame % 90 == 0) spawn(city, spawns, frame / 90);
    if (!active) return 0;
    moving = false;
    if (cooldown) --cooldown;
    const float distance = streetDistanceSquared(location, player);
    const bool closeHeight = std::abs(location.height - player.height) < 106;
    if (bite) {
        --bite;
        return bite == 17 && vulnerable && closeHeight && distance < square(275) &&
               city.clearSight(location, player) ? 14 : 0;
    }
    if (!vulnerable || !closeHeight || distance > square(1550)) return 0;
    const float goal = std::atan2(player.x - location.x, player.y - location.y);
    const float error = std::remainder(goal - location.yaw, kCircle);
    location.yaw += std::clamp(error, -.075f, .075f);
    if (distance < square(205)) {
        if (!cooldown && std::abs(error) < .9f) {
            bite = 33;
            cooldown = 100;
        }
        return 0;
    }
    for (float turn : {0.0f, .44f, -.44f}) {
        auto p = location;
        p.yaw += turn;
        p = streetOffset(p, 0, inWater ? 6.4f : 5.3f);
        auto water = p;
        if (city.placeOnWater(water, 39) && std::abs(water.height - p.height) <= 56) {
            location = water;
            moving = inWater = true;
            break;
        }
        if (city.placeOnFoot(p) && std::abs(p.height - location.height) <= 58) {
            location = p;
            moving = true;
            inWater = false;
            break;
        }
    }
    return 0;
}

unsigned Alligator::prepare(Roster& roster, const StreetCamera& camera, unsigned budget) {
    visual = nullptr;
    if (!active || !streetVisible(camera, location, 320, 3850)) return 0;
    const auto* model = roster.get(roster.pick(Roster::Kind::Alligator, 0));
    if (!model || model->faces(true) > budget) return 0;
    visual = model;
    lod = model->faces(false) > budget || streetDistanceSquared(location, {camera.x, camera.y}) > square(1350);
    return model->faces(lod);
}

void Alligator::draw(const City& city, unsigned frame) const {
    if (!visual) return;
    const unsigned pose = bite ? 18 + (33 - bite) * 8 / 33 : !inWater && moving ? 26 + frame / 5 % 8 :
                          moving ? frame / 6 % 12 : 12 + frame / 8 % 6;
    auto p = location;
    if (inWater) p.height -= 8;
    visual->draw(p, city.renderOriginX(), city.renderOriginY(), 54, lod, pose);
}
