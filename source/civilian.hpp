#pragma once

#include "city.hpp"

class CivilianModel {
public:
    static constexpr unsigned kTextureBytes = 4096;
    static constexpr unsigned kWalkFrames = 16;
    static constexpr unsigned kHitFrames = 12;
    static constexpr unsigned kIdlePose = kWalkFrames + kHitFrames;

    bool load(FILE* file);
    unsigned triangleCount(bool lod) const { return levels[lod].triangles; }
    unsigned driverTriangles() const { return seated.triangles; }
    void draw(const StreetPosition& p, int originX, int originY, bool lod, unsigned pose) const;
    void drawDriver(const StreetPosition& p, int originX, int originY) const;

private:
    struct Mesh {
        unsigned triangles = 0;
        std::vector<u32> lists;
        bool load(FILE* file, unsigned poses);
        const u32* pose(unsigned index) const { return &lists[index * (3 + 11 * triangles)]; }
    };

    void drawPose(const StreetPosition& p, int originX, int originY, const u32* list) const;
    std::array<Mesh, 2> levels;
    Mesh seated;
    int texture = 0;
};
