#pragma once

#include "vehicle.hpp"

class WeaponProjectile;

class VehicleFires {
public:
    static constexpr unsigned kCapacity = 17;

    struct DrawPlan {
        struct Effect {
            StreetPosition position;
            Vehicle::Fire stage;
            unsigned age;
            bool fire, smoke;
        };
        std::array<Effect, kCapacity> effects{};
        unsigned count = 0, faces = 0;
    };

    void add(Vehicle& car) { vehicles[count++] = &car; }
    void update();
    void damageVehicles(const City& city, const Blast& blast);
    unsigned impactCount() const { return impacts; }
    const StreetPosition& impact(unsigned index) const { return bursts[index]; }
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(const DrawPlan& plan, const WeaponProjectile& effects, int originX, int originY, unsigned frame) const;

private:
    std::array<Vehicle*, kCapacity> vehicles{};
    std::array<StreetPosition, kCapacity> bursts{};
    unsigned count = 0, impacts = 0;
};
