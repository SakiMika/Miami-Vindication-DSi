#pragma once

#include "city.hpp"

struct Blast {
    StreetPosition center;
    float radius = 1000;
    unsigned personPower = 112, vehiclePower = 136;

    static Blast fromVehicle(const StreetPosition& position) { return {position, 800, 105, 205}; }
    unsigned damage(const City& city, StreetPosition target, unsigned peak) const;
};
