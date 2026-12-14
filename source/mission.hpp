#pragma once

#include "checkpoints.hpp"

class DeliveryMission {
public:
    enum class Stage : u8 { Offer, Pickup, Dropoff, Complete };
    enum class Event { None, Accepted, PickedUp, Delivered, TimedOut };
    enum class Travel : u8 { Any, Foot, Taxi, Bike, Boat, Helicopter };

    bool load();
    unsigned restoreProgress();
    void saveProgress(unsigned checkpoint);
    Event update(const City& city, const Checkpoints& checkpoints, Travel travel, bool grounded, unsigned wanted);
    void retryLeg();
    unsigned objective() const;
    const StreetPosition* marker(const Checkpoints& checkpoints) const;
    const char* hint() const;
    const char* title() const;
    bool active() const { return stage == Stage::Pickup || stage == Stage::Dropoff; }
    Stage progress() const { return stage; }
    unsigned secondsLeft() const { return (framesLeft + 59) / 60; }
    bool saveAvailable() const { return volume != nullptr && !writeFailed; }

#if defined(MISSION_VERIFY) || defined(CAMPAIGN_VERIFY)
    void expireForTest() { framesLeft = 1; }
#endif

private:
    enum class Kind : u8 { Reach, Board, Evade };
    struct Target {
        s32 x, y;
        s16 height;
        u16 radius;
        u8 checkpoint, reserved[3];
        bool valid() const;
        bool exists() const { return checkpoint || radius; }
    };
    struct Mission {
        u16 id, first, count, reserved;
        Target start;
        char title[24];
    };
    struct Step {
        Target goal;
        u16 seconds;
        Kind kind;
        Travel travel;
        u8 minimumWanted, reserved[3];
        char hint[40];
    };
    static_assert(sizeof(Target) == 16 && sizeof(Mission) == 48 && sizeof(Step) == 64);

    struct Save {
        char magic[4];
        u32 generation, campaign;
        u16 mission, step;
        u8 stage, checkpoint;
        u16 reserved;
        u32 checksum;
    };
    static_assert(sizeof(Save) == 24);

    bool readSlot(unsigned slot, Save& save) const;
    unsigned restoreLegacy();
    void pathFor(char (&path)[48], unsigned slot) const;
    const Step& objectiveStep() const { return steps[missions[current].first + leg]; }
    const Target& objectiveTarget() const;
    bool reached(const City& city, const Checkpoints& points, const Target& target) const;
    void refreshMarker();

    std::vector<Mission> missions;
    std::vector<Step> steps;
    StreetPosition coordinateMarker;
    u32 campaign = 0;
    unsigned current = 0, leg = 0, framesLeft = 0;
    Stage stage = Stage::Offer;
    bool seenWanted = false;
    const char* volume = nullptr;
    Save saved{};
    unsigned nextSlot = 0;
    bool writeFailed = false;
};
