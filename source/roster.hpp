#pragma once

#include "vehicle.hpp"

class Roster {
public:
    enum class Kind : u8 { Car, Bike, Boat, Helicopter, Metro, Person, Alligator, Weapon, Count };
    using Id = u8;
    static constexpr Id kNone = 255;
    static constexpr unsigned kSlots = 16;
    static constexpr unsigned kTextureBytes = kSlots * 2048;

    struct Entry {
        u32 offset, bytes;
        Kind kind;
        u8 female;
        char name[30];
    };
    static_assert(sizeof(Entry) == 40);

    class Model {
    public:
        unsigned faces(bool lod) const { return total[lod]; }
        unsigned driverFaces() const { return seated; }
        unsigned frames() const { return poseCount; }
        float radius() const { return extent; }
        const std::array<s16, 3>& riderOffset() const { return seat; }
        const std::array<s16, 3>& weaponCenter() const { return seat; }
        const std::array<s16, 3>& handgunGrip() const { return seat; }
        const std::array<s16, 3>& twoHandedGrip() const { return rifleGrip; }
        void draw(const StreetPosition& p, int originX, int originY, unsigned polyId, bool lod,
                  unsigned pose = 0, float roll = 0, float steer = 0, float bank = 0, u16 tint = RGB15(31, 31, 31)) const;
        void drawHere(bool lod, unsigned pose = 0, float roll = 0, float steer = 0) const;
        void drawDriver(const StreetPosition& p, int originX, int originY) const;

    private:
        struct PoseMesh {
            unsigned faces = 0;
            std::vector<u32> uv;
            std::vector<s16> positions;
            mutable std::vector<u32> commands;
            mutable unsigned displayed = ~0u;
            bool load(FILE* file, unsigned poses);
            void draw(unsigned pose) const;
        };
        struct Part {
            u8 axis = 0, poses = 0;
            std::array<s16, 3> pivot{};
            std::array<PoseMesh, 2> lod;
        };
        unsigned poseCount = 0, extent = 0, seated = 0;
        std::array<unsigned, 2> total{};
        std::array<s16, 3> seat{};
        std::array<s16, 3> rifleGrip{};
        std::vector<Part> parts;
        int texture = 0;

        bool load(FILE* file, const Entry& entry, int textureId);
        friend class Roster;
    };

    bool load();
    void beginFrame() { ++frame; loadedThisFrame = false; }
    unsigned size() const { return entries.size(); }
    const Entry& entry(Id id) const { return entries[id]; }
    Id pick(Kind kind, unsigned variation) const;
    const Model* get(Id id, bool immediate = false);
    unsigned loadCount() const { return loads; }
    unsigned loadErrors() const { return errors; }

private:
    struct Slot {
        Model model;
        Id id = kNone;
        int texture = 0;
        unsigned used = 0;
    };
    std::unique_ptr<FILE, decltype(&std::fclose)> file{nullptr, std::fclose};
    std::vector<Entry> entries;
    std::array<std::vector<Id>, static_cast<unsigned>(Kind::Count)> byKind;
    std::array<Slot, kSlots> slots;
    unsigned frame = 1, loads = 0, errors = 0;
    bool loadedThisFrame = false;
};
