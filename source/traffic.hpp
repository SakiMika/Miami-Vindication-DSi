#pragma once

#include "civilian.hpp"
#include "vehicle.hpp"

class Traffic {
public:
    static constexpr unsigned kTextureBytes = CivilianModel::kTextureBytes + VehicleModel::kTextureBytes;
    static constexpr unsigned kCars = 4;
    static constexpr unsigned kWalkers = 4;
    static constexpr unsigned kPeople = kWalkers + kCars - 1;

    struct DrawPlan {
        std::array<u8, kCars> cars{}, drivers{};
        std::array<u8, kPeople> people{};
        unsigned carFaces = 0, personFaces = 0, carCount = 0, pedestrianCount = 0, driverCount = 0;
        unsigned total() const { return carFaces + personFaces; }
    };

    bool load();
    void reset(const City& city);
    enum class CarUse { None, Exit, Board, Theft };
    CarUse useCar(City& city);
    float drive(City& city, unsigned held);
    void update(const City& city);
    bool punch(const City& city, float facing);
    bool toggleTarget(const City& city);
    void clearTarget() { locked = -1; }
    const StreetPosition* target(const StreetPosition& player) const;
    bool hitTarget(const City& city);
    bool blocksOnFoot(const StreetPosition& position) const;
    bool blocksRoadVehicle(const StreetPosition& position, float padding) const;
    bool driving() const { return controlled >= 0; }
    unsigned drivenFaces() const { return driving() ? model.triangleCount(false) : 0; }
    int speedKmh() const { return driving() ? cars[controlled].car.speedKmh() : 0; }
    const char* prompt(const StreetPosition& player) const;
    DrawPlan plan(const StreetCamera& camera, unsigned budget) const;
    void draw(const DrawPlan& plan, int originX, int originY) const;

#ifdef CITY_VERIFY
    unsigned hitCount = 0, hijackCount = 0, boardedCount = 0, exitCount = 0;
    unsigned movingCars = 0, movingPeople = 0, civilianRespawns = 0, driverRespawns = 0;
    unsigned fleeingDrivers() const;
    unsigned targetHits = 0;
#endif

private:
    enum class InCar { Missing, Parked, Driver, Player };
    struct CarSlot {
        Vehicle car;
        InCar state = InCar::Missing;
        unsigned kind = 0;
        float remaining = 0;
        unsigned blocked = 0;
        bool taken = false;
    };
    struct Person {
        StreetPosition position;
        unsigned kind = 0;
        unsigned hurt = 0, fleeing = 0, wait = 0;
        float stride = 0, remaining = 0;
        bool active = false, walking = false;

        unsigned pose() const;
    };

    bool vehicleRoom(const StreetPosition& point, unsigned ignore, float padding) const;
    int closestCar(const StreetPosition& player) const;
    void populate(const City& city);
    void advanceCar(const City& city, unsigned index);
    void advancePerson(const City& city, Person& person);
    void react(Person& person, const StreetPosition& player);
    bool doorSpot(const City& city, unsigned index, StreetPosition& pedestrian) const;
    bool sendDriverAway(const City& city, unsigned index);

    VehicleModel model;
    std::array<CivilianModel, 2> civilians;
    std::array<CarSlot, kCars> cars;
    std::array<Person, kPeople> people;
    int controlled = -1;
    int locked = -1;
    unsigned tick = 0;
    unsigned noticeFrames = 0;
    const char* notice = "";
};
