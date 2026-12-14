#pragma once

#include "spawns.hpp"
#include "weapons.hpp"

class Pickups {
public:
    static constexpr unsigned kTextureBytes = 1024;
    static constexpr unsigned kHealPerPickup = 50;
    static constexpr unsigned kDropSlots = 12;
    enum Kind { Ammo = 1, Health = 2 };

    struct DrawPlan {
        struct Visible { unsigned index; const Roster::Model* model; };
        std::array<Visible, 8> visible{};
        unsigned count = 0, triangles = 0;
    };

    bool load(const SpawnMap& spawns);
    void reset();
    void dropWeapon(const StreetPosition& position, Roster::Id asset, u16 rounds);
    unsigned update(const City& city, bool walking, WeaponInventory& weapons, bool needsHealth);
    const StreetPosition* nearest(Kind kind, const StreetPosition& from) const;
    DrawPlan plan(Roster& roster, const StreetCamera& camera, unsigned budget, bool drops) const;
    void draw(const DrawPlan& plan, const City& city, unsigned frame) const;
    Weapon collectedWeapon() const { return received.weapon; }
    unsigned collectedRounds() const { return received.rounds; }
    bool collectedDrop() const { return receivedDrop; }
#if defined(LOOT_VERIFY) || defined(SWAT_VERIFY) || defined(GUARDS_VERIFY)
    unsigned testDropCount() const;
    const StreetPosition* testDropPosition() const;
#endif

private:
    struct Item {
        StreetPosition position;
        Roster::Id asset = Roster::kNone;
        u16 amount = 0, respawnFrames = 0, cooldown = 0, lifetime = 0;
        bool resident = false;
        Kind kind() const { return asset == Roster::kNone ? Health : Ammo; }
        bool dropped() const { return !respawnFrames; }
        bool available() const { return resident && !cooldown && (!dropped() || lifetime); }
    };
    std::vector<Item> items;
    unsigned authoredCount = 0;
    WeaponInventory::Pickup received;
    bool receivedDrop = false;
    TexturedMesh medkit;
};
