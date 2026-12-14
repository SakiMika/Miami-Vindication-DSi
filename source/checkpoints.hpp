#pragma once

#include "vehicle.hpp"

class Checkpoints {
public:
    static constexpr unsigned kTextureBytes = 128;
    static constexpr unsigned kCount = 7;

    struct DrawPlan {
        unsigned mask = 0, triangles = 0;
        const StreetPosition* custom = nullptr;
    };

    bool load();
    void reset(const StreetPosition& start);
    void useStart() { selected = 0; }
    void select(unsigned number) { if (number && number <= points.size()) selected = number - 1; }
    bool update(const City& city, bool onFoot);
    bool reached(const City& city, unsigned number) const;
    const StreetPosition& current() const { return points[selected].position; }
    const StreetPosition& position(unsigned number) const { return points[number - 1].position; }
    unsigned number() const { return selected + 1; }
    const StreetPosition* otherNearby(const StreetPosition& from) const;
    DrawPlan plan(const StreetCamera& camera, unsigned budget, unsigned objective, const StreetPosition* marker) const;
    void draw(const DrawPlan& plan, const City& city, unsigned frame, unsigned objective) const;

private:
    struct Point {
        StreetPosition position;
        bool grounded = false;
    };
    std::array<Point, kCount> points{{
        {{0, 0}}, {{1070, 390}}, {{5320, -2670}}, {{10200, -2750}},
        {{-2420, 550}}, {{-9400, 1480}}, {{22000, -6500}},
    }};
    TexturedMesh arrow;
    unsigned selected = 0;
};
