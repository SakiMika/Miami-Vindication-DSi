#include "spawns.hpp"

#include <cmath>
#include <cstring>
#include <limits>

namespace {
constexpr float kRadiansPerDegree = 3.14159265358979f / 180;

template<class T> bool readTable(FILE* file, std::vector<T>& output, unsigned size) {
    output.resize(size);
    return std::fread(output.data(), sizeof(T), size, file) == size;
}
}

StreetPosition SpawnMap::Point::position() const {
    return {float(x), float(y), float(z), yaw * kRadiansPerDegree};
}

bool SpawnMap::Zone::contains(const StreetPosition& p) const {
    return p.x >= left && p.x <= right && p.y >= south && p.y <= north && p.height >= bottom && p.height <= top;
}

bool SpawnMap::load(const Roster& roster) {
    struct Header { char magic[4]; u16 pickups, points, zones, pool; };
    static_assert(sizeof(Header) == 12);
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/roster/spawns.bin", "rb"), std::fclose);
    Header header{};
    if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 || std::memcmp(header.magic, "MSP1", 4) ||
        !header.pickups || header.pickups > kMaxPickups || !header.points || header.points > 2048 ||
        !header.zones || header.zones > 256 || !header.pool || header.pool > 8192 ||
        !readTable(file.get(), items, header.pickups) || !readTable(file.get(), locations, header.points) ||
        !readTable(file.get(), volumes, header.zones) || !readTable(file.get(), pool, header.pool) ||
        std::fgetc(file.get()) != EOF) return false;
    for (const auto id : pool) if (id >= roster.size()) return false;
    for (const auto& item : items) {
        if (!item.amount || !item.respawnFrames || (item.asset != Roster::kNone &&
            (item.asset >= roster.size() || roster.entry(item.asset).kind != Roster::Kind::Weapon))) return false;
    }
    for (const auto& point : locations) {
        if (!point.count || point.pool + point.count > pool.size() || point.yaw < 0 || point.yaw >= 360 ||
            point.category > Site::Roadblock) return false;
    }
    for (const auto& zone : volumes) {
        if (!zone.count || zone.pool + zone.count > pool.size() || zone.left >= zone.right ||
            zone.south >= zone.north || zone.bottom >= zone.top || zone.category > District::Boat) return false;
    }
    index = &roster;
    return true;
}

Roster::Id SpawnMap::districtModel(District district, Roster::Kind kind, const StreetPosition& p,
                                   unsigned variation, Roster::Id requested) const {
    Roster::Id chosen = Roster::kNone;
    float smallest = std::numeric_limits<float>::max();
    for (const auto& zone : volumes) {
        if (zone.category != district || !zone.contains(p)) continue;
        const float area = float(zone.right - zone.left) * (zone.north - zone.south);
        if (area >= smallest) continue;
        for (unsigned i = 0; i < zone.count; ++i) {
            const auto id = pool[zone.pool + (variation + i) % zone.count];
            if ((requested != Roster::kNone && id != requested) || index->entry(id).kind != kind) continue;
            chosen = id;
            smallest = area;
            break;
        }
    }
    return chosen;
}
