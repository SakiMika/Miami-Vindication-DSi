#pragma once

#include "vehicle.hpp"

class Boat {
public:
    static constexpr unsigned kTextureBytes = 8192;

    bool load();
    void reset();
    bool board(City& city);
    bool disembark(City& city);
    void drive(City& city, unsigned held);
    bool inReach(const StreetPosition& swimmer) const;
    bool blocksSwimmer(const StreetPosition& swimmer) const;
    bool visible(const City& city, const StreetCamera& camera);
    StreetPosition rider(unsigned frame) const;
    StreetPosition wake() const;
    void draw(int originX, int originY, unsigned frame) const;

    bool occupied() const { return boarded; }
    bool moving() const;
    unsigned triangleCount() const { return hull.triangles; }
    int speedKmh() const;
    bool reversing() const { return speed < 0; }

private:
    bool placeHull(const City& city, StreetPosition& candidate) const;
    bool aroundHull(const StreetPosition& point, float side, float length) const;
    float bob(unsigned frame) const;

    TexturedMesh hull;
    StreetPosition position;
    std::array<s16, 3> seat{};
    bool boarded = false;
    float speed = 0, rudder = 0;
};
