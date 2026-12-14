#include "pickups.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kPickupRadius = 112;
constexpr float kFixed = 4096.0f / 3200;
constexpr unsigned kDropDelay = 15;
constexpr unsigned kDropLifetime = 45 * 60;

}  // namespace

bool Pickups::load(const SpawnMap& spawns) {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/medkit.bin", "rb"), std::fclose);
    char magic[4];
    int texture;
    if (!file || std::fread(magic, 1, sizeof(magic), file.get()) != sizeof(magic) ||
        std::memcmp(magic, "MHK1", 4) || !glGenTextures(1, &texture) ||
        !loadIndexedVehicleTexture(file.get(), texture, 64, 32, 16) ||
        !medkit.readGeometry(file.get(), texture) || medkit.triangles != 12 || std::fgetc(file.get()) != EOF) return false;
    items.clear();
    items.reserve(spawns.pickups().size() + kDropSlots);
    for (const auto& item : spawns.pickups()) items.push_back({item.position(), item.asset, item.amount, item.respawnFrames});
    authoredCount = items.size();
    // Keep the HUD and draw-plan references stable as drops are added or collected.
    items.resize(authoredCount + kDropSlots);
    return true;
}

void Pickups::reset() {
    for (unsigned i = 0; i < authoredCount; ++i) items[i].cooldown = 0;
    std::fill(items.begin() + authoredCount, items.end(), Item{});
}

void Pickups::dropWeapon(const StreetPosition& position, Roster::Id asset, u16 rounds) {
    auto drop = std::min_element(items.begin() + authoredCount, items.end(),
        [](const Item& a, const Item& b) { return a.lifetime < b.lifetime; });
    if (drop == items.end() || asset == Roster::kNone) return;
    *drop = {position, asset, rounds, 0, kDropDelay, kDropLifetime};
}

unsigned Pickups::update(const City& city, bool walking, WeaponInventory& weapons, bool needsHealth) {
    const auto& player = city.player();
    unsigned collected = 0;
    received = {};
    receivedDrop = false;
    for (auto& item : items) {
        if (item.dropped() && (!item.lifetime || !--item.lifetime)) {
            item.resident = false;
            continue;
        }
        const auto distance = streetDistanceSquared(player, item.position);
        item.resident = distance < 9800 * 9800 && city.collisionReady(item.position);
        const bool nearby = distance < kPickupRadius * kPickupRadius &&
                            std::abs(player.height - item.position.height) < 115;
        if (item.cooldown) {
            if (item.dropped() || item.cooldown > 1 || !nearby) --item.cooldown;
            continue;
        }
        const Kind type = item.kind();
        if (!walking || !nearby || !item.available() || (collected & type) ||
            (type == Health && !needsHealth) || !city.clearSight(player, item.position)) continue;
        if (type == Ammo) {
            received = weapons.pickup(item.asset, item.amount);
            if (received.weapon == Weapon::Fists) continue;
            receivedDrop = item.dropped();
            if (receivedDrop) {
                item.amount -= received.rounds;
                if (!item.amount) item.lifetime = 0;
            }
        }
        item.cooldown = item.respawnFrames;
        collected |= type;
    }
    return collected;
}

const StreetPosition* Pickups::nearest(Kind kind, const StreetPosition& from) const {
    const StreetPosition* nearest = nullptr;
    float closest = 9600 * 9600;
    for (const auto& item : items) {
        const float distance = streetDistanceSquared(item.position, from);
        if (item.kind() != kind || !item.available() || distance >= closest) continue;
        nearest = &item.position;
        closest = distance;
    }
    return nearest;
}

Pickups::DrawPlan Pickups::plan(Roster& roster, const StreetCamera& camera, unsigned budget, bool drops) const {
    DrawPlan plan;
    struct Candidate { unsigned index; float distance; };
    std::array<Candidate, SpawnMap::kMaxPickups + kDropSlots> candidates;
    unsigned count = 0;
    const unsigned end = drops ? items.size() : authoredCount;
    for (unsigned i = drops ? authoredCount : 0; i < end; ++i) {
        const auto& item = items[i];
        const bool visible = item.dropped() ? item.resident && item.lifetime : item.available();
        if (!visible || !streetVisible(camera, item.position, 75, 2800)) continue;
        candidates[count++] = {i, streetDistanceSquared(item.position, {camera.x, camera.y})};
    }
    std::sort(candidates.begin(), candidates.begin() + count, [](const auto& a, const auto& b) {
        return a.distance < b.distance;
    });
    for (unsigned i = 0; i < count && plan.count < plan.visible.size(); ++i) {
        const auto index = candidates[i].index;
        const auto& item = items[index];
        const auto* model = item.kind() == Ammo ? roster.get(item.asset, true) : nullptr;
        if (item.kind() == Ammo && !model) continue;
        const unsigned faces = model ? model->faces(true) : medkit.triangles;
        if (faces > budget - plan.triangles) continue;
        plan.visible[plan.count++] = {index, model};
        plan.triangles += faces;
    }
    return plan;
}

void Pickups::draw(const DrawPlan& plan, const City& city, unsigned frame) const {
    glColor(RGB15(31, 31, 31));
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto& visible = plan.visible[i];
        const auto& item = items[visible.index];
        const auto& p = item.position;
        const float bob = item.dropped() ? 10 + 22 * std::sin(item.cooldown * 3.14159265f / kDropDelay) :
                          visible.model ? 5 * std::sin(float((frame + visible.index * 29) % 120) * .05235988f) : 0;
        const int yaw = item.dropped() ? int(-p.yaw * DEGREES_IN_CIRCLE / 6.2831853f) :
                        visible.model ? int(((frame + visible.index * 29) % 180) * DEGREES_IN_CIRCLE / 180) : 0;
        glPushMatrix();
        glTranslatef32(std::lround((p.x - city.renderOriginX()) * kFixed),
                       std::lround((p.height + bob) * kFixed),
                       std::lround(-(p.y - city.renderOriginY()) * kFixed));
        glRotateYi(yaw);
        if (item.dropped()) glRotateXi(DEGREES_IN_CIRCLE / 4);
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(57) | POLY_CULL_NONE);
        if (visible.model) visible.model->drawHere(true);
        else medkit.draw();
        glPopMatrix(1);
    }
}

#if defined(LOOT_VERIFY) || defined(SWAT_VERIFY) || defined(GUARDS_VERIFY)
unsigned Pickups::testDropCount() const {
    return std::count_if(items.begin() + authoredCount, items.end(), [](const Item& item) { return item.lifetime; });
}

const StreetPosition* Pickups::testDropPosition() const {
    const auto drop = std::find_if(items.begin() + authoredCount, items.end(), [](const Item& item) { return item.lifetime; });
    return drop != items.end() ? &drop->position : nullptr;
}
#endif
