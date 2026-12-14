#pragma once

#include "traffic.hpp"
#include "roadblocks.hpp"

class Pickups;

class Pursuit {
public:
    static constexpr unsigned kMaxLevel = 5;
    static constexpr unsigned kAirTeamStart = kMaxLevel + Roadblocks::kMax * Roadblocks::kCarsPer;
    static constexpr unsigned kAirTeamSize = 2;
    static constexpr unsigned kOfficerSlots = kAirTeamStart + kAirTeamSize;
    static constexpr unsigned kAircraftHealth = 12;

    struct DrawPlan {
        struct Pedestrian {
            const Roster::Model* model = nullptr;
            const Roster::Model* weapon = nullptr;
            unsigned pose = 0;
            bool twoHanded = false, flash = false;
        };
        std::array<u8, kMaxLevel> ground{};
        std::array<Pedestrian, kOfficerSlots> foot{};
        std::array<std::array<bool, Roadblocks::kCarsPer>, Roadblocks::kMax> barriers{};
        const Roster::Model* suv = nullptr;
        const Roster::Model* air = nullptr;
        unsigned rope = kOfficerSlots;
        float ropeYaw = 0;
        unsigned cars = 0;
        unsigned faces = 0;
        bool lod = false, airLod = false, crashFire = false, crashSmoke = false;
    };

    bool load(Roads& network, Roster& roster, Pickups& pickups);
    void reset();
    void report(const StreetPosition& player);
    unsigned update(const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand,
                    const StreetPosition* exposed);
    DrawPlan plan(const StreetCamera& camera, unsigned budget, bool aircraftLocked) const;
    void draw(DrawPlan drawPlan, int originX, int originY, const WeaponProjectile& effects) const;
    const Vehicle* roadObstacle(const StreetPosition& point, float padding, const Vehicle* ignore = nullptr) const;
    unsigned level() const { return stars; }
    bool closingIn() const;
    const StreetPosition* cruiser(unsigned index = 0) const;
    const StreetPosition* roadblock(unsigned index) const { return blocks.position(index); }
    const StreetPosition* officer(unsigned index) const;
    bool hitOfficer(unsigned index, unsigned damage);
    const StreetPosition* aircraft() const { return air.active ? &air.position : nullptr; }
    const StreetPosition* airTarget() const { return stars == kMaxLevel && air.active && air.health ? &air.hull : nullptr; }
    const StreetPosition* crashPosition() const { return air.active && !air.health ? &air.position : nullptr; }
    const StreetPosition* crashImpact() const {
        return air.mode == AirSupport::Mode::Wreck && !air.maneuver ? &air.position : nullptr;
    }
    void damageFromBlast(const City& city, const Blast& blast);
    void collectVehicles(VehicleFires& fires);
    bool hitAircraft(unsigned damage);
    const StreetPosition* deployment() const { return air.mode == AirSupport::Mode::Hover ? &air.landing : nullptr; }
#ifdef CITY_VERIFY
    unsigned laneChanges = 0, routesFound = 0, passes = 0, completedPasses = 0, spawns = 0, airDispatches = 0;
    unsigned exits = 0, shots = 0, hits = 0, officerHits = 0, officerKills = 0, lastDropRounds = 0;
#if defined(ROADBLOCK_VERIFY) || defined(GUARDS_VERIFY)
    const Roadblocks& testRoadblocks() const { return blocks; }
#endif
#ifdef ROADBLOCK_VERIFY
    bool testSwatTransport(unsigned i) const { return cruisers[i].active && cruisers[i].swatTransport; }
#endif
#ifdef GUARDS_VERIFY
    Weapon testGuardWeapon(unsigned index) const;
    unsigned testGuardRounds(unsigned index) const;
    unsigned guardExits = 0, guardShots = 0, guardHits = 0;
#endif
#ifdef SWAT_VERIFY
    Weapon lastDropWeapon = Weapon::Fists;
    std::array<unsigned, unsigned(Weapon::Count)> shotsByWeapon{};
    Weapon testOfficerWeapon(unsigned index) const;
    unsigned testOfficerRounds(unsigned index) const;
    bool testDispatch(const City& city, const Traffic& traffic, unsigned unit, Roads::Id lane, float along);
#endif
#ifdef AIRDROP_VERIFY
    unsigned dropApproaches = 0, descents = 0, landings = 0, airTeamChase = 0, airTeamShots = 0, airTeamHits = 0;
    unsigned dropAborts = 0;
    const StreetPosition* testAirborne(unsigned index) const;
#endif
#ifdef HELI_CRASH_VERIFY
    unsigned aircraftHits = 0, aircraftDowns = 0, aircraftImpacts = 0;
    bool testAircraftFalling() const { return air.mode == AirSupport::Mode::Falling; }
#endif
#ifdef LANES_VERIFY
    bool testStart(const City& city, Roads::Id road, float along);
#endif
#endif

private:
    struct Officer {
        enum class Phase { Seated, Exit, Rappel, Land, Fight, Return, Down, Retired };
        enum class Duty { Patrol, Guard, Airborne };
        StreetPosition position, door, aimPoint;
        Phase phase = Phase::Seated;
        unsigned timer = 0, aim = 0, flash = 0, stunned = 0, health = 3;
        unsigned rounds = 0, burst = 0;
        unsigned pose = 28;
        Weapon weapon = Weapon::Fists;
        bool engaged = false;
        bool onFoot() const { return phase != Phase::Seated && phase != Phase::Rappel && phase != Phase::Retired; }
        bool aiming() const { return phase == Phase::Fight && engaged && !stunned; }
        bool swat() const { return weapon == Weapon::Shotgun || weapon == Weapon::Uzi; }

        void beginExit(const StreetPosition& at, Weapon issued);
        void equip(Weapon issued);
        unsigned update(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetPosition* exposed,
                        unsigned variation, unsigned ticks, Duty duty);
    };

    struct GuardPost {
        unsigned dispatch = 0;
        std::array<Officer, Roadblocks::kCarsPer> officers{};
    };

    struct Pass {
        float from = 0, enter = 0, leave = 0, end = 0;
        float initial = 0, side = 0;
    };
    struct Cruiser {
        Vehicle car;
        Roads::Id lane = Roads::kNone, nextLane = Roads::kNone;
        Roads::Route route;
        unsigned routeStep = 0, lastPlan = 0, ticks = 0, blocked = 0, reverse = 0;
        Pass passing;
        int waypoint = -1, detour = 0;
        unsigned detourFrames = 0;
        bool active = false, sight = false, waitingForCollision = false, swatTransport = false;
        Officer officer;

        bool spawn(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetCamera& camera, unsigned sampleBase);
        bool update(Pursuit& fleet, const City& city, const Traffic& traffic, const StreetCamera& camera, bool onLand);
        bool disembark(Pursuit& fleet, const City& city, const Traffic& traffic);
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
        enum class Mode { Follow, Approach, Hover, Falling, Wreck };
        StreetPosition position, hull;
        std::array<StreetPosition, kAirTeamSize> dropPoints{};
        StreetPosition landing;
        float vx = 0, vy = 0, rotor = 0;
        float descent = 0, bank = 0;
        int side = 1;
        unsigned member = 0, maneuver = 0;
        unsigned health = kAircraftHealth;
        Mode mode = Mode::Follow;
        bool active = false, sight = false;
    };
    void updateAircraft(const City& city, const Traffic& traffic, const StreetCamera& camera, bool mayDeploy);
    void updateAircraftCrash(const City& city);
    void findDrop(const City& city, const Traffic& traffic);
    void lowerTeam(const City& city, const Traffic& traffic);
    void finishDrop(bool aborted);
    unsigned updateAirTeam(const City& city, const Traffic& traffic, const StreetPosition* exposed, bool& tracking);
    unsigned updateGuards(const City& city, const Traffic& traffic, const StreetPosition* exposed, bool& tracking);
    const Officer* officerAt(unsigned index) const;
    void planOfficer(DrawPlan& plan, const StreetCamera& camera, unsigned budget, unsigned index) const;

    VehicleModel model;
    Roads* roads = nullptr;
    Roster* models = nullptr;
    Pickups* drops = nullptr;
    Roster::Id aircraftId = Roster::kNone, swatId = Roster::kNone, swatVehicleId = Roster::kNone;
    std::array<Roster::Id, unsigned(Weapon::Count)> weaponIds{};
    std::array<Roster::Id, 2> officerIds{Roster::kNone, Roster::kNone};
    std::array<Cruiser, kMaxLevel> cruisers{};
    Roadblocks blocks;
    std::array<GuardPost, Roadblocks::kMax> guards{};
    AirSupport air;
    std::array<Officer, kAirTeamSize> airTeam{};
    StreetPosition target;
    std::array<StreetPosition, 12> trail{};
    unsigned trailNext = 0, trailCount = 0;
    unsigned stars = 0, unseen = 0, ticks = 0, swatDeployments = 0;
    unsigned nextAirDrop = 0;
    unsigned aircraftRespawn = 0;
};
