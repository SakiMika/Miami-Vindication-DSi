#pragma once

#include "vehicle.hpp"

class Checkpoints {
public:
    static constexpr unsigned kTextureBytes = 128;
    static constexpr unsigned kCount = 7;

    struct DrawPlan {
        unsigned mask = 0, triangles = 0;
    };

    bool load();
    void reset(const StreetPosition& start);
    void useStart() { selected = 0; }
    bool update(const City& city, bool onFoot);
    const StreetPosition& current() const { return points[selected].position; }
    unsigned number() const { return selected + 1; }
    const StreetPosition* otherNearby(const StreetPosition& from) const;
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(const DrawPlan& plan, const City& city, unsigned frame) const;

private:
    bool reached(const City& city, unsigned number) const;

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
