#include "city.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace {

constexpr unsigned kFacesPerTile = 56;
constexpr unsigned kWordsPerFace = 12;
constexpr unsigned kReadSlice = 8192;
constexpr unsigned kMaxSectorBytes = 512 * 1024;
constexpr unsigned kAvatarTextureBytes = 20480;
constexpr unsigned kTextureBytes = 384 * 1024;
constexpr std::array<unsigned, 2> kCacheCapacity{24, 80};
constexpr std::array<unsigned, 2> kWindowSquared{5, 20};
constexpr int kDetailViewDistance = 16200;
constexpr int kLodViewDistance = 27000;
constexpr int kDetailRadius = 10300;
constexpr unsigned kLodReservation = 230;
constexpr float kCmPerUnit = 3200;
constexpr float kBodyRadius = 23;
constexpr u32 kClipAtFarPlane = BIT(12);
constexpr float kPi = 3.14159265f;
constexpr u8 kWalkable = 1;
constexpr u8 kWall = 2;
constexpr u8 kWater = 4;
constexpr unsigned kFirstWaterMaterial = 77;
constexpr float kMinDryHeight = 5;
constexpr float kShoreExitHeight = 18;
constexpr float kShoreReach = 232;

struct IndexHeader {
    char magic[4];
    s32 minX, minY;
    u16 columns, rows, side, reserved;
    float startingHeading;
    u32 files[2];
};
struct SectorRef {
    u32 offset, bytes, faces;
};
struct SectorHeader {
    char magic[4];
    u16 id, tiles;
    u32 faces, reserved;
};
struct TextureHeader {
    char magic[4];
    u16 count, reserved;
};
struct TextureRef {
    u16 material, width, height, flags;
};
static_assert(sizeof(IndexHeader) == 32 && sizeof(SectorRef) == 12 && sizeof(SectorHeader) == 16);
static_assert(sizeof(TextureHeader) == 8 && sizeof(TextureRef) == 8);

template <class T>
bool read(FILE* file, T& value) {
    return std::fread(&value, sizeof(value), 1, file) == 1;
}

int vertexCoord(float value) {
    return std::lround(value * (4096.0f / kCmPerUnit));
}

int textureSize(unsigned pixels) {
    int size = TEXTURE_SIZE_8;
    for (unsigned n = 8; n < pixels; n *= 2) ++size;
    return size;
}

bool validSize(unsigned pixels) {
    return pixels >= 8 && pixels <= 256 && !(pixels & (pixels - 1));
}

float cross(float ax, float ay, float bx, float by) {
    return ax * by - ay * bx;
}

void drawList(const u32* commands, unsigned words) {
    while (dmaBusy(0) || dmaBusy(1) || dmaBusy(2) || dmaBusy(3)) {}
    DMA_SRC(0) = reinterpret_cast<u32>(commands);
    DMA_DEST(0) = 0x04000400;
    DMA_CR(0) = DMA_FIFO | words;
    while (dmaBusy(0)) {}
}

}  // namespace

bool City::loadTextures(unsigned reservedTextureBytes) {
    File pack(std::fopen("nitro:/city/textures.bin", "rb"), std::fclose);
    TextureHeader header{};
    if (!pack || !read(pack.get(), header) || std::memcmp(header.magic, "CTX2", 4) != 0 ||
        !header.count || header.count > textures.size()) return false;

    unsigned loadedBytes = 0;
    std::vector<u8> pixels;
    for (unsigned i = 0; i < header.count; ++i) {
        TextureRef ref{};
        if (!read(pack.get(), ref) || ref.material >= textures.size() || textures[ref.material] ||
            !validSize(ref.width) || !validSize(ref.height) || (ref.flags & ~7)) return false;
        const bool smallPalette = ref.flags & 4;
        const unsigned colors = smallPalette ? 16 : 256;
        alignas(4) std::array<u16, 256> palette{};
        if (std::fread(palette.data(), sizeof(u16), colors, pack.get()) != colors) return false;
        const unsigned bytes = ref.width * ref.height / (smallPalette ? 2 : 1);
        if (loadedBytes + bytes + kAvatarTextureBytes + reservedTextureBytes > kTextureBytes) return false;
        pixels.resize(bytes);
        if (std::fread(pixels.data(), 1, bytes, pack.get()) != bytes) return false;
        int handle;
        if (!glGenTextures(1, &handle)) return false;
        glBindTexture(GL_TEXTURE_2D, handle);
        const int flags = TEXGEN_OFF | (ref.flags & 2 ? GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T : 0) |
                          (ref.flags & 1 ? GL_TEXTURE_COLOR0_TRANSPARENT : 0);
        if (!glTexImage2D(GL_TEXTURE_2D, 0, smallPalette ? GL_RGB16 : GL_RGB256,
                          textureSize(ref.width), textureSize(ref.height), 0, flags, pixels.data())) return false;
        glColorTableEXT(GL_TEXTURE_2D, 0, colors, 0, 0, palette.data());
        textures[ref.material] = handle;
        loadedBytes += bytes;
        ++loadedTextures;
    }
    return std::fgetc(pack.get()) == EOF;
}


bool City::load() {
    File index(std::fopen("nitro:/city/world.idx", "rb"), std::fclose);
    IndexHeader header{};
    if (!index || !read(index.get(), header) || std::memcmp(header.magic, "MSW3", 4) != 0 ||
        !header.columns || !header.rows || header.columns > 128 || header.rows > 128 ||
        header.side < 3200 || header.side > 12800 || !std::isfinite(header.startingHeading) ||
        header.minX < -300000 || header.minY < -300000 ||
        header.minX > 300000 || header.minY > 300000) return false;
    minX = header.minX;
    minY = header.minY;
    columns = header.columns;
    rows = header.rows;
    side = header.side;
    startingHeading = header.startingHeading;

    constexpr const char* packs[]{"nitro:/city/near.bin", "nitro:/city/lod.bin"};
    for (unsigned i = 0; i < layers.size(); ++i) {
        auto& layer = layers[i];
        layer.file.reset(std::fopen(packs[i], "rb"));
        if (!layer.file || !header.files[i] || std::fseek(layer.file.get(), 0, SEEK_END) != 0 ||
            std::ftell(layer.file.get()) != long(header.files[i])) return false;
        layer.cells.resize(columns * rows);
        layer.resident.reserve(kCacheCapacity[i]);
    }

    unsigned maxBytes = 0;
    std::array<unsigned, 2> end{};
    for (unsigned i = 0; i < columns * rows; ++i) {
        for (unsigned type = 0; type < layers.size(); ++type) {
            SectorRef ref{};
            if (!read(index.get(), ref) || ref.offset != end[type] ||
                ref.offset > header.files[type] || ref.bytes > header.files[type] - ref.offset ||
                (ref.bytes && ref.bytes < sizeof(SectorHeader)) ||
                ref.bytes > kMaxSectorBytes || (ref.bytes & 3) || bool(ref.bytes) != bool(ref.faces)) return false;
            auto& layer = layers[type];
            auto& sector = layer.cells[i];
            sector.offset = ref.offset;
            sector.bytes = ref.bytes;
            sector.faces = ref.faces;
            sector.x = minX + int((i % columns) * side);
            sector.y = minY + int((i / columns) * side);
            end[type] += ref.bytes;
            maxBytes = std::max(maxBytes, unsigned(ref.bytes));
            layer.triangleCount += ref.faces;
        }
    }
    if (std::fgetc(index.get()) != EOF || end[0] != header.files[0] || end[1] != header.files[1]) return false;
    readBuffer.reserve(maxBytes / sizeof(u32));
    visible[kDetail].reserve(768);
    visible[kLod].reserve(256);
    sortedDraws.reserve(256);
    return reset();
}

unsigned City::sectorAt(float x, float y) const {
    if (x < minX || y < minY) return kNoSector;
    const unsigned col = unsigned(x - minX) / side, row = unsigned(y - minY) / side;
    return col < columns && row < rows ? row * columns + col : kNoSector;
}

bool City::wanted(unsigned layer, unsigned cell) const {
    const int dx = int(cell % columns) - int(currentSector % columns);
    const int dy = int(cell / columns) - int(currentSector / columns);
    return unsigned(dx * dx + dy * dy) <= kWindowSquared[layer];
}

unsigned City::distanceTo(const Sector& sector) const {
    const int x = sector.x + int(side / 2) - int(position.x);
    const int y = sector.y + int(side / 2) - int(position.y);
    return unsigned(std::abs(x) + std::abs(y));
}

unsigned City::nearestMissing(unsigned type) const {
    const auto& layer = layers[type];
    const int ring = type == kDetail ? 2 : 4;
    const int x = currentSector % columns, y = currentSector / columns;
    unsigned next = kNoSector, best = std::numeric_limits<unsigned>::max();
    for (int row = std::max(0, y - ring); row <= std::min(int(rows) - 1, y + ring); ++row) {
        for (int col = std::max(0, x - ring); col <= std::min(int(columns) - 1, x + ring); ++col) {
            const unsigned id = row * columns + col;
            const auto& sector = layer.cells[id];
            if (!sector.bytes || sector.loaded() || sector.failed || !wanted(type, id)) continue;
            const unsigned distance = distanceTo(sector);
            if (distance < best) {
                best = distance;
                next = id;
            }
        }
    }
    return next;
}

void City::cancelRead() {
    pendingSector = kNoSector;
    pendingBytes = 0;
}

void City::evictSector(unsigned type) {
    auto& layer = layers[type];
    if (layer.resident.size() < kCacheCapacity[type]) return;
    auto victim = layer.resident.end();
    unsigned farthest = 0;
    for (auto it = layer.resident.begin(); it != layer.resident.end(); ++it) {
        if (wanted(type, *it)) continue;
        const unsigned distance = distanceTo(layer.cells[*it]);
        if (victim == layer.resident.end() || distance > farthest) {
            victim = it;
            farthest = distance;
        }
    }
    if (victim == layer.resident.end()) return;
    auto& sector = layer.cells[*victim];
    std::vector<u32>().swap(sector.data);
    std::vector<Tile>().swap(sector.tiles);
    layer.resident.erase(victim);
    ++layer.evictions;
}

bool City::finishSector() {
    static_assert(sizeof(Tile) == 24 && sizeof(Collider) == 20);
    auto& layer = layers[pendingLayer];
    auto& sector = layer.cells[pendingSector];
    SectorHeader header{};
    std::memcpy(&header, readBuffer.data(), sizeof(header));
    const unsigned tableEnd = sizeof(header) + sizeof(Tile) * header.tiles;
    if (std::memcmp(header.magic, "MST1", 4) != 0 || header.id != pendingSector ||
        !header.tiles || header.faces != sector.faces || tableEnd > sector.bytes) return false;
    std::vector<Tile> tiles(header.tiles);
    std::memcpy(tiles.data(), readBuffer.data() + sizeof(header) / 4, sizeof(Tile) * tiles.size());
    unsigned total = 0, next = tableEnd;
    for (const auto& tile : tiles) {
        const unsigned commandBytes = 4 * (2 + tile.faces * kWordsPerFace);
        const unsigned collisionBytes = sizeof(Collider) * tile.colliders;
        if (!tile.faces || tile.faces > kFacesPerTile || tile.colliders > tile.faces ||
            (pendingLayer == kLod && tile.colliders && tile.material < kFirstWaterMaterial) ||
            tile.material >= textures.size() || !textures[tile.material] ||
            tile.commandsOffset != next || commandBytes > sector.bytes - next ||
            tile.collisionOffset != next + commandBytes ||
            collisionBytes > sector.bytes - tile.collisionOffset) return false;
        next += commandBytes + collisionBytes;
        total += tile.faces;
    }
    if (next != sector.bytes || total != sector.faces) return false;

    evictSector(pendingLayer);
    if (layer.resident.size() >= kCacheCapacity[pendingLayer]) return false;
    sector.tiles = std::move(tiles);
    sector.data.swap(readBuffer);
    DC_FlushRange(sector.data.data(), sector.bytes);
    layer.resident.push_back(pendingSector);
    ++layer.sectorsRead;
    return true;
}

bool City::streamStep() {
    const unsigned active = sectorAt(position.x, position.y);
    if (active == kNoSector) return false;
    if (currentSector != active) {
        if (currentSector != kNoSector) ++crossings;
        currentSector = active;
        windowComplete = false;
        if (pendingSector != kNoSector && !wanted(pendingLayer, pendingSector)) cancelRead();
    }
    if (windowComplete) return false;

    if (pendingSector == kNoSector) {
        unsigned type = kDetail;
        unsigned next = nearestMissing(kDetail);
        if (next == kNoSector) {
            type = kLod;
            next = nearestMissing(kLod);
        }
        if (next == kNoSector) {
            windowComplete = true;
            return false;
        }
        auto& layer = layers[type];
        auto& sector = layer.cells[next];
        if (std::fseek(layer.file.get(), sector.offset, SEEK_SET) != 0) {
            sector.failed = true;
            ++streamErrors;
            return true;
        }
        pendingSector = next;
        pendingLayer = type;
        pendingBytes = 0;
        readBuffer.resize(sector.bytes / sizeof(u32));
    }

    auto& layer = layers[pendingLayer];
    auto& sector = layer.cells[pendingSector];
    auto* destination = reinterpret_cast<u8*>(readBuffer.data()) + pendingBytes;
    const unsigned bytes = std::min(kReadSlice, sector.bytes - pendingBytes);
    if (std::fread(destination, 1, bytes, layer.file.get()) != bytes) {
        sector.failed = true;
    } else {
        pendingBytes += bytes;
        if (pendingBytes != sector.bytes) return true;
        sector.failed = !finishSector();
    }
    if (sector.failed) ++streamErrors;
    cancelRead();
    return true;
}

bool City::startAt(float x, float y, float height, float yaw) {
    position = {x, y, height, yaw};
    inWater = false;
    currentSector = kNoSector;
    cancelRead();
    while (streamStep()) {}
    return currentSector != kNoSector && layers[kDetail].cells[currentSector].loaded() &&
           findFloor(x, y, height, position.height);
}

City::Arrival City::prepareArrival() {
    const unsigned sector = sectorAt(position.x, position.y);
    if (sector == kNoSector) return Arrival::Unavailable;
    streamStep();
    const auto& detail = layers[kDetail].cells[sector];
    const auto& lod = layers[kLod].cells[sector];
    if (!detail.bytes || detail.failed) return Arrival::Unavailable;
    return detail.loaded() && (lod.loaded() || !lod.bytes || lod.failed) ? Arrival::Ready : Arrival::Loading;
}

bool City::reset() {
    return startAt(0, 0, 0, startingHeading);
}

City::Collider City::Sector::collider(const Tile& tile, unsigned i) const {
    Collider face{};
    const auto* base = data.data() + tile.collisionOffset / sizeof(u32);
    std::memcpy(&face, base + i * (sizeof(Collider) / sizeof(u32)), sizeof(face));
    return face;
}

bool City::preferDetail(unsigned id, int detailRadius) const {
    const auto& detail = layers[kDetail].cells[id];
    if (!detail.loaded()) return false;
    if (!layers[kLod].cells[id].loaded()) return true;
    const int x = int(position.x), y = int(position.y), cell = int(side);
    const int dx = std::max({detail.x - x, x - detail.x - cell, 0});
    const int dy = std::max({detail.y - y, y - detail.y - cell, 0});
    return dx <= detailRadius && dy <= detailRadius &&
           dx * dx + dy * dy <= detailRadius * detailRadius;
}

bool City::sampleHeight(const Sector& sector, u8 surface, float worldX, float worldY,
                        float low, float high, float& height) const {
    bool found = false;
    const float x = worldX - sector.x, y = worldY - sector.y;
    if (x < 0 || x > side || y < 0 || y > side) return false;
    const int px = int(x), py = int(y);
    for (const Tile& tile : sector.tiles) {
        if (px < tile.minX || px > tile.maxX || py < tile.minY || py > tile.maxY) continue;
        for (unsigned i = 0; i < tile.colliders; ++i) {
            const Collider face = sector.collider(tile, i);
            if (!(face.flags & surface)) continue;
            const auto [a, b, c] = face.points;
            if (x < std::min({a.x, b.x, c.x}) || x > std::max({a.x, b.x, c.x}) ||
                y < std::min({a.y, b.y, c.y}) || y > std::max({a.y, b.y, c.y})) continue;
            const float area = cross(b.x - a.x, b.y - a.y, c.x - a.x, c.y - a.y);
            if (!area || (area < 0 && surface == kWalkable)) continue;
            const float l = cross(x - a.x, y - a.y, c.x - a.x, c.y - a.y) / area;
            const float m = cross(b.x - a.x, b.y - a.y, x - a.x, y - a.y) / area;
            if (l < -.0001f || m < -.0001f || l + m > 1.0001f) continue;
            const float z = a.height + l * (b.height - a.height) + m * (c.height - a.height);
            if (z < low || z > high) continue;
            low = height = z;
            found = true;
        }
    }
    return found;
}

bool City::groundBetween(float x, float y, float low, float high, float& height) const {
    const auto& layer = layers[kDetail];
    bool found = false;
    for (unsigned id : layer.resident) {
        if (sampleHeight(layer.cells[id], kWalkable, x, y, low, high, height)) {
            low = height;
            found = true;
        }
    }
    return found;
}

bool City::findFloor(float x, float y, float previous, float& height) const {
    return groundBetween(x, y, previous - 64, previous + 40, height);
}

bool City::waterAt(float x, float y, float& height) const {
    const unsigned id = sectorAt(x, y);
    return id != kNoSector && sampleHeight(layers[kLod].cells[id], kWater, x, y, -32768, 32767, height);
}

bool City::touchesWall(float worldX, float worldY, float ground) const {
    return touchesWall(worldX, worldY, ground, kBodyRadius);
}

bool City::touchesWall(float worldX, float worldY, float ground, float radius) const {
    const float waist = ground + 63;
    const auto& layer = layers[kDetail];
    const int margin = int(radius) + 1, cell = int(side);
    for (unsigned id : layer.resident) {
        const auto& sector = layer.cells[id];
        const float x = worldX - sector.x, y = worldY - sector.y;
        const int px = int(x), py = int(y);
        if (px < -margin || px > cell + margin || py < -margin || py > cell + margin) continue;
        for (const Tile& tile : sector.tiles) {
            if (px < tile.minX - margin || px > tile.maxX + margin ||
                py < tile.minY - margin || py > tile.maxY + margin) continue;
            for (unsigned i = 0; i < tile.colliders; ++i) {
                const Collider face = sector.collider(tile, i);
                if (!(face.flags & kWall)) continue;
                const auto [a, b, c] = face.points;
                if (waist <= std::min({a.height, b.height, c.height}) ||
                    waist >= std::max({a.height, b.height, c.height}) ||
                    x < std::min({a.x, b.x, c.x}) - radius || x > std::max({a.x, b.x, c.x}) + radius ||
                    y < std::min({a.y, b.y, c.y}) - radius || y > std::max({a.y, b.y, c.y}) + radius) continue;
                float edgeX[2], edgeY[2];
                unsigned count = 0;
                for (unsigned j = 0; j < 3; ++j) {
                    const Point& p = face.points[j];
                    const Point& q = face.points[(j + 1) % 3];
                    if ((p.height < waist) == (q.height < waist)) continue;
                    const float t = (waist - p.height) / (q.height - p.height);
                    edgeX[count] = p.x + t * (q.x - p.x);
                    edgeY[count++] = p.y + t * (q.y - p.y);
                }
                if (count != 2) continue;
                const float dx = edgeX[1] - edgeX[0], dy = edgeY[1] - edgeY[0];
                const float length = dx * dx + dy * dy;
                const float along = length > 0
                    ? std::clamp(((x - edgeX[0]) * dx + (y - edgeY[0]) * dy) / length, 0.0f, 1.0f) : 0;
                const float rx = x - (edgeX[0] + along * dx), ry = y - (edgeY[0] + along * dy);
                if (rx * rx + ry * ry < radius * radius) return true;
            }
        }
    }
    return false;
}

bool City::placeOnFoot(StreetPosition& candidate) const {
    return collisionReady(candidate) && findFloor(candidate.x, candidate.y, candidate.height, candidate.height) &&
           !touchesWall(candidate.x, candidate.y, candidate.height);
}

bool City::collisionReady(const StreetPosition& point) const {
    const unsigned sector = sectorAt(point.x, point.y);
    return sector != kNoSector && layers[kDetail].cells[sector].loaded();
}

namespace {
constexpr std::array<float, 3> kCarSamples{-131, 0, 94};
}

bool City::vehicleCollisionPending(const StreetPosition& point) const {
    const float fx = std::sin(point.yaw), fy = std::cos(point.yaw);
    for (float sample : kCarSamples) {
        const auto sector = sectorAt(point.x + sample * fx, point.y + sample * fy);
        if (sector == kNoSector) continue;
        const auto& detail = layers[kDetail].cells[sector];
        if (detail.bytes && !detail.failed && !detail.loaded()) return true;
    }
    return false;
}

bool City::placeVehicle(StreetPosition& candidate, RoadVehicle type) const {
    const bool motorcycle = type == RoadVehicle::Motorcycle;
    constexpr std::array<float, 3> bikeSamples{-66, 0, 76};
    const float radius = motorcycle ? 47 : 106;
    const float fx = std::sin(candidate.yaw), fy = std::cos(candidate.yaw);
    if (!placeOnFoot(candidate)) return false;
    for (float offset : motorcycle ? bikeSamples : kCarSamples) {
        const float x = candidate.x + offset * fx, y = candidate.y + offset * fy;
        const unsigned sector = sectorAt(x, y);
        float ground;
        if (sector == kNoSector || !layers[kDetail].cells[sector].loaded() ||
            !findFloor(x, y, candidate.height, ground) || touchesWall(x, y, ground, radius)) return false;
        float water;
        if (motorcycle && waterAt(x, y, water) && ground < water + kMinDryHeight) return false;
    }
    return true;
}

bool City::placeOnWater(StreetPosition& candidate, float radius) const {
    const unsigned id = sectorAt(candidate.x, candidate.y);
    if (id == kNoSector) return false;
    const auto& detail = layers[kDetail].cells[id];
    if ((detail.bytes && !detail.loaded()) || !waterAt(candidate.x, candidate.y, candidate.height)) return false;
    float solid;
    return !groundBetween(candidate.x, candidate.y, candidate.height + kShoreExitHeight,
                          candidate.height + 232, solid) &&
           !touchesWall(candidate.x, candidate.y, candidate.height - 40, radius);
}

bool City::aircraftFloor(const StreetPosition& point, float ceiling, float& floor, bool& dry) const {
    const unsigned id = sectorAt(point.x, point.y);
    if (id == kNoSector) return false;
    const auto& detail = layers[kDetail].cells[id];
    if (detail.bytes && !detail.loaded()) return false;
    float sea;
    const bool wet = waterAt(point.x, point.y, sea);
    dry = groundBetween(point.x, point.y, wet ? sea + kShoreExitHeight : -32768, ceiling, floor);
    if (dry) return true;
    if (!wet) return false;
    // Hold the skids clear of the sea. Only dry ground can be a landing surface.
    floor = sea + 74;
    return true;
}

bool City::aircraftClear(const StreetPosition& point, float heightAboveSkids, float radius) const {
    return !touchesWall(point.x, point.y, point.height + heightAboveSkids - 63, radius);
}

bool City::reachShore(float x, float y) {
    float height;
    if (!groundBetween(x, y, position.height + kShoreExitHeight, position.height + kShoreReach, height) ||
        touchesWall(x, y, height)) return false;
    position = {x, y, height, position.yaw};
    inWater = false;
    return true;
}

bool City::move(float x, float y) {
    const unsigned id = sectorAt(x, y);
    if (id == kNoSector) return false;
    const auto& detail = layers[kDetail].cells[id];
    if (detail.bytes && !detail.loaded()) return false;
    StreetPosition candidate{x, y, position.height, position.yaw};
    float water;
    const bool hasWater = waterAt(x, y, water);
    if (!inWater) {
        if (placeOnFoot(candidate) && (!hasWater || candidate.height >= water + kMinDryHeight)) {
            position = candidate;
            return true;
        }
        float floor;
        if (!hasWater || touchesWall(x, y, position.height) ||
            groundBetween(x, y, water + kMinDryHeight, position.height + 85, floor)) return false;
        position = {x, y, water, position.yaw};
        inWater = true;
        return true;
    }
    if (reachShore(x, y)) return true;
    if (hasWater && !touchesWall(x, y, water - 47)) {
        position = {x, y, water, position.yaw};
        return true;
    }
    const float dx = x - position.x, dy = y - position.y, step = std::hypot(dx, dy);
    if (step <= .001f) return false;
    // The swimmer can reach land just past a low quay wall.
    for (float distance : {28.0f, 49.0f, 71.0f}) {
        if (reachShore(position.x + distance * dx / step, position.y + distance * dy / step)) return true;
    }
    return false;
}

bool City::clearSight(const StreetPosition& from, const StreetPosition& to) const {
    if (std::abs(to.height - from.height) > 170) return false;
    const float dx = to.x - from.x, dy = to.y - from.y;
    const unsigned steps = unsigned(std::ceil(std::hypot(dx, dy) / 40));
    for (unsigned i = 1; i < steps; ++i) {
        const float t = float(i) / steps;
        const float eye = from.height + t * (to.height - from.height) + 63;
        if (touchesWall(from.x + t * dx, from.y + t * dy, eye)) return false;
    }
    return true;
}

bool City::projectileBlocked(const StreetPosition& from, const StreetPosition& to) const {
    const unsigned steps = std::max(1u, unsigned(std::ceil(std::sqrt(streetDistanceSquared(from, to)) / 30)));
    for (unsigned i = 1; i <= steps; ++i) {
        const float t = float(i) / steps;
        if (touchesWall(from.x + t * (to.x - from.x), from.y + t * (to.y - from.y),
                        from.height + t * (to.height - from.height) - 63, 12)) return true;
    }
    return false;
}

void City::input(unsigned held, float step) {
    const int turn = bool(held & KEY_RIGHT) - bool(held & KEY_LEFT);
    if (turn) position.yaw = std::remainder(position.yaw + turn * .038f, 2 * kPi);
    const int forward = bool(held & KEY_UP) - bool(held & KEY_DOWN);
    const int sideways = bool(held & KEY_R) - bool(held & KEY_L);
    if (!forward && !sideways) return;
    const float sine = std::sin(position.yaw), cosine = std::cos(position.yaw);
    const float stride = step * (forward && sideways ? .7071068f : 1);
    const float dx = stride * (forward * sine + sideways * cosine);
    const float dy = stride * (forward * cosine - sideways * sine);
    if (!move(position.x + dx, position.y + dy)) {
        if (dx != 0) move(position.x + dx, position.y);
        if (dy != 0) move(position.x, position.y + dy);
    }
}

StreetCamera City::chaseCamera(float maxDistance, float cameraHeight, float shoulder, float focusHeight) const {
    const float sine = std::sin(position.yaw), cosine = std::cos(position.yaw);
    const float h = position.height + cameraHeight;
    float distance = maxDistance;
    for (float d = 85; d <= maxDistance; d += 85) {
        if (touchesWall(position.x - d * sine, position.y - d * cosine, h - 63)) {
            distance = std::max(85.0f, d - 85);
            break;
        }
    }
    const float x = position.x - distance * sine, y = position.y - distance * cosine;
    float side = 0;
    for (float d = 25; d <= std::abs(shoulder); d += 25) {
        const float offset = std::copysign(d, shoulder);
        if (touchesWall(x + offset * cosine, y - offset * sine, h - 63)) break;
        side = offset;
    }
    return {x + side * cosine, y - side * sine, h, position.yaw,
            std::atan2(cameraHeight - focusHeight, distance + 100)};
}

CityTriangles City::draw(const StreetCamera& camera, unsigned budget, bool aerial) {
    const auto angle = s16(camera.yaw * (DEGREES_IN_CIRCLE / (2 * kPi)));
    const auto pitch = s16(camera.pitch * (DEGREES_IN_CIRCLE / (2 * kPi)));
    const int sine = sinLerp(angle), cosine = cosLerp(angle);
    const int eyeX = int(camera.x), eyeY = int(camera.y);
    const int detailRadius = aerial ? 4200 : budget < 800 ? 4800 : kDetailRadius;

    unsigned lodAvailable = 0;
    for (unsigned type = 0; type < layers.size(); ++type) {
        auto& choices = visible[type];
        choices.clear();
        const auto& layer = layers[type];
        const int distanceLimit = type == kDetail ? kDetailViewDistance : kLodViewDistance;
        for (unsigned id : layer.resident) {
            const bool selectedLayer = preferDetail(id, detailRadius) == (type == kDetail);
            if (!selectedLayer && (!aerial || type == kDetail)) continue;
            const auto& sector = layer.cells[id];
            const int x = eyeX - sector.x, y = eyeY - sector.y;
            for (const auto& tile : sector.tiles) {
                const bool ocean = aerial && tile.material >= kFirstWaterMaterial;
                if (!selectedLayer && !ocean) continue;
                // From above, keep the original ocean continuous across the detail transition.
                if (ocean && type == kDetail && layers[kLod].cells[id].loaded()) continue;
                const int dx = (tile.minX + tile.maxX) / 2 - x, dy = (tile.minY + tile.maxY) / 2 - y;
                const int reach = distanceLimit + tile.radius;
                // Reject outside the axis bounds before squaring. A recent
                // cache entry can be far outside the current window after reset.
                if (std::abs(dx) > reach || std::abs(dy) > reach) continue;
                const int distance = dx * dx + dy * dy;
                const int ahead = (sine * dx + cosine * dy) >> 12;
                const int lateral = std::abs(cosine * dx - sine * dy) >> 12;
                if (distance > reach * reach || ahead < -tile.radius ||
                    10 * lateral > 9 * ahead + 14 * tile.radius) continue;
                const int nx = std::max({tile.minX - x, x - tile.maxX, 0});
                const int ny = std::max({tile.minY - y, y - tile.maxY, 0});
                const unsigned order = nx * nx + ny * ny + (distance >> 6);
                choices.push_back({&sector, &tile, ocean ? order / 2 : order, 0});
                if (type == kLod) lodAvailable += tile.faces;
            }
        }
        std::sort(choices.begin(), choices.end(), [](const DrawTile& a, const DrawTile& b) {
            return a.distance < b.distance;
        });
    }

    sortedDraws.clear();
    const auto select = [&](unsigned type, unsigned limit) {
        unsigned submitted = 0;
        for (DrawTile draw : visible[type]) {
            draw.faces = std::min(limit - submitted, unsigned(draw.tile->faces));
            if (!draw.faces) break;
            sortedDraws.push_back(draw);
            submitted += draw.faces;
        }
        return submitted;
    };
    const unsigned lodReserve = std::min(lodAvailable, aerial ? budget * 3 / 5 :
                                                         std::min(kLodReservation, budget / 3));
    const unsigned nearCount = select(kDetail, budget - lodReserve);
    const unsigned lodCount = select(kLod, budget - nearCount);

    std::sort(sortedDraws.begin(), sortedDraws.end(), [](const DrawTile& a, const DrawTile& b) {
        if (a.sector->y != b.sector->y) return a.sector->y < b.sector->y;
        if (a.sector->x != b.sector->x) return a.sector->x < b.sector->x;
        return a.tile->material < b.tile->material;
    });
    const auto applyView = [&](int originX, int originY) {
        glLoadIdentity();
        glRotateXi(pitch);
        glRotateYi(angle);
        glTranslatef32(vertexCoord(originX - camera.x), -vertexCoord(camera.height),
                     vertexCoord(camera.y - originY));
    };
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | kClipAtFarPlane);
    const Sector* current = nullptr;
    int bound = 0;
    for (const DrawTile& draw : sortedDraws) {
        if (current != draw.sector) {
            current = draw.sector;
            applyView(current->x, current->y);
        }
        const int handle = textures[draw.tile->material];
        if (handle != bound) {
            glBindTexture(GL_TEXTURE_2D, handle);
            bound = handle;
        }
        drawList(current->data.data() + draw.tile->commandsOffset / sizeof(u32),
                 2 + kWordsPerFace * draw.faces);
    }
    applyView(renderOriginX(), renderOriginY());
    return {nearCount, lodCount};
}
