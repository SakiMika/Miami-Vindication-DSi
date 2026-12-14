#pragma once

#include "vehicle.hpp"
#include "roster.hpp"
#include "spawns.hpp"

class Traffic;
class VehicleFires;

class Motorcycle {
public:
    static constexpr unsigned kTextureBytes = 5120;

    bool load();
    void reset();
    bool assignSpawn(const City& city, const Traffic& traffic, const SpawnMap& spawns, Roster::Id id = Roster::kNone);
    Roster::Id variant() const { return variantId; }
#if defined(ROSTER_VERIFY) || defined(SPAWNS_VERIFY)
    const StreetPosition& testPosition() const { return bike.position; }
#endif
    void appearance(const Roster::Model* model) { visual = model; }
    bool mount(City& city);
    bool dismount(City& city, const Traffic& traffic);
    void park();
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
    unsigned triangleCount() const { return visual ? visual->faces(distant) : body.triangles + 2 * wheel.triangles; }
    unsigned health() const { return bike.health(); }
    void damageFromBlast(const City& city, const Blast& blast) { if (placed) bike.damageFromBlast(city, blast); }
    void collectVehicles(VehicleFires& fires);
    bool burning() const { return placed && bike.burning(); }

private:
    bool aroundBike(const StreetPosition& p, float width, float length) const;

    Vehicle bike;
    TexturedMesh body, wheel;
    std::array<coast::Point, 2> pivots{};
    std::array<s16, 3> seat{};
    float lean = 0;
    bool placed = false, mounted = false;
    bool distant = false;
    Roster::Id variantId = Roster::kNone;
    const Roster::Model* visual = nullptr;
};
