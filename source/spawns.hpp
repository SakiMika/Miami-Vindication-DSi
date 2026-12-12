#pragma once

#include "roster.hpp"

#include <algorithm>
#include <cmath>

class SpawnMap {
public:
    enum class Site : u8 { Parked, AmbientBoat, Roadblock };
    enum class District : u8 { Road, Pedestrian, Alligator, Boat };
    static constexpr u16 kNoSite = 0xffff;
    static constexpr unsigned kMaxPickups = 160;

    struct Pickup {
        s32 x, y;
        s16 z;
        u16 source, respawnFrames, amount;
        Roster::Id asset;
        StreetPosition position() const { return {float(x), float(y), float(z)}; }
    };
    struct Point {
        s32 x, y;
        s16 z, yaw;
        u16 source, pool;
        u8 count;
        Site category;
        StreetPosition position() const;
    };
    struct Zone {
        s32 left, south, right, north;
        s16 bottom, top;
        u16 source, pool;
        u8 count;
        District category;
        bool contains(const StreetPosition& p) const;
    };
    struct Choice {
        const Point* point = nullptr;
        Roster::Id asset = Roster::kNone;
        StreetPosition position;
    };
    static_assert(sizeof(Pickup) == 20 && sizeof(Point) == 20 && sizeof(Zone) == 28);

    bool load(const Roster& roster);
    const std::vector<Pickup>& pickups() const { return items; }
    const std::vector<Point>& points() const { return locations; }
    const std::vector<Zone>& zones() const { return volumes; }
    Roster::Id districtModel(District district, Roster::Kind kind, const StreetPosition& p, unsigned variation,
                             Roster::Id requested = Roster::kNone) const;

    template<class Fits>
    Choice nearest(const StreetPosition& around, Roster::Kind kind, float minDistance, float maxDistance,
                   bool roadblocks, Roster::Id requested, Fits fit) const {
        Choice chosen;
        float best = maxDistance * maxDistance;
        for (const auto& point : locations) {
            if (point.category == Site::Roadblock && !roadblocks) continue;
            auto position = point.position();
            const float distance = streetDistanceSquared(position, around);
            if (distance >= best || distance < minDistance * minDistance ||
                std::abs(position.height - around.height) > (kind == Roster::Kind::Helicopter ? 11200 : 1100)) continue;
            auto model = pool[point.pool + (u32(point.source) * 2654435761u) % point.count];
            if (requested != Roster::kNone) {
                const auto* first = pool.data() + point.pool;
                if (std::find(first, first + point.count, requested) == first + point.count) continue;
                model = requested;
            }
            if (index->entry(model).kind != kind || !fit(point, position, model)) continue;
            chosen = {&point, model, position};
            best = distance;
        }
        return chosen;
    }

private:
    const Roster* index = nullptr;
    std::vector<Pickup> items;
    std::vector<Point> locations;
    std::vector<Zone> volumes;
    std::vector<Roster::Id> pool;
};
