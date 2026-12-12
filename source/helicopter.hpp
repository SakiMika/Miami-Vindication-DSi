#pragma once

#include "vehicle.hpp"
#include "roster.hpp"
#include "spawns.hpp"

class Helicopter {
public:
    static constexpr unsigned kTextureBytes = 8192;

    bool load();
    void reset();
    bool assignSpawn(const City& city, const SpawnMap& spawns, Roster::Id id = Roster::kNone);
    Roster::Id variant() const { return variantId; }
#if defined(ROSTER_VERIFY) || defined(SPAWNS_VERIFY)
    const StreetPosition& testPosition() const { return position; }
#endif
    void appearance(const Roster::Model* model) { visual = model; }
    bool board(City& city);
    bool disembark(City& city);
    void abandon();
    void fly(City& city, unsigned held);
    bool visible(const City& city, const StreetCamera& camera);
    bool inReach(const StreetPosition& person) const;
    bool blocksWalker(const StreetPosition& person) const;
    StreetPosition rider() const;
    void draw(int originX, int originY) const;
    unsigned triangleCount() const;

    bool occupied() const { return piloted; }
    bool landed() const { return grounded; }
    int altitudeMeters() const;

private:
    bool fit(const City& city, StreetPosition& location, float ceiling, bool& onGround) const;
    bool aroundCabin(const StreetPosition& p, float width, float length) const;

    TexturedMesh body, rotor, tailRotor;
    std::array<coast::Point, 2> pivots{};
    std::array<s16, 3> seat{};
    StreetPosition position;
    float forward = 0, vertical = 0;
    unsigned blades = 0;
    bool piloted = false, grounded = true, placed = false;
    bool distant = false;
    Roster::Id variantId = Roster::kNone;
    const Roster::Model* visual = nullptr;
};
