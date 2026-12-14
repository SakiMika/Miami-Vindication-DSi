#include "weapons.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr unsigned kAmmoLimit = 99;
void drawBillboard(const StreetPosition& position, int originX, int originY, int texture,
                   int size, unsigned alpha, unsigned id);
constexpr WeaponSpec kSpecs[]{
    {"FISTS", "", WeaponPose::Handgun, Attack::None, 0, 0, 0, false},
    {"BERETTA", "gun_beretta", WeaponPose::Handgun, Attack::Shot, 12, 10, 2000, false},
    {"AK47", "gun_ak47", WeaponPose::Rifle, Attack::Shot, 30, 6, 3100, true},
    {"UZI", "gun_uzi", WeaponPose::Handgun, Attack::Shot, 32, 4, 1800, true},
    {"SHOTGUN", "gun_customized_pgs", WeaponPose::Rifle, Attack::Spread, 8, 31, 1250, false},
    {"SNIPER", "gun_sniper", WeaponPose::HighRifle, Attack::Shot, 5, 42, 4650, false},
    {"FLAMER", "gun_flame_thrower", WeaponPose::Flame, Attack::Flame, 64, 4, 830, true},
    {"GRENADE", "gun_grenade", WeaponPose::Throw, Attack::Grenade, 0, 38, 1450, false},
    {"MOLOTOV", "gun_molotov", WeaponPose::Throw, Attack::Molotov, 0, 38, 1170, false},
    {"RPG", "gun_rpg", WeaponPose::HighRifle, Attack::Rocket, 1, 34, 3000, false},
};
static_assert(std::size(kSpecs) == unsigned(Weapon::Count));
}

const WeaponSpec& weaponSpec(Weapon weapon) {
    return kSpecs[unsigned(weapon)];
}

bool WeaponInventory::load(const Roster& roster) {
    for (unsigned i = 1; i < slots.size(); ++i) {
        for (unsigned id = 0; id < roster.size(); ++id) {
            const auto& entry = roster.entry(id);
            if (entry.kind != Roster::Kind::Weapon || std::strcmp(entry.name, kSpecs[i].model)) continue;
            slots[i].asset = id;
            break;
        }
        if (slots[i].asset == Roster::kNone) return false;
    }
    reset();
    return true;
}

void WeaponInventory::reset() {
    for (auto& item : slots) {
        item.owned = false;
        item.rounds = item.reserve = 0;
    }
    slot(Weapon::Fists).owned = true;
    auto& pistol = slot(Weapon::Pistol);
    pistol.owned = true;
    pistol.rounds = weaponSpec(Weapon::Pistol).capacity;
    selected = Weapon::Fists;
}

void WeaponInventory::next() {
    do {
        selected = Weapon((unsigned(selected) + 1) % slots.size());
    } while (!slot(selected).owned);
}

WeaponInventory::Pickup WeaponInventory::pickup(Roster::Id asset, unsigned amount) {
    if (asset == Roster::kNone) return {};
    for (unsigned i = 1; i < slots.size(); ++i) {
        auto& item = slots[i];
        if (item.asset != asset) continue;
        const auto weapon = Weapon(i);
        const unsigned capacity = kSpecs[i].capacity;
        const bool acquired = !item.owned;
        const unsigned loaded = acquired ? std::min(capacity, amount) : 0;
        unsigned& stock = capacity ? item.reserve : item.rounds;
        const unsigned stored = std::min(kAmmoLimit - stock, amount - loaded);
        if (!acquired && amount && !stored) return {};
        if (!item.owned) {
            selected = weapon;
            item.owned = true;
            if (capacity) item.rounds = loaded;
        }
        stock += stored;
        return {weapon, loaded + stored};
    }
    return {};
}

bool WeaponInventory::canReload() const {
    return reserve() && rounds() < weaponSpec(selected).capacity;
}

bool WeaponProjectile::load() {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/models/weapon-fire.bin", "rb"), std::fclose);
    char magic[4];
    if (!file || std::fread(magic, 1, sizeof magic, file.get()) != sizeof magic ||
        std::memcmp(magic, "MWF3", 4) || !glGenTextures(textures.size(), textures.data()) ||
        !loadIndexedVehicleTexture(file.get(), textures[0], 32, 32, 16)) return false;
    alignas(4) std::array<u16, 32> palette{};
    alignas(4) std::array<u8, 1024> smoke{};
    if (std::fread(palette.data(), sizeof(u16), palette.size(), file.get()) != palette.size() ||
        std::fread(smoke.data(), 1, smoke.size(), file.get()) != smoke.size() ||
        std::fgetc(file.get()) != EOF) return false;
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    if (!glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB32_A3, TEXTURE_SIZE_32, TEXTURE_SIZE_32, 0, TEXGEN_OFF, smoke.data())) {
        return false;
    }
    glColorTableEXT(GL_TEXTURE_2D, 0, palette.size(), 0, 0, palette.data());
    return true;
}

void WeaponProjectile::reset() {
    visual = nullptr;
    elapsed = duration = burst = faces = 0;
}

bool WeaponInventory::fire() {
    auto& item = slot(selected);
    if (!item.rounds) return false;
    --item.rounds;
    return true;
}

void WeaponInventory::reload() {
    if (!canReload()) return;
    auto& item = slot(selected);
    const unsigned amount = std::min(weaponSpec(selected).capacity - item.rounds, item.reserve);
    item.rounds += amount;
    item.reserve -= amount;
}

void WeaponProjectile::launch(Attack attack, Roster::Id model, const StreetPosition& from,
                              const StreetPosition* target, float range, bool airTarget) {
    type = attack;
    asset = attack == Attack::Rocket ? Roster::kNone : model;
    source = from;
    source.height += 115;
    goal = streetOffset(from, 0, attack == Attack::Rocket ? range : range * .72f);
    const bool inRange = target && streetDistanceSquared(from, *target) <= range * range;
    if (inRange) goal = *target;
    if (!airTarget || !inRange || attack != Attack::Rocket) goal.height += attack == Attack::Rocket ? 95 : 12;
    position = source;
    const float distance = std::sqrt(streetDistanceSquared(source, goal));
    duration = attack == Attack::Rocket ? std::clamp(unsigned(distance / 120), 4u, 27u) : 29;
    elapsed = burst = 0;
}

bool WeaponProjectile::step(const City& city, const StreetPosition* airTarget) {
    if (burst) --burst;
    if (!flying()) return false;
    const float t = float(++elapsed) / duration;
    const float arc = type == Attack::Rocket ? 0 : 540 * t * (1 - t);
    const StreetPosition next{source.x + t * (goal.x - source.x), source.y + t * (goal.y - source.y),
                              source.height + t * (goal.height - source.height) + arc, source.yaw};
    if (type == Attack::Rocket && airTarget) {
        const float dx = next.x - position.x, dy = next.y - position.y, dz = next.height - position.height;
        const float ox = airTarget->x - position.x, oy = airTarget->y - position.y, oz = airTarget->height - position.height;
        const float length = dx * dx + dy * dy + dz * dz;
        const float along = length > 0 ? std::clamp((ox * dx + oy * dy + oz * dz) / length, 0.0f, 1.0f) : 0;
        const StreetPosition nearest{position.x + along * dx, position.y + along * dy,
                                     position.height + along * dz, position.yaw};
        const float height = nearest.height - airTarget->height;
        if (streetDistanceSquared(nearest, *airTarget) + height * height < 235.0f * 235.0f &&
            !city.projectileBlocked(position, nearest)) {
            position = nearest;
            duration = 0;
            burst = 11;
            return true;
        }
    }
    const bool blocked = city.projectileBlocked(position, next);
    if (!blocked) position = next;
    if (!blocked && elapsed < duration) return false;
    duration = 0;
    burst = type == Attack::Molotov ? 19 : 11;
    return true;
}

float WeaponProjectile::radius() const {
    return type == Attack::Molotov ? 330 : type == Attack::Grenade ? 410 : 470;
}

unsigned WeaponProjectile::prepare(Roster& roster, const StreetCamera& camera, unsigned budget) {
    visual = nullptr;
    faces = 0;
    if ((!flying() && !burst) || !streetVisible(camera, position, 100, 5600) || budget < kEffectFaces) return 0;
    if (flying() && asset != Roster::kNone) {
        const auto* model = roster.get(asset, true);
        if (model && model->faces(true) <= budget) {
            visual = model;
            faces = model->faces(true);
        }
    } else {
        faces = kEffectFaces;
    }
    return faces;
}

void WeaponProjectile::draw(const City& city) const {
    if (!faces) return;
    if (visual) {
        auto thrown = position;
        thrown.yaw += elapsed * .32f;
        visual->draw(thrown, city.renderOriginX(), city.renderOriginY(), 56, true);
        return;
    }
    const int size = burst ? (type == Attack::Molotov ? 66 + burst : 136 - burst * 6) : 13;
    drawBillboard(position, city.renderOriginX(), city.renderOriginY(), textures[0], size,
                  burst ? std::min(27u, 7 + burst) : 31, 56);
}

void WeaponProjectile::drawCrash(const StreetPosition& position, unsigned age, int originX, int originY,
                                 bool fire, bool smoke) const {
    if (fire) {
        const auto size = 124 + int(std::min(age, 16u)) * 9;
        drawBillboard(position, originX, originY, textures[0], size, 30 - std::min(22u, age / 2), 49);
    }
    if (smoke) {
        auto cloud = position;
        cloud.height += 65 + age * 4;
        drawBillboard(cloud, originX, originY, textures[1], 134 + int(age) * 2,
                      23 - std::min(21u, age / 3), 50);
    }
}

void WeaponProjectile::drawVehicleFire(const StreetPosition& position, unsigned frame, int originX, int originY,
                                       bool fire, bool smoke) const {
    const unsigned cycle = frame % 24;
    if (fire) {
        auto flame = position;
        flame.height += 45;
        drawBillboard(flame, originX, originY, textures[0], 72 + int(cycle % 8) * 3, 25, 49);
    }
    if (smoke) {
        auto cloud = position;
        cloud.height += 98 + cycle * (fire ? 5 : 3);
        drawBillboard(cloud, originX, originY, textures[1], 58 + int(cycle) * 2,
                      26 - cycle / 2, 50);
    }
}

namespace {
void drawBillboard(const StreetPosition& position, int originX, int originY, int texture,
                   int size, unsigned alpha, unsigned id) {
    constexpr float fixed = 4096.0f / 3200;
    glPushMatrix();
    glTranslatef32(std::lround((position.x - originX) * fixed), std::lround(position.height * fixed),
                   std::lround((originY - position.y) * fixed));
    glBindTexture(GL_TEXTURE_2D, texture);
    glPolyFmt(POLY_ALPHA(alpha) | POLY_ID(id) | POLY_CULL_NONE);
    glColor(RGB15(31, 31, 31));
    glBegin(GL_TRIANGLES);
    for (int angle : {0, DEGREES_IN_CIRCLE / 4}) {
        const int x = angle ? 0 : size, z = angle ? size : 0;
        glTexCoord2t16(0, 0); glVertex3v16(-x, size * 2, -z);
        glTexCoord2t16(0, 511); glVertex3v16(-x, -size / 2, -z);
        glTexCoord2t16(511, 511); glVertex3v16(x, -size / 2, z);
        glTexCoord2t16(0, 0); glVertex3v16(-x, size * 2, -z);
        glTexCoord2t16(511, 511); glVertex3v16(x, -size / 2, z);
        glTexCoord2t16(511, 0); glVertex3v16(x, size * 2, z);
    }
    glEnd();
    glPopMatrix(1);
}
}
