#pragma once

#include "city.hpp"

class Roads {
public:
    using Id = u16;
    static constexpr Id kNone = 0xffff;
    struct Match {
        Id lane = kNone;
        float along = 0;
    };
    struct Lane {
        Id from, to;
        u16 width;
        float length, dx, dy, yaw;
    };
    struct Route {
        std::array<Id, 32> lanes{};
        unsigned count = 0;
    };

    bool load();
    Match nearest(const StreetPosition& p, float radius, bool preferHeading = false) const;
    StreetPosition point(Id id, float along, float extraSide = 0) const;
    float along(Id id, const StreetPosition& p) const;
    float lateral(Id id, const StreetPosition& p) const;
    Id next(Id incoming, unsigned variation) const;
    bool reached(Id incoming, Id outgoing, const StreetPosition& p) const;
    StreetPosition aim(Id incoming, Id outgoing, const StreetPosition& p, float ahead) const;
    bool route(Id start, Id target, Id avoid, Route& out);
    Id junctionAtEnd(Id incoming) const;
    float junctionDistanceSquared(Id junction, const StreetPosition& p) const;
    Id reverseOf(Id lane) const;
    const Lane& lane(Id id) const { return lanes[id]; }
    unsigned laneCount() const { return lanes.size(); }

private:
    struct Node { s32 x, y; s16 z; u16 first; };
    struct QueueEntry { float estimate; Id id; };
    unsigned end(Id node) const { return node + 1u < nodes.size() ? nodes[node + 1].first : lanes.size(); }
    std::vector<Node> nodes;
    std::vector<Lane> lanes;
    std::vector<float> best;
    std::vector<Id> parent;
    std::vector<QueueEntry> queue;
};
