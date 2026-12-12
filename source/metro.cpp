#include "metro.hpp"

#include <cmath>
#include <cstring>

bool Metro::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/roster/rail.bin", "rb"), std::fclose);
    char magic[4];
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MRL1", 4)) return false;
    for (auto& route : routes) {
        u16 count;
        if (std::fread(&count, sizeof(count), 1, file.get()) != 1 || count < 2 || count > 200) return false;
        route.track.resize(count);
        if (std::fread(route.track.data(), sizeof(Point), count, file.get()) != count) return false;
        for (unsigned i = 1; i < count; ++i) {
            const auto& a = route.track[i - 1];
            const auto& b = route.track[i];
            if (std::hypot(float(a.x - b.x), float(a.y - b.y)) < 1) return false;
        }
    }
    return std::fgetc(file.get()) == EOF;
}

void Metro::update() {
    for (auto& route : routes) {
        if (route.wait) {
            --route.wait;
            continue;
        }
        route.distance += 19;
        while (true) {
            const auto& a = route.track[route.segment];
            const auto& b = route.track[route.segment + 1];
            const float dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
            if (route.distance < length) {
                const float progress = route.distance / length;
                route.position = {a.x + dx * progress, a.y + dy * progress, a.z + (b.z - a.z) * progress,
                                  std::atan2(dx, dy)};
                break;
            }
            route.distance -= length;
            if (++route.segment + 1 == route.track.size()) {
                route.segment = 0;
                route.distance = 0;
                route.wait = 310;
                break;
            }
        }
    }
}

unsigned Metro::prepare(Roster& roster, const StreetCamera& camera, unsigned budget) {
    unsigned faces = 0;
    model = nullptr;
    for (auto& route : routes) {
        route.visible = false;
        if (route.wait || !streetVisible(camera, route.position, 370, 8000)) continue;
        if (!model) model = roster.get(roster.pick(Roster::Kind::Metro, 0));
        if (!model || model->faces(true) > budget - faces) continue;
        route.visible = true;
        faces += model->faces(true);
    }
    return faces;
}

void Metro::draw(const City& city) const {
    if (!model) return;
    for (const auto& route : routes) if (route.visible) {
        model->draw(route.position, city.renderOriginX(), city.renderOriginY(), 51, true);
    }
}
