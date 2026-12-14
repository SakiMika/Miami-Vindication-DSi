#pragma once

#include "civilian.hpp"
#include "roads.hpp"
#include "roster.hpp"
#include "spawns.hpp"
#include "vehicle.hpp"
#include "weapons.hpp"

class Pursuit;
class VehicleFires;

class Traffic {
public:
    static constexpr unsigned kTextureBytes = CivilianModel::kTextureBytes + VehicleModel::kTextureBytes;
    static constexpr unsigned kCars = 7;
    static constexpr unsigned kParked = 3;
    static constexpr unsigned kWalkers = 4;
    static constexpr unsigned kPeople = kWalkers + 3;

    struct DrawPlan {
        std::array<u8, kCars> cars{}, drivers{};
        std::array<u8, kPeople> people{};
        unsigned carFaces = 0, personFaces = 0, carCount = 0, pedestrianCount = 0, driverCount = 0;
        unsigned total() const { return carFaces + personFaces; }
    };

    bool load(const Roads& network, Roster& models, const SpawnMap& locations, Pursuit& police);
    void prepareModels(const StreetCamera& camera);
    bool placeCar(const City& city, Roster::Id id);
    bool placePerson(const City& city, Roster::Id id);
    void reset(const City& city);
    enum class CarUse { None, Exit, Board, Theft };
    CarUse useCar(City& city);
    void parkControlled(bool retain);
    float drive(City& city, unsigned held);
    void update(const City& city);
    bool punch(const City& city, float facing);
    bool toggleTarget(const City& city);
    void clearTarget() { locked = -1; }
    const StreetPosition* target(const StreetPosition& player) const;
    bool shoot(const City& city, const WeaponSpec& weapon);
    bool blast(const City& city, const StreetPosition& center, float radius, Attack attack);
    void damageFromBlast(const City& city, const Blast& blast);
    void collectVehicles(VehicleFires& fires);
    bool blocksOnFoot(const StreetPosition& position) const;
    bool blocksRoadVehicle(const StreetPosition& position, float padding) const;
    const Vehicle* roadObstacle(const StreetPosition& position, float padding) const;
    bool driving() const { return controlled >= 0; }
    unsigned drivenFaces() const { return driving() ? carFaces(cars[controlled], false) : 0; }
    int speedKmh() const { return driving() ? cars[controlled].car.speedKmh() : 0; }
    unsigned vehicleHealth() const { return driving() ? cars[controlled].car.health() : 0; }
    bool vehicleBurning() const { return driving() && cars[controlled].car.burning(); }
    const char* prompt(const StreetPosition& player) const;
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(const DrawPlan& plan, int originX, int originY) const;

#ifdef CITY_VERIFY
#ifdef VEHICLE_CHAIN_VERIFY
    bool testStageChain(const City& city, const Blast& blast);
    const Vehicle& testChainCar(unsigned index) const { return cars[index].car; }
    unsigned testChainPersonHealth() const { return people[0].health; }
#endif
#ifdef CRASH_DAMAGE_VERIFY
    void testStageCrash(const City& city, const Blast& blast);
    void testCrashHealth(volatile s32* result) const;
#endif
    unsigned hitCount = 0, hijackCount = 0, boardedCount = 0, exitCount = 0;
    unsigned movingCars = 0, movingPeople = 0, civilianRespawns = 0, driverRespawns = 0;
    unsigned fleeingDrivers() const;
    unsigned targetHits = 0;
#ifdef SPAWNS_VERIFY
    unsigned testOriginalParking() const;
#endif
#ifdef ROSTER_VERIFY
    const StreetPosition* testPlacedCar(Roster::Id id) const;
    unsigned testVisibleCars(const DrawPlan& plan) const;
    unsigned testVisiblePeople(const DrawPlan& plan) const;
#endif
    unsigned laneChanges = 0, junctionTurns = 0, laneSamples = 0, junctionWaits = 0;
#ifdef LANES_VERIFY
    bool testPark(const City& city, StreetPosition spot);
    bool testDriver(const City& city, unsigned index, Roads::Id lane, Roads::Id next, float along);
    bool testClearedJunction(unsigned index, Roads::Id lane) const;
    void testPosition(unsigned index, volatile s32* out) const;
#endif
#endif

private:
    enum class InCar { Missing, Parked, Driver, Player };
    struct CarSlot {
        Vehicle car;
        InCar state = InCar::Missing;
        unsigned kind = 0;
        Roads::Id lane = Roads::kNone, next = Roads::kNone;
        unsigned blocked = 0;
        bool taken = false;
        Roads::Id crossing = Roads::kNone;
        Roster::Id asset = Roster::kNone, driver = Roster::kNone;
        u16 home = SpawnMap::kNoSite;
        const Roster::Model* visual = nullptr;
        const Roster::Model* driverVisual = nullptr;
        unsigned driverHealth = 100;
    };
    struct Person {
        StreetPosition position;
        unsigned kind = 0;
        unsigned hurt = 0, fleeing = 0, wait = 0;
        float stride = 0, remaining = 0;
        bool active = false, walking = false;
        Roster::Id asset = Roster::kNone;
        const Roster::Model* visual = nullptr;
        unsigned health = 100;

        unsigned pose() const;
    };

    bool vehicleRoom(const StreetPosition& point, unsigned ignore, float padding) const;
    int closestCar(const StreetPosition& player) const;
    void populate(const City& city);
    bool parkAtSite(const City& city, unsigned index, Roster::Id requested = Roster::kNone);
    bool spawnDriver(const City& city, unsigned index, unsigned salt);
    void advanceCar(const City& city, unsigned index);
    void advancePerson(const City& city, Person& person);
    void react(Person& person, const StreetPosition& player);
    const StreetPosition* combatant(unsigned index) const;
    bool strike(unsigned index, const StreetPosition& from, unsigned policeDamage);
    bool doorSpot(const City& city, unsigned index, StreetPosition& pedestrian) const;
    bool sendDriverAway(const City& city, unsigned index);
    unsigned carFaces(const CarSlot& slot, bool lod) const;
    unsigned personFaces(const Person& person, bool lod) const;

    VehicleModel model;
    const Roads* roads = nullptr;
    Roster* roster = nullptr;
    const SpawnMap* spawns = nullptr;
    Pursuit* pursuit = nullptr;
    std::array<CivilianModel, 2> civilians;
    std::array<CarSlot, kCars> cars;
    std::array<Person, kPeople> people;
    int controlled = -1;
    int retained = -1;
    int locked = -1;
    unsigned tick = 0;
    unsigned noticeFrames = 0;
    const char* notice = "";
};
