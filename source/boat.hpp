#pragma once

#include "vehicle.hpp"
#include "roster.hpp"
#include "spawns.hpp"

class Boat {
public:
    static constexpr unsigned kTextureBytes = 8192;

    bool load();
    void reset();
    bool assignSpawn(const City& city, const SpawnMap& spawns, Roster::Id id = Roster::kNone);
    Roster::Id variant() const { return variantId; }
    void appearance(const Roster::Model* model);
    bool board(City& city);
    bool disembark(City& city);
    void abandon() { boarded = false; speed = rudder = 0; }
    void drive(City& city, unsigned held);
    bool inReach(const StreetPosition& swimmer) const;
    bool blocksSwimmer(const StreetPosition& swimmer) const;
    bool visible(const City& city, const StreetCamera& camera);
    StreetPosition rider(unsigned frame) const;
    StreetPosition wake() const;
    void draw(int originX, int originY, unsigned frame) const;

    bool occupied() const { return boarded; }
    bool moving() const;
    unsigned triangleCount() const { return visual ? visual->faces(distant) : hull.triangles; }
    int speedKmh() const;
#if defined(ROSTER_VERIFY) || defined(SPAWNS_VERIFY)
    const StreetPosition& testPosition() const { return position; }
#endif
    bool reversing() const { return speed < 0; }

private:
    bool placeHull(const City& city, StreetPosition& candidate) const;
    bool aroundHull(const StreetPosition& point, float side, float length) const;
    float bob(unsigned frame) const;

    TexturedMesh hull;
    StreetPosition position;
    std::array<s16, 3> seat{};
    bool boarded = false, placed = false;
    bool distant = false;
    float speed = 0, rudder = 0;
    float halfLength = 466;
    Roster::Id variantId = Roster::kNone;
    const Roster::Model* visual = nullptr;
};
