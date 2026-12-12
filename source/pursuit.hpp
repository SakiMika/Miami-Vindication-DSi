#pragma once

#include "traffic.hpp"

class Pickups;

class Pursuit {
public:
    static constexpr unsigned kMaxLevel = 5;

    struct DrawPlan {
        struct Pedestrian { const Roster::Model* model = nullptr; unsigned pose = 0; bool armed = false, flash = false; };
        std::array<u8, kMaxLevel> ground{};
        std::array<Pedestrian, kMaxLevel> foot{};
        const Roster::Model* air = nullptr;
        const Roster::Model* sidearm = nullptr;
        unsigned cars = 0;
        unsigned faces = 0;
        bool lod = false, airLod = false;
    };

    bool load(Roads& network, Roster& roster, Pickups& pickups);
    void reset();
    void report(const StreetPosition& player);
    unsigned update(const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand,
                    const StreetPosition* exposed);
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(DrawPlan drawPlan, int originX, int originY) const;
    const Vehicle* roadObstacle(const StreetPosition& point, float padding, const Vehicle* ignore = nullptr) const;
    unsigned level() const { return stars; }
    bool closingIn() const;
    const StreetPosition* cruiser(unsigned index = 0) const;
    const StreetPosition* officer(unsigned index) const;
    bool hitOfficer(unsigned index, unsigned damage);
    const StreetPosition* aircraft() const { return air.active ? &air.position : nullptr; }
#ifdef CITY_VERIFY
    unsigned laneChanges = 0, routesFound = 0, passes = 0, completedPasses = 0, spawns = 0, airDispatches = 0;
    unsigned exits = 0, shots = 0, hits = 0, officerHits = 0, officerKills = 0, lastDropRounds = 0;
#ifdef LANES_VERIFY
    bool testStart(const City& city, Roads::Id road, float along);
#endif
#endif

private:
    struct Pass {
        float from = 0, enter = 0, leave = 0, end = 0;
        float initial = 0, side = 0;
    };
    struct Cruiser {
        struct Officer {
            enum class Phase { Seated, Exit, Fight, Return, Down };
            StreetPosition position, door, aimPoint;
            Phase phase = Phase::Seated;
            unsigned timer = 0, aim = 0, flash = 0, stunned = 0, health = 3;
            unsigned rounds = 2 * weaponSpec(Weapon::Pistol).capacity;
            unsigned pose = 28;
            bool engaged = false;
            bool onFoot() const { return phase != Phase::Seated; }
            bool aiming() const { return phase == Phase::Fight && engaged && !stunned; }
        };
        Vehicle car;
        Roads::Id lane = Roads::kNone, nextLane = Roads::kNone;
        Roads::Route route;
        unsigned routeStep = 0, lastPlan = 0, ticks = 0, blocked = 0, reverse = 0;
        Pass passing;
        int waypoint = -1, detour = 0;
        unsigned detourFrames = 0;
        bool active = false, sight = false, waitingForCollision = false;
        Officer officer;

        bool spawn(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetCamera& camera, unsigned sampleBase);
        bool update(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand);
        bool disembark(Pursuit& fleet, const City& city, const Traffic& traffic);
        unsigned updateOfficer(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetPosition* exposed,
                               unsigned variation);
        void follow(const Pursuit& fleet, const City& city, const Traffic& traffic,
                    const StreetPosition& destination, float stoppingDistance);
        bool move(const Pursuit& fleet, const City& city, const Traffic& traffic, float speed, float turn);
        bool followRoad(Pursuit& fleet, const City& city, const Traffic& traffic);
        void planRoute(Pursuit& fleet, const Traffic& traffic, Roads::Match targetLane);
        void findPassingLane(Pursuit& fleet, const City& city, const Traffic& traffic);
        StreetPosition passingPoint(const Roads& roads, const Pass& pass, float along) const;
        void passObstacle(const Pursuit& fleet, const City& city, const Traffic& traffic);
        const Vehicle* obstacle(const Pursuit& fleet, const Traffic& traffic, const StreetPosition& point,
                                float padding) const;
    };
    struct AirSupport {
        StreetPosition position;
        float vx = 0, vy = 0, rotor = 0;
        int side = 1;
        bool active = false, sight = false;
    };
    void updateAircraft(const City& city, const StreetCamera& camera);

    VehicleModel model;
    Roads* roads = nullptr;
    Roster* models = nullptr;
    Pickups* drops = nullptr;
    Roster::Id aircraftId = Roster::kNone, pistolId = Roster::kNone;
    std::array<Roster::Id, 2> officerIds{Roster::kNone, Roster::kNone};
    std::array<Cruiser, kMaxLevel> cruisers{};
    AirSupport air;
    StreetPosition target;
    std::array<StreetPosition, 12> trail{};
    unsigned trailNext = 0, trailCount = 0;
    unsigned stars = 0, unseen = 0, ticks = 0;
};
