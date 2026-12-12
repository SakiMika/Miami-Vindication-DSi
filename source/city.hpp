#pragma once

#include <nds.h>

#include <array>
#include <cstdio>
#include <limits>
#include <memory>
#include <vector>

struct StreetPosition {
    float x = 0;
    float y = 0;
    float height = 0;
    float yaw = 0;
};

struct StreetCamera {
    float x, y, height, yaw, pitch;
};

enum class RoadVehicle { Car, Motorcycle };

StreetPosition streetOffset(const StreetPosition& from, float side, float forward);
float streetDistanceSquared(const StreetPosition& a, const StreetPosition& b);
bool streetVisible(const StreetCamera& camera, const StreetPosition& position, float radius, float limit);

struct CityTriangles {
    unsigned detail = 0;
    unsigned lod = 0;
    unsigned total() const { return detail + lod; }
};

class City {
public:
    bool load();
    bool loadTextures(unsigned reservedTextureBytes);
    bool reset();
    void input(unsigned held, float step);
    bool placeOnFoot(StreetPosition& candidate) const;
    bool placeVehicle(StreetPosition& candidate, RoadVehicle type = RoadVehicle::Car) const;
    bool collisionReady(const StreetPosition& point) const;
    bool vehicleCollisionPending(const StreetPosition& point) const;
    bool placeOnWater(StreetPosition& candidate, float radius) const;
    bool aircraftFloor(const StreetPosition& point, float ceiling, float& floor, bool& dry) const;
    bool aircraftClear(const StreetPosition& point, float heightAboveSkids, float radius) const;
    bool clearSight(const StreetPosition& from, const StreetPosition& to) const;
    bool projectileBlocked(const StreetPosition& from, const StreetPosition& to) const;
    void setPlayer(const StreetPosition& candidate) { position = candidate; }
    void setWaterPlayer(const StreetPosition& candidate, bool swimming) {
        position = candidate;
        inWater = swimming;
    }
    bool streamStep();
    enum class Arrival { Loading, Ready, Unavailable };
    Arrival prepareArrival();
    StreetCamera chaseCamera(float maxDistance = 425, float cameraHeight = 248, float shoulder = 0,
                             float focusHeight = 112) const;
    CityTriangles draw(const StreetCamera& camera, unsigned budget, bool aerial = false);

    unsigned sourceTriangles() const { return layers[0].triangleCount; }
    unsigned lodTriangles() const { return layers[1].triangleCount; }
    unsigned textureCount() const { return loadedTextures; }
    unsigned residentCount(unsigned layer) const { return layers[layer].resident.size(); }
    unsigned sectorNumber() const { return currentSector; }
    unsigned sectorColumns() const { return columns; }
    unsigned sectorRows() const { return rows; }
    unsigned readCount(unsigned layer) const { return layers[layer].sectorsRead; }
    unsigned evictionCount(unsigned layer) const { return layers[layer].evictions; }
    unsigned crossingCount() const { return crossings; }
    unsigned streamErrorCount() const { return streamErrors; }
    int renderOriginX() const { return layers[0].cells[currentSector].x; }
    int renderOriginY() const { return layers[0].cells[currentSector].y; }
    const StreetPosition& player() const { return position; }
    bool swimming() const { return inWater; }

#ifdef CITY_VERIFY
    bool testStart(float x, float y, float height, float yaw) { return startAt(x, y, height, yaw); }
    unsigned testSector(const StreetPosition& p) const { return sectorAt(p.x, p.y); }
#endif

private:
    static constexpr unsigned kNoSector = std::numeric_limits<unsigned>::max();
    static constexpr unsigned kDetail = 0;
    static constexpr unsigned kLod = 1;

    struct Point {
        s16 x, y, height;
    };
    struct Collider {
        Point points[3];
        u8 flags, padding;
    };
    struct Tile {
        u32 commandsOffset, collisionOffset;
        u16 faces, colliders, material, radius;
        s16 minX, maxX, minY, maxY;
    };
    struct Sector {
        std::vector<u32> data;
        std::vector<Tile> tiles;
        unsigned offset = 0, bytes = 0, faces = 0;
        int x = 0, y = 0;
        bool failed = false;

        bool loaded() const { return !tiles.empty(); }
        Collider collider(const Tile& tile, unsigned i) const;
    };
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    struct Layer {
        File file{nullptr, std::fclose};
        std::vector<Sector> cells;
        std::vector<unsigned> resident;
        unsigned triangleCount = 0, sectorsRead = 0, evictions = 0;
    };
    struct DrawTile {
        const Sector* sector;
        const Tile* tile;
        unsigned distance, faces;
    };

    bool startAt(float x, float y, float height, float yaw);
    unsigned sectorAt(float x, float y) const;
    bool wanted(unsigned layer, unsigned sector) const;
    unsigned nearestMissing(unsigned layer) const;
    bool preferDetail(unsigned sector, int detailRadius) const;
    unsigned distanceTo(const Sector& sector) const;
    bool finishSector();
    void cancelRead();
    void evictSector(unsigned layer);
    bool sampleHeight(const Sector& sector, u8 surface, float x, float y, float low, float high, float& height) const;
    bool findFloor(float x, float y, float previous, float& height) const;
    bool groundBetween(float x, float y, float low, float high, float& height) const;
    bool waterAt(float x, float y, float& height) const;
    bool reachShore(float x, float y);
    bool touchesWall(float x, float y, float ground) const;
    bool touchesWall(float x, float y, float ground, float radius) const;
    bool move(float x, float y);

    StreetPosition position;
    bool inWater = false;
    float startingHeading = 0;
    int minX = 0, minY = 0;
    unsigned columns = 0, rows = 0, side = 0;
    unsigned loadedTextures = 0;
    unsigned crossings = 0, streamErrors = 0;
    unsigned currentSector = kNoSector, pendingSector = kNoSector, pendingBytes = 0, pendingLayer = 0;
    bool windowComplete = false;
    std::vector<u32> readBuffer;
    std::array<int, 80> textures{};
    std::array<Layer, 2> layers;
    std::array<std::vector<DrawTile>, 2> visible;
    std::vector<DrawTile> sortedDraws;
};
