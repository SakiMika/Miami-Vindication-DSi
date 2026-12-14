#pragma once

#include <nds.h>

#include <array>
#include <vector>

#include "mesh.hpp"
#include "weapons.hpp"

enum class Motion : unsigned {
    Idle, Walk, Run, BackWalk, BackRun, Punch, Jump, SwimIdle, Swim, Climb, Seated, BikeRide, BikeReverse,
    Reload, ReloadRifle, ReloadHigh, ReloadFlame, ReloadRocket, Throw, Count
};

Motion motionForKeys(unsigned held);
const char* motionName(Motion motion);
Motion reloadMotion(Weapon weapon);
constexpr bool isReload(Motion motion) { return motion >= Motion::Reload && motion <= Motion::ReloadRocket; }

class Avatar {
public:
    static constexpr unsigned kFlashFaces = 2;
    bool load();
    void reset();
    void update(Motion motion, float moved, float actionProgress = 0);
    void drawWorld(float x, float y, float height, float yaw, float lift, bool lod,
                   const Roster::Model* weapon, WeaponPose pose, bool aiming, unsigned recoil, bool flash, float lean,
                   bool elevatedAim);
    unsigned drawInspection(unsigned part) const;
    unsigned triangleCount(bool lod = false) const { return lod ? body[1].count() + shadow.count() : triangles; }
    unsigned worldTriangleCount(bool lod = false) const;
    float step(Motion motion) const;
    unsigned durationFrames(Motion motion) const;
    Motion motion() const { return active; }

#ifdef CITY_VERIFY
    unsigned poseSample() const;
#endif

private:
    static constexpr unsigned kVertices = 486;
    static constexpr unsigned kClipCount = unsigned(Motion::Count);
    using Pose = std::array<coast::Point, kVertices>;
    using Grip = std::array<s16, 12>;

    struct Clip {
        std::vector<Pose> poses;
        std::vector<Grip> grips;
        unsigned duration = 0;
        unsigned travel256 = 0;
    };
    struct CommandVertex {
        unsigned word;
        unsigned source;
    };
    struct UvWindow {
        unsigned sourceWidth, sourceHeight, x, y, width, height;
        u32 fixed(coast::Uv uv) const;
    };
    struct Mesh {
        std::vector<u32> commands;
        int texture = 0;
        unsigned polygonId = 0;

        void build(const coast::Mesh& mesh, const UvWindow& atlas, bool world,
                   std::vector<CommandVertex>* targets = nullptr);
        void draw() const;
        unsigned count() const { return (unsigned(commands.size()) - 3) / 11; }
    };

    std::array<Clip, kClipCount> clips;
    std::array<Mesh, 2> inspection;
    std::array<Mesh, 2> body;
    bool groundShadow() const { return active < Motion::SwimIdle || active >= Motion::Reload; }
    Mesh shadow;
    std::array<std::vector<CommandVertex>, 2> targets;
    Pose current{}, blendFrom{};
    struct Aim { Pose pose; Grip grip; };
    std::array<Aim, unsigned(WeaponPose::Count)> aims{};
    std::array<Aim, unsigned(WeaponPose::Flame)> raisedAims{};
    m4x3 actionGrip{};
    Motion active = Motion::Idle;
    unsigned blendRemaining = 0;
    unsigned triangles = 0;
    float progress = 0;
};
