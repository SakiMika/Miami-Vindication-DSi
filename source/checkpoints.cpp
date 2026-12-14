#include "checkpoints.hpp"

#include <cmath>
#include <cstring>

namespace {

constexpr float kFixed = 4096.0f / 3200;
constexpr float kActivationRadius = 158;

}  // namespace

bool Checkpoints::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/checkpoint.bin", "rb"), std::fclose);
    char magic[4];
    int texture;
    return file && std::fread(magic, 1, sizeof(magic), file.get()) == sizeof(magic) &&
           !std::memcmp(magic, "MCP1", 4) && glGenTextures(1, &texture) &&
           loadIndexedVehicleTexture(file.get(), texture, 32, 8, 16) &&
           arrow.readGeometry(file.get(), texture) && arrow.triangles == 38 && std::fgetc(file.get()) == EOF;
}

void Checkpoints::reset(const StreetPosition& start) {
    points[0] = {start, true};
    useStart();
}

bool Checkpoints::update(const City& city, bool onFoot) {
    const auto& player = city.player();
    for (unsigned i = 0; i < points.size(); ++i) {
        auto& point = points[i];
        const float distance = streetDistanceSquared(point.position, player);
        if (!point.grounded && distance < 5700 * 5700) point.grounded = city.placeOnFoot(point.position);
        if (!onFoot || i == selected || !reached(city, i + 1)) continue;
        point.position.yaw = player.yaw;
        selected = i;
        return true;
    }
    return false;
}

bool Checkpoints::reached(const City& city, unsigned number) const {
    const auto& point = points[number - 1];
    const auto& player = city.player();
    return point.grounded && streetDistanceSquared(point.position, player) < kActivationRadius * kActivationRadius &&
           std::abs(player.height - point.position.height) < 78 && city.clearSight(player, point.position);
}

const StreetPosition* Checkpoints::otherNearby(const StreetPosition& from) const {
    const StreetPosition* closest = nullptr;
    float distance = 9500 * 9500;
    for (unsigned i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        if (i == selected || !point.grounded) continue;
        const float candidate = streetDistanceSquared(from, point.position);
        if (candidate >= distance) continue;
        distance = candidate;
        closest = &point.position;
    }
    return closest;
}

Checkpoints::DrawPlan Checkpoints::plan(const StreetCamera& camera, unsigned budget, unsigned objective,
                                      const StreetPosition* marker) const {
    DrawPlan plan;
    if (objective && arrow.triangles <= budget && points[objective - 1].grounded &&
        streetVisible(camera, points[objective - 1].position, 105, 4600)) {
        plan = {1u << (objective - 1), arrow.triangles};
    }
    if (!objective && marker && arrow.triangles <= budget && streetVisible(camera, *marker, 105, 4600)) {
        plan.custom = marker;
        plan.triangles = arrow.triangles;
    }
    for (unsigned i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        if ((plan.mask & (1u << i)) || arrow.triangles > budget - plan.triangles || !point.grounded ||
            !streetVisible(camera, point.position, 105, 4600)) continue;
        plan.mask |= 1u << i;
        plan.triangles += arrow.triangles;
    }
    return plan;
}

void Checkpoints::draw(const DrawPlan& plan, const City& city, unsigned frame, unsigned objective) const {
    const auto drawArrow = [&](const StreetPosition& p, unsigned i, u16 color) {
        const float bob = 13 * std::sin(float((frame + 17 * i) % 96) * .06544985f);
        glPushMatrix();
        glTranslatef32(std::lround((p.x - city.renderOriginX()) * kFixed),
                       std::lround((p.height + bob) * kFixed),
                       std::lround(-(p.y - city.renderOriginY()) * kFixed));
        glRotateYi(int(((frame + 31 * i) % 210) * DEGREES_IN_CIRCLE / 210));
        glColor(color);
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(56) | POLY_CULL_NONE);
        arrow.draw();
        glPopMatrix(1);
    };
    for (unsigned i = 0; i < points.size(); ++i) {
        if (!(plan.mask & (1u << i))) continue;
        const u16 color = i + 1 == objective ? RGB15(31, 16, 28) :
                          i == selected ? RGB15(11, 31, 31) : RGB15(31, 26, 12);
        drawArrow(points[i].position, i, color);
    }
    if (plan.custom) drawArrow(*plan.custom, points.size(), RGB15(31, 16, 28));
}
