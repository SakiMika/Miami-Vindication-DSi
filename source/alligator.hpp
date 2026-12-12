#pragma once

#include "spawns.hpp"

class Alligator {
public:
    void reset() { *this = {}; }
    bool spawn(const City& city, const SpawnMap& spawns, unsigned variation = 0);
    unsigned update(const City& city, const SpawnMap& spawns, bool vulnerable, unsigned frame);
    unsigned prepare(Roster& roster, const StreetCamera& camera, unsigned budget);
    void draw(const City& city, unsigned frame) const;
    const StreetPosition* position() const { return active ? &location : nullptr; }

private:
    StreetPosition location;
    unsigned bite = 0, cooldown = 0;
    bool active = false, inWater = true, moving = false, lod = false;
    const Roster::Model* visual = nullptr;
};
