#pragma once

#include "roads.hpp"
#include "vehicle.hpp"

class Pursuit;
class Traffic;
class VehicleFires;

class Roadblocks {
public:
    static constexpr unsigned kMax = 2, kCarsPer = 2;
    static constexpr unsigned kMinStars = 4;

    bool load(const Roads& roads);
    void reset() { active = {}; }
    void update(const City& city, const Traffic& traffic, const Pursuit& pursuit, const Roads& roads,
                const StreetCamera& camera, unsigned stars, unsigned ticks, bool onLand);
    const StreetPosition* position(unsigned index) const;
    unsigned dispatch(unsigned index) const { return active[index].dispatch; }
    const Vehicle* vehicle(unsigned index, unsigned car) const;
    const Vehicle* obstacle(const StreetPosition& point, float padding, const Vehicle* ignore) const;
    void damageFromBlast(const City& city, const Blast& blast);
    void collectVehicles(VehicleFires& fires);
#if defined(ROADBLOCK_VERIFY) || defined(GUARDS_VERIFY)
    unsigned siteCount() const { return sites.size(); }
    Roads::Id approach(unsigned index) const { return active[index].site ? active[index].site->approach : Roads::kNone; }
#endif

private:
    struct Pad {
        s32 x, y;
        s16 z, yaw;
        StreetPosition position() const;
    };
    struct Site {
        std::array<Pad, kCarsPer> pads;
        Roads::Id approach, junction;
        std::array<u16, kCarsPer> source;
        StreetPosition center() const;
    };
    static_assert(sizeof(Site) == 32);

    struct Block {
        const Site* site = nullptr;
        std::array<Vehicle, kCarsPer> cars{};
        StreetPosition center;
        unsigned dispatch = 0;
    };
    std::array<Block, kMax> active{};
    std::vector<Site> sites;
};
