#pragma once

#include "roster.hpp"

class Metro {
public:
    bool load();
    void update();
    unsigned prepare(Roster& roster, const StreetCamera& camera, unsigned budget);
    void draw(const City& city) const;
    const StreetPosition& position() const { return routes[0].position; }

private:
    struct Point { s32 x, y, z; };
    struct Train {
        std::vector<Point> track;
        StreetPosition position;
        unsigned segment = 0, wait = 0;
        float distance = 0;
        bool visible = false;
    };
    std::array<Train, 2> routes;
    const Roster::Model* model = nullptr;
};
