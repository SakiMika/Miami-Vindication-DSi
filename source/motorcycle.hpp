#pragma once

#include "vehicle.hpp"

class Traffic;

class Motorcycle {
public:
    static constexpr unsigned kTextureBytes = 5120;

    bool load();
    void reset();
    bool mount(City& city);
    bool dismount(City& city, const Traffic& traffic);
    float ride(City& city, const Traffic& traffic, unsigned held);
    bool inReach(const StreetPosition& person) const;
    bool blocksWalker(const StreetPosition& person) const;
    bool visible(const City& city, const StreetCamera& camera);
    StreetPosition rider() const;
    void draw(int originX, int originY) const;

    bool occupied() const { return mounted; }
    bool reversing() const { return bike.speed < 0; }
    float bank() const { return lean; }
    int speedKmh() const { return bike.speedKmh(); }
    unsigned triangleCount() const { return body.triangles + 2 * wheel.triangles; }

private:
    bool place(const City& city);
    bool aroundBike(const StreetPosition& p, float width, float length) const;

    Vehicle bike;
    TexturedMesh body, wheel;
    std::array<coast::Point, 2> pivots{};
    std::array<s16, 3> seat{};
    float lean = 0;
    bool placed = false, mounted = false;
};
