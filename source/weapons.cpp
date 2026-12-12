#include "weapons.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr unsigned kAmmoLimit = 99;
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
    return file && std::fread(magic, 1, sizeof(magic), file.get()) == sizeof(magic) &&
           !std::memcmp(magic, "MWF1", 4) && glGenTextures(1, &fireTexture) &&
           loadIndexedVehicleTexture(file.get(), fireTexture, 32, 32, 16) && std::fgetc(file.get()) == EOF;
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
                              const StreetPosition* target, float range) {
    type = attack;
    asset = attack == Attack::Rocket ? Roster::kNone : model;
    source = from;
    source.height += 115;
    goal = streetOffset(from, 0, attack == Attack::Rocket ? range : range * .72f);
    if (target && streetDistanceSquared(from, *target) <= range * range) goal = *target;
    goal.height += attack == Attack::Rocket ? 95 : 12;
    position = source;
    const float distance = std::sqrt(streetDistanceSquared(source, goal));
    duration = attack == Attack::Rocket ? std::clamp(unsigned(distance / 120), 4u, 27u) : 29;
    elapsed = burst = 0;
}

bool WeaponProjectile::step(const City& city) {
    if (burst) --burst;
    if (!flying()) return false;
    const float t = float(++elapsed) / duration;
    const float arc = type == Attack::Rocket ? 0 : 540 * t * (1 - t);
    const StreetPosition next{source.x + t * (goal.x - source.x), source.y + t * (goal.y - source.y),
                              source.height + t * (goal.height - source.height) + arc, source.yaw};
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
    if ((!flying() && !burst) || !streetVisible(camera, position, 100, 5600) || budget < 4) return 0;
    if (flying() && asset != Roster::kNone) {
        const auto* model = roster.get(asset, true);
        if (model && model->faces(true) <= budget) {
            visual = model;
            faces = model->faces(true);
        }
    } else {
        faces = 4;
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
    constexpr float fixed = 4096.0f / 3200;
    const int size = burst ? (type == Attack::Molotov ? 66 + burst : 136 - burst * 6) : 13;
    glPushMatrix();
    glTranslatef32(std::lround((position.x - city.renderOriginX()) * fixed), std::lround(position.height * fixed),
                   std::lround(-(position.y - city.renderOriginY()) * fixed));
    glBindTexture(GL_TEXTURE_2D, fireTexture);
    glPolyFmt(POLY_ALPHA(burst ? std::min(27u, 7 + burst) : 31) | POLY_ID(56) | POLY_CULL_NONE);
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
