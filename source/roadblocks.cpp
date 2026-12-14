#include "roadblocks.hpp"

#include "pursuit.hpp"
#include "traffic.hpp"
#include "vehicle-fires.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float square(float n) { return n * n; }
}

StreetPosition Roadblocks::Pad::position() const {
    return {float(x), float(y), float(z), yaw * (3.141592654f / 180)};
}

StreetPosition Roadblocks::Site::center() const {
    return {0.5f * (pads[0].x + pads[1].x), 0.5f * (pads[0].y + pads[1].y),
            0.5f * (pads[0].z + pads[1].z)};
}

bool Roadblocks::load(const Roads& roads) {
    reset();
    FILE* file = std::fopen("nitro:/city/roadblocks.bin", "rb");
    if (!file) return false;
    char magic[4];
    u16 header[2];
    bool ok = std::fread(magic, 1, sizeof magic, file) == sizeof magic && !std::memcmp(magic, "MRK1", 4) &&
              std::fread(header, sizeof(u16), 2, file) == 2 && header[0] && header[0] <= 4096 && !header[1];
    if (ok) {
        sites.resize(header[0]);
        ok = std::fread(sites.data(), sizeof(Site), sites.size(), file) == sites.size() && std::fgetc(file) == EOF;
    }
    std::fclose(file);
    if (ok) ok = std::all_of(sites.begin(), sites.end(), [&](const Site& site) {
        return site.approach < roads.laneCount() && site.junction != Roads::kNone &&
               site.junction == roads.junctionAtEnd(site.approach) &&
               std::all_of(site.pads.begin(), site.pads.end(), [](const Pad& pad) { return pad.yaw >= 0 && pad.yaw < 360; });
    });
    if (!ok) sites.clear();
    return ok;
}

const StreetPosition* Roadblocks::position(unsigned index) const {
    return active[index].site ? &active[index].center : nullptr;
}

const Vehicle* Roadblocks::vehicle(unsigned index, unsigned car) const {
    return active[index].site ? &active[index].cars[car] : nullptr;
}

const Vehicle* Roadblocks::obstacle(const StreetPosition& point, float padding, const Vehicle* ignore) const {
    for (const auto& block : active) {
        if (!block.site) continue;
        for (const auto& car : block.cars) {
            if (&car != ignore && car.overlaps(point, padding)) return &car;
        }
    }
    return nullptr;
}

void Roadblocks::damageFromBlast(const City& city, const Blast& blast) {
    for (auto& block : active) {
        if (!block.site) continue;
        for (auto& car : block.cars) car.damageFromBlast(city, blast);
    }
}

void Roadblocks::collectVehicles(VehicleFires& fires) {
    for (auto& block : active) {
        if (!block.site) continue;
        for (auto& car : block.cars) fires.add(car);
    }
}

void Roadblocks::update(const City& city, const Traffic& traffic, const Pursuit& pursuit, const Roads& roads,
                        const StreetCamera& camera, unsigned stars, unsigned ticks, bool onLand) {
    if (stars < kMinStars) {
        reset();
        return;
    }
    const auto& player = city.player();
    const unsigned limit = stars == kMinStars ? 1 : kMax;
    for (unsigned i = 0; i < kMax; ++i) {
        auto& block = active[i];
        if (i >= limit || (block.site && streetDistanceSquared(player, block.center) > square(8500) &&
            std::none_of(block.cars.begin(), block.cars.end(), [](const Vehicle& car) { return car.burning(); }))) {
            block = {};
        }
    }
    if (!onLand || ticks % 24) return;
    auto slot = std::find_if(active.begin(), active.begin() + limit, [](const Block& block) { return !block.site; });
    if (slot == active.begin() + limit) return;

    const float fx = std::sin(player.yaw), fy = std::cos(player.yaw);
    float best = square(6900);
    Block choice{};
    for (const auto& site : sites) {
        const auto center = site.center();
        const float dx = center.x - player.x, dy = center.y - player.y;
        const float distance = dx * dx + dy * dy;
        const float forward = dx * fx + dy * fy;
        if (distance < square(1550) || distance > square(6800) || forward < 640 ||
            std::abs(player.height - center.height) > 350 || streetVisible(camera, center, 470, 2900)) continue;
        const auto& lane = roads.lane(site.approach);
        const float approach = lane.dx * fx + lane.dy * fy;
        if (approach < -.15f || (player.x - center.x) * lane.dx + (player.y - center.y) * lane.dy > 50) continue;
        const float sideways = dx * fy - dy * fx;
        const bool authored = site.source[0] != 0xffff || site.source[1] != 0xffff;
        const float score = distance + 1.2f * sideways * sideways + square(1350) * (1 - approach) -
                            (authored ? square(900) : 0);
        if (score >= best || std::any_of(active.begin(), active.end(), [&](const Block& block) {
            return block.site &&
                   (block.site->junction == site.junction || streetDistanceSquared(center, block.center) < square(2150));
        })) continue;

        std::array<Vehicle, kCarsPer> cars{};
        bool clear = true;
        for (unsigned i = 0; i < kCarsPer; ++i) {
            auto pad = site.pads[i].position();
            if (!city.placeVehicle(pad) || std::abs(pad.height - center.height) > 55 ||
                traffic.roadObstacle(pad, 225) || pursuit.roadObstacle(pad, 225) ||
                streetDistanceSquared(pad, player) < square(1150)) {
                clear = false;
                break;
            }
            cars[i].position = pad;
        }
        if (!clear) continue;
        best = score;
        choice = {&site, cars, center, ticks};
    }
    *slot = choice;
}
