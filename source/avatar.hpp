#pragma once

#include <nds.h>

#include <array>
#include <vector>

#include "mesh.hpp"

enum class Motion : unsigned {
    Idle, Walk, Run, BackWalk, BackRun, Punch, Jump, SwimIdle, Swim, Climb, Seated, BikeRide, BikeReverse, Count
};

Motion motionForKeys(unsigned held);
const char* motionName(Motion motion);

class Avatar {
public:
    static constexpr unsigned kSidearmTextureBytes = 512;
    static constexpr unsigned kFlashFaces = 2;
    bool load();
    void reset();
    void update(Motion motion, float moved, float actionProgress = 0);
    void drawWorld(float x, float y, float height, float yaw, float lift, bool lod,
                   bool aiming, unsigned recoil, float lean = 0);
    unsigned sidearmFaces() const { return sidearm.count(); }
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

    struct Clip {
        std::vector<Pose> poses;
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
    bool loadSidearm();
    bool groundShadow() const { return active < Motion::SwimIdle; }
    Mesh shadow, sidearm;
    std::array<std::vector<CommandVertex>, 2> targets;
    Pose current{}, blendFrom{}, aim{};
    Motion active = Motion::Idle;
    unsigned blendRemaining = 0;
    unsigned triangles = 0;
    float progress = 0;
};
