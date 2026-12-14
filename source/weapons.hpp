#pragma once

#include "roster.hpp"

enum class Weapon : u8 { Fists, Pistol, AK47, Uzi, Shotgun, Sniper, Flame, Grenade, Molotov, RPG, Count };
enum class WeaponPose : u8 { Handgun, Rifle, HighRifle, Flame, Throw, Count };
enum class Attack : u8 { None, Shot, Spread, Flame, Grenade, Molotov, Rocket };

struct WeaponSpec {
    const char* name;
    const char* model;
    WeaponPose pose;
    Attack attack;
    unsigned capacity, delay, range;
    bool automatic;
};

const WeaponSpec& weaponSpec(Weapon weapon);

class WeaponInventory {
public:
    struct Pickup { Weapon weapon = Weapon::Fists; unsigned rounds = 0; };

    bool load(const Roster& roster);
    void reset();
    void next();
    Pickup pickup(Roster::Id asset, unsigned amount);
    Weapon equipped() const { return selected; }
    Roster::Id model() const { return slot(selected).asset; }
    unsigned rounds() const { return slot(selected).rounds; }
    unsigned reserve() const { return slot(selected).reserve; }
    bool canReload() const;
    bool fire();
    void reload();

#if defined(WEAPONS_VERIFY) || defined(SWAT_VERIFY)
    const auto& testSlot(Weapon weapon) const { return slot(weapon); }
#endif
#ifdef SUPPLIES_VERIFY
    void testSet(unsigned rounds, unsigned reserve) {
        slot(Weapon::Pistol).rounds = rounds;
        slot(Weapon::Pistol).reserve = reserve;
    }
#endif

private:
    struct Slot {
        Roster::Id asset = Roster::kNone;
        bool owned = false;
        unsigned rounds = 0, reserve = 0;
    };
    Slot& slot(Weapon weapon) { return slots[unsigned(weapon)]; }
    const Slot& slot(Weapon weapon) const { return slots[unsigned(weapon)]; }
    std::array<Slot, unsigned(Weapon::Count)> slots{};
    Weapon selected = Weapon::Fists;
};

class WeaponProjectile {
public:
    static constexpr unsigned kTextureBytes = 1536;
    static constexpr unsigned kEffectFaces = 4;
    bool load();
    void reset();
    bool flying() const { return duration != 0; }
    void launch(Attack attack, Roster::Id model, const StreetPosition& from,
                const StreetPosition* target, float range, bool airTarget = false);
    bool step(const City& city, const StreetPosition* airTarget = nullptr);
    unsigned prepare(Roster& roster, const StreetCamera& camera, unsigned budget);
    void draw(const City& city) const;
    void drawCrash(const StreetPosition& position, unsigned age, int originX, int originY,
                   bool fire, bool smoke) const;
    void drawVehicleFire(const StreetPosition& position, unsigned frame, int originX, int originY,
                         bool fire, bool smoke) const;

    const StreetPosition& impact() const { return position; }
    float radius() const;
    Attack attack() const { return type; }

private:
    StreetPosition source, goal, position;
    const Roster::Model* visual = nullptr;
    Roster::Id asset = Roster::kNone;
    Attack type = Attack::None;
    unsigned elapsed = 0, duration = 0, burst = 0, faces = 0;
    std::array<int, 2> textures{};
};
