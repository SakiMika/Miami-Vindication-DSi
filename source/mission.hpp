#pragma once

#include "checkpoints.hpp"

class DeliveryMission {
public:
    enum class Stage : u8 { Offer, Pickup, Dropoff, Complete };
    enum class Event { None, Accepted, PickedUp, Delivered, TimedOut };

    bool load();
    unsigned restoreProgress();
    void saveProgress(unsigned checkpoint);
    Event update(const City& city, const Checkpoints& checkpoints, bool onFoot);
    void retryLeg();
    unsigned objective() const;
    bool active() const { return stage == Stage::Pickup || stage == Stage::Dropoff; }
    Stage progress() const { return stage; }
    unsigned secondsLeft() const { return (framesLeft + 59) / 60; }
    bool saveAvailable() const { return volume != nullptr && !writeFailed; }

#ifdef MISSION_VERIFY
    void expireForTest() { framesLeft = 1; }
#endif

private:
    struct Save {
        char magic[4];
        u32 generation;
        u16 id;
        u8 stage, checkpoint;
        u32 checksum;
    };
    static_assert(sizeof(Save) == 16);

    static u32 checksum(const Save& save);
    bool readSlot(unsigned slot, Save& save) const;
    void pathFor(char (&path)[48], unsigned slot) const;

    std::array<u8, 3> checkpoints{};
    u16 id = 0, secondsPerLeg = 0;
    Stage stage = Stage::Offer;
    unsigned framesLeft = 0;
    const char* volume = nullptr;
    Save saved{};
    unsigned nextSlot = 0;
    bool writeFailed = false;
};
