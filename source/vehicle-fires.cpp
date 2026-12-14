#include "vehicle-fires.hpp"

#include "weapons.hpp"

#include <algorithm>

void VehicleFires::update() {
    // Advance all fuses before applying any damage from a burst this frame.
    for (unsigned i = 0; i < count; ++i) {
        if (vehicles[i]->updateFire()) bursts[impacts++] = vehicles[i]->position;
    }
}

void VehicleFires::damageVehicles(const City& city, const Blast& blast) {
    for (unsigned i = 0; i < count; ++i) vehicles[i]->damageFromBlast(city, blast);
}

VehicleFires::DrawPlan VehicleFires::plan(const StreetCamera& camera, unsigned budget) const {
    struct Candidate { const Vehicle* car; Vehicle::Fire stage; float distance; };
    std::array<Candidate, kCapacity> visible{};
    unsigned visibleCount = 0;
    const StreetPosition eye{camera.x, camera.y};
    for (unsigned i = 0; i < count; ++i) {
        const auto& car = *vehicles[i];
        const auto stage = car.fire();
        if (stage == Vehicle::Fire::None || !streetVisible(camera, car.position, 380, 5750)) continue;
        visible[visibleCount++] = {&car, stage, streetDistanceSquared(eye, car.position)};
    }
    std::sort(visible.begin(), visible.begin() + visibleCount, [](const Candidate& a, const Candidate& b) {
        return a.stage == b.stage ? a.distance < b.distance : a.stage > b.stage;
    });
    DrawPlan result;
    constexpr unsigned faces = WeaponProjectile::kEffectFaces;
    for (unsigned i = 0; i < visibleCount && faces <= budget - result.faces; ++i) {
        const auto& candidate = visible[i];
        const bool burst = candidate.stage == Vehicle::Fire::Blast;
        const unsigned age = burst ? candidate.car->blastAge() : 0;
        const bool fire = candidate.stage == Vehicle::Fire::Burning || (burst && age < 32);
        if (fire) result.faces += faces;
        const bool smoke = faces <= budget - result.faces;
        if (smoke) result.faces += faces;
        const auto position = burst ? candidate.car->position : streetOffset(candidate.car->position, 0, 88);
        result.effects[result.count++] = {position, candidate.stage, age, fire, smoke};
    }
    return result;
}

void VehicleFires::draw(const DrawPlan& plan, const WeaponProjectile& effects, int originX, int originY,
                        unsigned frame) const {
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto& effect = plan.effects[i];
        if (effect.stage == Vehicle::Fire::Blast) {
            effects.drawCrash(effect.position, effect.age, originX, originY, effect.fire, effect.smoke);
        } else {
            effects.drawVehicleFire(effect.position, frame, originX, originY, effect.fire, effect.smoke);
        }
    }
}
