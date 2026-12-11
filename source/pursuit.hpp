#pragma once

#include "traffic.hpp"

class Pursuit {
public:
    struct DrawPlan {
        unsigned faces = 0;
        bool lod = false;
    };

    bool load() { return model.load(VehicleModel::Skin::Police); }
    void reset();
    void report(const StreetPosition& player);
    void update(const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand);
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(DrawPlan drawPlan, int originX, int originY) const;
    bool blocksOnFoot(const StreetPosition& position) const { return active && car.overlaps(position, 23); }
    unsigned level() const { return stars; }
    bool closingIn() const { return active && sight; }
    const StreetPosition* cruiser() const { return active ? &car.position : nullptr; }

private:
    bool spawn(const City& city, const Traffic& traffic, const StreetCamera& camera);
    void follow(const City& city, const Traffic& traffic, const StreetPosition& destination, float stoppingDistance);
    bool move(const City& city, const Traffic& traffic, float speed, float turn);

    VehicleModel model;
    Vehicle car;
    StreetPosition target;
    std::array<StreetPosition, 12> trail{};
    unsigned trailNext = 0, trailCount = 0;
    int waypoint = -1;
    unsigned stars = 0, unseen = 0, ticks = 0, blocked = 0, reverse = 0;
    int detour = 0;
    unsigned detourFrames = 0;
    bool active = false, sight = false;
};
