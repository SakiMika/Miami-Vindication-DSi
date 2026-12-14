#include <nds.h>
#include <filesystem.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "avatar.hpp"
#include "alligator.hpp"
#include "blast.hpp"
#include "vehicle-fires.hpp"
#include "boat.hpp"
#include "checkpoints.hpp"
#include "city.hpp"
#include "helicopter.hpp"
#include "hospital.hpp"
#include "hud.hpp"
#include "mission.hpp"
#include "metro.hpp"
#include "motorcycle.hpp"
#include "pickups.hpp"
#include "pursuit.hpp"
#include "roads.hpp"
#include "roster.hpp"
#include "spawns.hpp"
#include "traffic.hpp"

#ifdef CITY_VERIFY
extern "C" {
volatile s32 city_verify[384] = {0x4d424b31};
#ifdef HUD_VERIFY
alignas(4) u16 hud_verify_pixels[2][256 * 192]{};
#endif
}
#endif

namespace {

constexpr float kPi = 3.14159265f;
constexpr unsigned kPolygonBudget = 1560;
static_assert(Traffic::kCars + Pursuit::kMaxLevel + Roadblocks::kMax * Roadblocks::kCarsPer + 1 <=
              VehicleFires::kCapacity);
constexpr unsigned kMarkerFaces = 2;
constexpr unsigned kWakeFaces = 8;

using Travel = DeliveryMission::Travel;
enum class Respawn { Idle, Loading, Unavailable };
enum class ArrivalCause { Death, Retry, Restore };

Travel travelMode(const Traffic& traffic, const Boat& boat, const Helicopter& helicopter,
                  const Motorcycle& motorcycle) {
    if (helicopter.occupied()) return Travel::Helicopter;
    if (boat.occupied()) return Travel::Boat;
    if (motorcycle.occupied()) return Travel::Bike;
    if (traffic.driving()) return Travel::Taxi;
    return Travel::Foot;
}

void drawTargetMarker(const StreetPosition& target, const StreetCamera& camera, int originX, int originY,
                      bool aircraft) {
    constexpr float units = 4096.0f / 3200.0f;
    glPushMatrix();
    glTranslatef32(std::lround((target.x - originX) * units), std::lround((target.height + (aircraft ? 175 : 222)) * units),
                   std::lround((originY - target.y) * units));
    glRotateYi(int(-camera.yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
    glBindTexture(GL_TEXTURE_2D, 0);
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(57) | POLY_CULL_NONE);
    glColor(RGB15(31, 26, 2));
    glBegin(GL_TRIANGLES);
    glVertex3v16(-27, 21, 0); glVertex3v16(-13, 21, 0); glVertex3v16(2, 0, 0);
    glVertex3v16(27, 21, 0); glVertex3v16(13, 21, 0); glVertex3v16(-2, 0, 0);
    glEnd();
    glPopMatrix(1);
}

void drawWaterWake(const StreetPosition& p, float facing, float spread, unsigned frame, int originX, int originY) {
    constexpr float units = 4096.0f / 3200.0f;
    constexpr int arc[][2]{{-101, 14}, {-72, 85}, {0, 109}, {72, 85}, {101, 14}};
    const float pulse = spread + .12f * std::sin(frame * .12f);
    glPushMatrix();
    glTranslatef32(std::lround((p.x - originX) * units), std::lround((p.height + 3) * units),
                   std::lround((originY - p.y) * units));
    glRotateYi(int(-facing * DEGREES_IN_CIRCLE / (2 * kPi)));
    glBindTexture(GL_TEXTURE_2D, 0);
    glPolyFmt(POLY_ALPHA(12) | POLY_ID(47) | POLY_CULL_NONE);
    glColor(RGB15(24, 30, 29));
    const auto vertex = [&](unsigned i, float scale) {
        glVertex3v16(std::lround(arc[i][0] * scale), 0, std::lround(arc[i][1] * scale));
    };
    glBegin(GL_QUADS);
    for (unsigned i = 0; i < 4; ++i) {
        vertex(i, pulse);
        vertex(i + 1, pulse);
        vertex(i + 1, pulse * .90f);
        vertex(i, pulse * .90f);
    }
    glEnd();
    glPopMatrix(1);
}

struct Viewer {
    float yaw = .40f;
    float pitch = .13f;
    float distance = .83f;
    unsigned part = 0;
    unsigned selection = 0;

    void input(unsigned held, unsigned pressed, const Roster& roster) {
        if (pressed & KEY_START) {
            const unsigned selected = selection;
            *this = {};
            selection = selected;
        }
        if (pressed & KEY_L) selection = selection ? selection - 1 : roster.size();
        if (pressed & KEY_R) selection = selection == roster.size() ? 0 : selection + 1;
        if (pressed & KEY_Y) {
            const auto after = selection ? roster.entry(selection - 1).kind : Roster::Kind::Count;
            const auto kind = static_cast<Roster::Kind>((unsigned(after) + 1) % (unsigned(Roster::Kind::Count) + 1));
            selection = kind == Roster::Kind::Count ? 0 : 1 + roster.pick(kind, 0);
        }
        if (!selection && (pressed & KEY_X)) part = (part + 1) % 3;
        if (held & KEY_LEFT) yaw -= .045f;
        if (held & KEY_RIGHT) yaw += .045f;
        if (held & KEY_UP) pitch -= .035f;
        if (held & KEY_DOWN) pitch += .035f;
        if (held & KEY_A) distance -= .010f;
        if (held & KEY_B) distance += .010f;
        yaw = std::remainder(yaw, 2 * kPi);
        pitch = std::clamp(pitch, -1.25f, 1.25f);
        distance = std::clamp(distance, .43f, 1.38f);
    }

    unsigned draw(const Avatar& avatar, const Roster::Model* model, unsigned frame) const {
        glLoadIdentity();
        glTranslatef32(0, 0, floattof32(-distance));
        glRotateXi(int(pitch * DEGREES_IN_CIRCLE / (2 * kPi)));
        glRotateYi(int(yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
        if (!selection) return avatar.drawInspection(part);
        if (!model) return 0;
        const float zoom = 650 / std::max(75.0f, model->radius());
        glScalef(zoom, zoom, zoom);
        glColor(RGB15(31, 31, 31));
        glPolyFmt(POLY_ALPHA(31) | POLY_ID(52) | POLY_CULL_NONE);
        model->drawHere(false, frame / 6 % model->frames(), frame * .095f);
        return model->faces(false);
    }
};

struct FootAction {
    Motion motion = Motion::Idle;
    unsigned frame = 0;

    void input(unsigned held, unsigned pressed) {
        if (motion != Motion::Idle) return;
        constexpr unsigned jumpKeys = KEY_L | KEY_R;
        if ((held & jumpKeys) == jumpKeys && (pressed & jumpKeys)) motion = Motion::Jump;
        else if (pressed & KEY_A) motion = Motion::Punch;
    }

    float animate(Avatar& avatar, Motion locomotion, float moved) {
        if (motion == Motion::Idle) {
            avatar.update(moved > .01f ? locomotion : Motion::Idle, moved);
            return 0;
        }
        const unsigned duration = avatar.durationFrames(motion);
        const float progress = float(frame) / duration;
        const float lift = motion == Motion::Jump ? 288 * progress * (1 - progress) : 0;
        avatar.update(motion, moved, progress);
        if (++frame > duration) *this = {};
        return lift;
    }
};

void initVideo() {
    videoSetMode(MODE_0_3D);
    lcdMainOnTop();
    glInit();
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);
    vramSetBankE(VRAM_E_TEX_PALETTE);
    vramSetBankD(VRAM_D_TEXTURE_SLOT2);
    glEnable(GL_ANTIALIAS | GL_BLEND | GL_TEXTURE_2D);
    glClearPolyID(63);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);
}

void setViewMode(bool inspection) {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    if (inspection) {
        glClearColor(5, 8, 13, 31);
        gluPerspective(40, 4.0f / 3.0f, .05f, 2.5f);
    } else {
        glClearColor(20, 25, 29, 31);
        gluPerspective(57, 4.0f / 3.0f, .010f, 9.0f);
    }
    glMatrixMode(GL_MODELVIEW);
}

bool mountRom(int argc, char** argv) {
    if (argc > 0 && argv && argv[0] && argv[0][0]) return nitroFSInit(nullptr);
    auto* rom = nitroromGetSelf();
    return rom && nitroFSMount(rom);
}

}  // namespace

int main(int argc, char** argv) {
    consoleDemoInit();
    const bool twl = isDSiMode();
    if (twl) setCpuClock(true);
    initVideo();
    setViewMode(false);
    iprintf("\x1b[1;1H MIAMI STREET VIEW      %s", twl ? "TWL" : "NTR");
    iprintf("\x1b[5;1H Reading district from ROM...");
#ifdef CITY_VERIFY
    city_verify[1] = 1;
    city_verify[2] = twl;
#endif
    City city;
    static Roads roads;
    static Roster roster;
    static SpawnMap spawns;
    Hospital hospital;
    WeaponInventory weapons;
    WeaponProjectile projectile;
    static Avatar avatar;
    Traffic traffic;
    Boat boat;
    Helicopter helicopter;
    Motorcycle motorcycle;
    Pursuit pursuit;
    Alligator alligator;
    Metro metro;
    static Pickups pickups;
    static Checkpoints checkpoints;
    static DeliveryMission mission;
    static TouchHud hud;
    const bool mounted = mountRom(argc, argv);
    const bool cityReady = mounted && city.loadTextures(Traffic::kTextureBytes +
                                                        Boat::kTextureBytes + Helicopter::kTextureBytes +
                                                        Motorcycle::kTextureBytes + VehicleModel::kPoliceTextureBytes +
                                                        Pickups::kTextureBytes + Checkpoints::kTextureBytes +
                                                        Roster::kTextureBytes + WeaponProjectile::kTextureBytes) &&
                           city.load();
    const bool roadsReady = cityReady && roads.load();
    const bool rosterReady = roadsReady && roster.load() && metro.load();
    const bool hospitalReady = rosterReady && hospital.load(roster);
    const bool spawnReady = hospitalReady && spawns.load(roster);
    const bool weaponsReady = spawnReady && weapons.load(roster) && projectile.load();
    const bool avatarReady = weaponsReady && avatar.load();
    const bool trafficReady = avatarReady && traffic.load(roads, roster, spawns, pursuit);
    const bool boatReady = trafficReady && boat.load();
    const bool helicopterReady = boatReady && helicopter.load();
    const bool motorcycleReady = helicopterReady && motorcycle.load();
    const bool pursuitReady = motorcycleReady && pursuit.load(roads, roster, pickups);
    const bool pickupsReady = pursuitReady && pickups.load(spawns);
    const bool checkpointsReady = pickupsReady && checkpoints.load();
    const bool missionReady = checkpointsReady && mission.load();
    const bool hudReady = missionReady && hud.load();
    if (trafficReady) traffic.reset(city);
    if (checkpointsReady) checkpoints.reset(city.player());
#ifdef CITY_VERIFY
    city_verify[1] = hudReady ? 3 : (!mounted ? 10 : !cityReady ? 11 : !roadsReady ? 21 : !rosterReady ? 23 :
                                       !hospitalReady ? 26 : !spawnReady ? 24 : !weaponsReady ? 25 : !avatarReady ? 12 :
                                       !trafficReady ? 13 : !boatReady ? 14 : !helicopterReady ? 15 :
                                       !motorcycleReady ? 16 : !pursuitReady ? 17 : !pickupsReady ? 19 :
                                       !checkpointsReady ? 20 : !missionReady ? 22 : 18);
    city_verify[3] = city.sourceTriangles();
    city_verify[4] = city.textureCount();
    city_verify[10] = avatar.triangleCount();

    city_verify[12] = city.sectorColumns() * city.sectorRows();
    city_verify[13] = city.readCount(0);
    city_verify[14] = city.readCount(1);
#endif
    if (!hudReady) {
        iprintf("\x1b[5;1H %-30s", !mounted ? "NitroFS mount failed." :
                !cityReady ? "Could not load the district." :
                !roadsReady ? "Could not load street lanes." :
                !rosterReady ? "Could not load catalog or rails." :
                !hospitalReady ? "Could not load Downtown hospital." :
                !spawnReady ? "Could not load map placements." :
                !weaponsReady ? "Could not load the weapons." :
                !avatarReady ? "Could not load the character." :
                !trafficReady ? "Could not load street traffic." :
                !boatReady ? "Could not load the speedboat." :
                !helicopterReady ? "Could not load the helicopter." :
                !motorcycleReady ? "Could not load the motorcycle." :
                !pursuitReady ? "Could not load police units." :
                !pickupsReady ? "Could not load the medkit." :
                !checkpointsReady ? "Could not load the checkpoint." :
                !missionReady ? "Could not load the mission." : "Could not load HUD assets.");
        while (pmMainLoop()) swiWaitForVBlank();
        return 1;
    }

    Viewer viewer;
    char catalogName[32]{};
    const char* catalogHint = "";
    FootAction action;
    StreetPosition climbStart;
    unsigned recoil = 0, fireWait = 0;
    unsigned messageUntil = 0;
    char message[40]{};
    Respawn respawn = Respawn::Idle;
    ArrivalCause arrivalCause = ArrivalCause::Death;
    bool missionTimedOut = false;
    unsigned respawnDelay = 0;
    HudState display;
    display.pursuit = &pursuit;
    display.hospital = &hospital.arrival();
    display.twl = twl;
    char status[16] = "ON FOOT";
    display.status = status;
    bool& inspection = display.inspection;
    float facing = city.player().yaw;
    float footFocus = 112;
    unsigned frame = 0;
#ifdef SWAT_VERIFY
    unsigned swatTrial = 0, swatNext = 0, swatAimAt = 0, swatKilledAt = 0, swatRounds = 0;
    unsigned swatTarget = Pursuit::kMaxLevel;
    Weapon swatWeapon = Weapon::Shotgun;
#endif
#ifdef ROADBLOCK_VERIFY
    Roads::Id firstBlockApproach = Roads::kNone;
    unsigned startCrossings = 0;
#endif
#ifdef GUARDS_VERIFY
    unsigned guardTarget = Pursuit::kAirTeamStart, guardAimAt = 0, guardDropAt = 0, guardAmmo = 0;
    StreetPosition firstGuardPosition;
#endif
#ifdef AIRDROP_VERIFY
    std::array<float, Pursuit::kAirTeamSize> previousDescentHeight{};
    unsigned airTeamLandedAt = 0;
#endif
#ifdef HELI_CRASH_VERIFY
    unsigned sawAircraft = 0, firstImpact = 0;
    float previousCrashHeight = 0;
#endif
    const unsigned restoredCheckpoint = mission.restoreProgress();
#ifdef CAMPAIGN_VERIFY
    city_verify[364] = restoredCheckpoint;
    city_verify[365] = static_cast<unsigned>(mission.progress());
    city_verify[366] = mission.saveAvailable();
#endif
#ifdef SPAWNS_VERIFY
    city_verify[336] = spawns.pickups().size();
    city_verify[337] = spawns.points().size();
    city_verify[338] = spawns.zones().size();
    city_verify[339] = roster.size();
    const auto authoredVehicle = [&](const StreetPosition& pos) {
        return std::any_of(spawns.points().begin(), spawns.points().end(), [&](const auto& point) {
            const auto source = point.position();
            return source.x == pos.x && source.y == pos.y && source.yaw == pos.yaw;
        });
    };
    const auto authoredSwamp = [&](const StreetPosition& pos) {
        return std::any_of(spawns.zones().begin(), spawns.zones().end(), [&](const auto& zone) {
            return zone.category == SpawnMap::District::Alligator && zone.contains(pos);
        });
    };
    const auto swimmerStart = [&](float x, float y, float height) {
        city.testStart(x, y, height, -kPi / 2);
        auto p = city.player();
        if (!city.placeOnWater(p, 52)) return false;
        city.setWaterPlayer(p, true);
        facing = p.yaw;
        return true;
    };
#endif
#ifdef ROSTER_VERIFY
    const auto findModel = [&](const char* name) {
        for (unsigned i = 0; i < roster.size(); ++i) if (!std::strcmp(roster.entry(i).name, name)) return Roster::Id(i);
        return Roster::kNone;
    };
    const auto testingCar = findModel("car_ambulance");
    const auto testingBike = findModel("bike_harley");
    const auto testingHeli = findModel("heli_police");
    const auto testingBoat = findModel("boat_seadoo");
    const auto testingGator = findModel("char_alligator");
    StreetPosition catalogCarStart{};
    city_verify[310] = roster.size();
#endif
#ifdef MISSION_VERIFY
    using MissionStage = DeliveryMission::Stage;
    const auto bootMission = mission.progress();
    unsigned pickupWaypoint = 0, dropoffWaypoint = 0;
    constexpr StreetPosition pickupRoute[]{{3500, -2020}, {3680, -1840}, {5320, -2670}};
    constexpr StreetPosition dropoffRoute[]{{5610, -2200}, {6800, -2220}, {7400, -2530}, {9000, -2560}, {10200, -2750}};
    city_verify[280] = static_cast<unsigned>(bootMission);
    city_verify[281] = restoredCheckpoint;
    city_verify[282] = mission.saveAvailable();
#endif
    if (restoredCheckpoint != 1) {
        checkpoints.select(restoredCheckpoint);
        city.setWaterPlayer(checkpoints.current(), false);
        arrivalCause = ArrivalCause::Restore;
        respawn = Respawn::Loading;
    }
#ifdef LANES_VERIFY
    constexpr Roads::Id testRoute[]{1926, 1992, 1994, 1996, 2041, 2044, 2079, 2081, 2143, 2146, 2198, 2203, 2205};
    constexpr Roads::Id testWest = 1994, testSouth = 2045, testExit = 1996;
#ifdef JUNCTION_VERIFY
    constexpr unsigned junctionTestFrame = 1;
#else
    constexpr unsigned junctionTestFrame = 1550;
#endif
    unsigned testRouteStep = 0;
    float testAlong = 1390;
    int lastCruiserCell = -1;
    unsigned testSpawnCount = 0, initialCrossings = 0;
    unsigned initialWaits = 0;
#endif
#ifdef FLEET_VERIFY
#ifdef FLEET_STREAM_VERIFY
    constexpr Roads::Id fleetRoute[]{2044, 2079, 2081, 2143, 2146, 2198, 2203, 2205};
    constexpr unsigned fleetMove = 175, fleetReset = 411;
    float fleetAlong = 1380;
#else
    constexpr Roads::Id fleetRoute[]{1926, 1992, 1994, 1996, 2041, 2044, 2079, 2081, 2143, 2146, 2198, 2203, 2205};
    constexpr unsigned fleetMove = 700, fleetReset = 1431;
    float fleetAlong = 1390;
#endif
    unsigned fleetRouteStep = 0, fleetStartCrossings = 0, initialAirDispatches = 0;
    StreetPosition previousAir;
#endif
    const auto updateMissionHud = [&] {
        display.checkpoint = &checkpoints.current();
        display.checkpointNumber = checkpoints.number();
        display.objective = mission.marker(checkpoints);
        display.missionSeconds = mission.secondsLeft();
        display.missionSaveAvailable = mission.saveAvailable();
    };
    updateMissionHud();
    display.prompt = respawn == Respawn::Loading ? "LOADING SAVED CHECKPOINT" : mission.hint();
    const auto safeArrival = [&](const StreetPosition& destination, StreetPosition& safe) {
        constexpr float offsets[][2]{{0, 0}, {-190, 0}, {190, 0}, {0, 230}, {0, -230},
                                      {-200, 240}, {200, 240}, {-200, -240}, {200, -240}};
        for (const auto& offset : offsets) {
            auto candidate = streetOffset(destination, offset[0], offset[1]);
            if (!city.placeOnFoot(candidate) || traffic.blocksOnFoot(candidate) ||
                motorcycle.blocksWalker(candidate) || helicopter.blocksWalker(candidate)) continue;
            safe = candidate;
            return true;
        }
        return false;
    };
    hud.draw(city, display);
    while (pmMainLoop()) {
        scanKeys();
        unsigned held = keysHeld(), pressed = keysDown();
        touchPosition touch{};
        if (pressed & KEY_TOUCH) touchRead(&touch);
#ifdef CITY_VERIFY
#if defined(HUD_VERIFY)
#if defined(CAMPAIGN_VERIFY)
        const auto moveToCheckpoint = [&](unsigned cp) {
            const auto point = checkpoints.position(cp);
            if (!city.testStart(point.x, point.y, point.height, point.yaw)) return false;
            facing = city.player().yaw;
            traffic.clearTarget();
            return true;
        };
        if (frame == 3) city_verify[368] = moveToCheckpoint(2);
        if (frame == 40) city_verify[369] = moveToCheckpoint(3);
        if (frame == 80) city_verify[370] = moveToCheckpoint(4);
        if (frame == 125) city_verify[371] = moveToCheckpoint(2);
        if (frame == 130 && mission.active()) mission.expireForTest();
        if (frame == 205) city_verify[372] = moveToCheckpoint(4);
        if (frame == 240) city_verify[373] = moveToCheckpoint(3);
        if (frame == 280) city_verify[374] = moveToCheckpoint(4);
        if (frame == 295) pursuit.report(city.player());
        if (frame == 310) pursuit.reset();
        if (frame == 350) city_verify[375] = moveToCheckpoint(2);
#elif defined(HELI_CRASH_VERIFY)
        if (frame == 1) {
            const auto p = roads.point(2002, 785);
            city_verify[336] = city.testStart(p.x, p.y, p.height, p.yaw);
            facing = city.player().yaw;
            traffic.reset(city);
            for (unsigned i = 0; i < 4; ++i) pursuit.report(city.player());
        }
#ifdef ROCKET_CRASH_VERIFY
        if (frame == 3) {
            for (unsigned i = 0; i < roster.size(); ++i) {
                if (!std::strcmp(roster.entry(i).name, "gun_rpg")) {
                    city_verify[358] = weapons.pickup(i, 1).weapon == Weapon::RPG;
                    break;
                }
            }
        }
#else
        if (frame == 3) {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        }
#endif
        if (frame == 119) pursuit.report(city.player());
        if (frame && frame % 28 == 0) display.health = HudState::kFullHealth;
        if (const auto* hull = pursuit.airTarget(); hull && !firstImpact) {
            auto p = city.player();
            p.yaw = std::atan2(hull->x - p.x, hull->y - p.y);
            const auto* lock = traffic.target(city.player());
            if (!lock || lock == hull) {
                city.setPlayer(p);
                facing = p.yaw;
            }
            auto eye = p;
            eye.height += 115;
            if (!sawAircraft && streetDistanceSquared(p, *hull) < 3400.0f * 3400.0f &&
                !city.projectileBlocked(eye, *hull)) sawAircraft = frame;
            if (sawAircraft && (frame == sawAircraft || frame == sawAircraft + 4 || frame == sawAircraft + 8)) {
                pressed |= KEY_Y;
            }
            if (sawAircraft && frame >= sawAircraft + 12 && lock != hull && frame % 12 == 0) pressed |= KEY_Y;
            if (sawAircraft && frame >= sawAircraft + 12 && lock == hull && weapons.rounds() &&
                !city.projectileBlocked(eye, *hull)) {
                const float dz = eye.height - hull->height;
                const float range = weaponSpec(weapons.equipped()).range;
                if (streetDistanceSquared(eye, *hull) + dz * dz < range * range) {
#ifdef ROCKET_CRASH_VERIFY
                    if (pursuit.deployment()) {
                        city_verify[356] = 1;
                        pressed |= KEY_A;
                    }
#else
                    if (frame % 11 == 0) pressed |= KEY_A;
#endif
                }
            }
        }
        if (!firstImpact && pursuit.aircraftImpacts) firstImpact = frame;
#ifdef VEHICLE_CHAIN_VERIFY
        if (firstImpact && frame == firstImpact + 410) pressed |= KEY_START;
#else
        if (firstImpact && frame == firstImpact + 105) pressed |= KEY_START;
#endif
#elif defined(AIRDROP_VERIFY)
        if (frame == 1 || (frame == 380 && !pursuit.descents)) {
            const auto p = frame == 1 ? roads.point(2002, 785) : roads.point(1996, 840);
            city_verify[frame == 1 ? 336 : 355] = city.testStart(p.x, p.y, p.height, p.yaw);
            facing = city.player().yaw;
            traffic.reset(city);
            if (frame == 1) for (unsigned i = 0; i < 4; ++i) pursuit.report(city.player());
        }
        if (frame == 119) pursuit.report(city.player());
        if (frame && frame < 800 && frame % 30 == 0) display.health = HudState::kFullHealth;
        if (!airTeamLandedAt && pursuit.landings == Pursuit::kAirTeamSize) airTeamLandedAt = frame;
        if (airTeamLandedAt && frame == airTeamLandedAt + 32) {
            const auto* officer = pursuit.officer(Pursuit::kAirTeamStart);
            if (officer) {
                const auto player = city.player();
                auto p = *officer;
                p.yaw = std::atan2(player.x - p.x, player.y - p.y);
                for (const float offset : {0.0f, -.4f, .4f, -.8f, .8f}) {
                    auto dir = p;
                    dir.yaw += offset;
                    auto next = streetOffset(dir, 0, 1820);
                    if (!city.placeOnFoot(next) || traffic.blocksOnFoot(next) || !city.clearSight(next, p)) continue;
                    next.yaw = std::atan2(p.x - next.x, p.y - next.y);
                    city.setPlayer(next);
                    facing = next.yaw;
                    city_verify[352] = 1;
                    break;
                }
            }
        }
        if (frame == 800) pressed |= KEY_START;
#elif defined(GUARDS_VERIFY)
        const auto stageAt = [&](const StreetPosition& point) {
            const bool ready = city.testStart(point.x, point.y, point.height, point.yaw);
            traffic.clearTarget();
            facing = city.player().yaw;
            return ready;
        };
        const auto stageNearPost = [&](unsigned index, float distance) {
            const auto* post = pursuit.roadblock(index);
            if (!post) return false;
            const auto lane = pursuit.testRoadblocks().approach(index);
            return stageAt(roads.point(lane, roads.along(lane, *post) - distance));
        };
        if (frame == 1) {
            city_verify[336] = stageAt(roads.point(2002, 785));
            traffic.reset(city);
            for (unsigned i = 0; i < 3; ++i) pursuit.report(city.player());
        }
        if (frame == 3 && weapons.equipped() == Weapon::Fists) {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        }
        if (frame == 115 || frame == 315) pursuit.report(city.player());
        if (frame == 152) city_verify[338] = stageNearPost(0, 1780);
        if (frame == 199) {
            if (const auto* guard = pursuit.officer(Pursuit::kMaxLevel)) firstGuardPosition = *guard;
            city_verify[340] = stageNearPost(0, 720);
        }
        if (frame == 310) city_verify[344] = stageAt(roads.point(2002, 785));
        if (frame == 410) city_verify[345] = stageNearPost(1, 770);
        if (frame && frame < 690 && frame % 34 == 0) display.health = HudState::kFullHealth;
        if (frame >= 518 && frame < 640 && !guardAimAt) {
            for (unsigned i = Pursuit::kMaxLevel + Roadblocks::kCarsPer; i < Pursuit::kAirTeamStart && !guardAimAt; ++i) {
                const auto* guard = pursuit.officer(i);
                if (!guard || pursuit.testGuardWeapon(i) != Weapon::Shotgun) continue;
                for (auto point : {streetOffset(*guard, 0, 175), streetOffset(*guard, -185, 0),
                                   streetOffset(*guard, 185, 0), streetOffset(*guard, 0, -185)}) {
                    if (!city.placeOnFoot(point) || traffic.blocksOnFoot(point) || !city.clearSight(point, *guard)) continue;
                    point.yaw = std::atan2(guard->x - point.x, guard->y - point.y);
                    city.setPlayer(point);
                    facing = point.yaw;
                    traffic.clearTarget();
                    pressed |= KEY_Y;
                    guardTarget = i;
                    guardAimAt = frame;
                    break;
                }
            }
        }
        if (guardAimAt && !guardDropAt && frame >= guardAimAt + 2 && (frame - guardAimAt - 2) % 12 == 0 &&
            pursuit.officer(guardTarget) && traffic.target(city.player()) == pursuit.officer(guardTarget)) {
            guardAmmo = pursuit.testGuardRounds(guardTarget);
            pressed |= KEY_A;
        }
        if (guardDropAt && frame == guardDropAt + 15) {
            if (const auto* drop = pickups.testDropPosition()) city.setPlayer(*drop);
        }
        if (frame == 690) pressed |= KEY_START;
#elif defined(ROADBLOCK_VERIFY)
        if (frame == 1) {
            const auto start = roads.point(2002, 785);
            city_verify[336] = city.testStart(start.x, start.y, start.height, start.yaw);
            city_verify[337] = pursuit.testRoadblocks().siteCount();
            traffic.reset(city);
            facing = city.player().yaw;
            for (unsigned i = 0; i < 3; ++i) pursuit.report(city.player());
        }
        if (frame == 115 || frame == 235) pursuit.report(city.player());
        if (frame && frame < 470 && frame % 30 == 0) display.health = HudState::kFullHealth;
        if (frame == 315 && pursuit.roadblock(0)) {
            const auto lane = pursuit.testRoadblocks().approach(0);
            const auto& gate = *pursuit.roadblock(0);
            const auto approach = roads.point(lane, roads.along(lane, gate) - 730);
            city_verify[350] = city.testStart(approach.x, approach.y, approach.height, approach.yaw);
            facing = city.player().yaw;
        }
        if (frame == 375 && pursuit.roadblock(0)) {
            const auto lane = pursuit.testRoadblocks().approach(0);
            const auto& gate = *pursuit.roadblock(0);
            const float along = roads.along(lane, gate);
            const unsigned sector = city.testSector(city.player());
            for (float distance : {1500, 2500, 3500, 4500, 5500, -2000, -4000}) {
                auto next = roads.point(lane, along + distance);
                if (city.testSector(next) == sector || !city.placeOnFoot(next)) continue;
                firstBlockApproach = lane;
                startCrossings = city.crossingCount();
                city.setPlayer(next);
                facing = next.yaw;
                city_verify[359] = 1;
                break;
            }
        }
        if (frame == 470) pressed |= KEY_START;
#elif defined(SWAT_VERIFY)
        const auto tapWeapon = [&] {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        };
        const auto atStreet = [&] {
            const auto start = roads.point(1996, 840);
            const bool ready = city.testStart(start.x, start.y, start.height, start.yaw);
            traffic.reset(city);
            facing = city.player().yaw;
            return ready;
        };
        if (frame == 1) city_verify[336] = atStreet();
        if (frame == 3) tapWeapon();
        if (frame == 8) pressed |= KEY_A;
        if (frame == 11 && !pursuit.level()) pursuit.report(city.player());
        if (!swatTrial && (pursuit.shotsByWeapon[unsigned(Weapon::Pistol)] || frame == 200)) {
            city_verify[337] = pursuit.officer(0) && pursuit.testOfficerWeapon(0) == Weapon::Pistol &&
                               pursuit.shotsByWeapon[unsigned(Weapon::Pistol)];
            while (pursuit.level() < 4) pursuit.report(city.player());
            city_verify[338] = pursuit.officer(0) && pursuit.testOfficerWeapon(0) == Weapon::Pistol;
            for (float along : {1330.0f, 350.0f, 1700.0f}) {
                if (pursuit.testDispatch(city, traffic, 3, 1996, along)) {
                    city_verify[359] = 1;
                    break;
                }
            }
            swatTrial = 1;
        }
        if (swatNext && frame == swatNext) {
            pursuit.reset();
            city_verify[353] = atStreet();
            display.health = HudState::kFullHealth;
            while (pursuit.level() < 5) pursuit.report(city.player());
            city_verify[360] = pursuit.testDispatch(city, traffic, 0, 1996, 1390);
            city_verify[361] = pursuit.testDispatch(city, traffic, 1, 1996, 310);
            swatTrial = 2;
            swatWeapon = Weapon::Uzi;
            swatTarget = Pursuit::kMaxLevel;
            swatAimAt = swatKilledAt = 0;
        }
        if (swatNext && (frame == swatNext + 1 || frame == swatNext + 2)) tapWeapon();
        if (swatTrial && swatTrial <= 2 && display.health < 45) display.health = HudState::kFullHealth;
        if (swatTrial && swatTrial <= 2 && !swatAimAt) {
            for (unsigned i = 0; i < pursuit.level(); ++i) {
                const auto* officer = pursuit.officer(i);
                if (!officer || pursuit.testOfficerWeapon(i) != swatWeapon) continue;
                auto p = city.player();
                p.yaw = std::atan2(officer->x - p.x, officer->y - p.y);
                city.setPlayer(p);
                facing = p.yaw;
                break;
            }
        }
        if (swatTrial && swatTrial <= 2 && !swatKilledAt && !swatAimAt && weapons.equipped() == Weapon::Pistol &&
            pursuit.shotsByWeapon[unsigned(swatWeapon)]) {
            for (unsigned i = 0; i < pursuit.level() && !swatAimAt; ++i) {
                const auto* officer = pursuit.officer(i);
                if (!officer || pursuit.testOfficerWeapon(i) != swatWeapon ||
                    pursuit.testOfficerRounds(i) == 2 * weaponSpec(swatWeapon).capacity) continue;
                for (auto p : {streetOffset(*officer, 0, 224), streetOffset(*officer, -224, 0),
                               streetOffset(*officer, 224, 0), streetOffset(*officer, 0, -224)}) {
                    if (!city.placeOnFoot(p) || traffic.blocksOnFoot(p) || !city.clearSight(p, *officer)) continue;
                    p.yaw = std::atan2(officer->x - p.x, officer->y - p.y);
                    traffic.clearTarget();
                    city.setPlayer(p);
                    facing = p.yaw;
                    swatTarget = i;
                    swatAimAt = frame;
                    if (swatTrial == 1) city_verify[339] = pursuit.level();
                    pressed |= KEY_Y;
                    break;
                }
            }
        }
        if (swatAimAt && !swatKilledAt) {
            const unsigned elapsed = frame - swatAimAt;
            if (elapsed >= 2 && (elapsed - 2) % 12 == 0) {
                if (const auto* officer = pursuit.officer(swatTarget)) {
                    if (traffic.target(city.player()) != officer) traffic.clearTarget();
                    auto p = city.player();
                    p.yaw = std::atan2(officer->x - p.x, officer->y - p.y);
                    city.setPlayer(p);
                    facing = p.yaw;
                    swatRounds = pursuit.testOfficerRounds(swatTarget);
                    pressed |= KEY_A;
                }
            }
        }
        if (swatKilledAt && frame >= swatKilledAt + 36) {
            if (const auto* drop = pickups.testDropPosition()) {
                auto p = city.player();
                const unsigned elapsed = frame - swatKilledAt;
                if (swatTrial == 2 && (elapsed == 36 || elapsed == 105) &&
                    streetDistanceSquared(p, *drop) >= 112 * 112) {
                    // Approach from the clear side if a parked vehicle blocks the original route.
                    for (unsigned side = 0; side < 8; ++side) {
                        auto direction = *drop;
                        direction.yaw = side * (kPi / 4);
                        auto near = streetOffset(direction, 0, 80);
                        auto far = streetOffset(direction, 0, elapsed == 36 ? 145 : 98);
                        if (!city.placeOnFoot(near) || traffic.blocksOnFoot(near) ||
                            !city.placeOnFoot(far) || traffic.blocksOnFoot(far) ||
                            !city.clearSight(far, *drop)) continue;
                        p = far;
                        break;
                    }
                }
                p.yaw = std::atan2(drop->x - p.x, drop->y - p.y);
                city.setPlayer(p);
                facing = p.yaw;
                traffic.clearTarget();
                held |= KEY_UP | KEY_B;
                if (swatTrial == 2) {
                    const int distance = std::lround(std::sqrt(streetDistanceSquared(p, *drop)));
                    if (!city_verify[362] || distance < city_verify[362]) city_verify[362] = distance;
                    city_verify[363] = city.collisionReady(*drop);
                    city_verify[364] = std::lround(std::abs(p.height - drop->height));
                }
            }
        }
#elif defined(LOOT_VERIFY)
        const auto tap = [&](unsigned x, unsigned y) {
            pressed |= KEY_TOUCH;
            touch.px = x;
            touch.py = y;
        };
        if (frame == 1) {
            auto probe = weapons;
            probe.next();
            const auto asset = probe.model();
            const auto first = probe.pickup(asset, 95);
            const auto partial = probe.pickup(asset, 24);
            const auto full = probe.pickup(asset, 1);
            const auto empty = probe.pickup(asset, 0);
            city_verify[355] = first.rounds == 95 && partial.rounds == 4 && full.weapon == Weapon::Fists &&
                               empty.weapon == Weapon::Pistol && !empty.rounds && probe.reserve() == 99;
            const auto start = roads.point(1996, 840);
            city_verify[352] = city.testStart(start.x, start.y, start.height, start.yaw);
            traffic.reset(city);
            facing = city.player().yaw;
        }
        if (frame == 3) tap(200, 120);
        if (frame == 8) pressed |= KEY_A;
        if (frame == 11 && !pursuit.level()) pursuit.report(city.player());
        if (pursuit.shots && !city_verify[353]) {
            if (const auto* cop = pursuit.officer(0)) {
                for (auto p : {streetOffset(*cop, 0, 224), streetOffset(*cop, -224, 0),
                               streetOffset(*cop, 224, 0), streetOffset(*cop, 0, -224)}) {
                    if (!city.placeOnFoot(p) || traffic.blocksOnFoot(p) || !city.clearSight(p, *cop)) continue;
                    p.yaw = std::atan2(cop->x - p.x, cop->y - p.y);
                    traffic.clearTarget();
                    city.setPlayer(p);
                    facing = p.yaw;
                    city_verify[353] = frame;
                    pressed |= KEY_Y;
                    break;
                }
            }
        }
        if (city_verify[353] && !pursuit.officerKills) {
            const unsigned elapsed = frame - city_verify[353];
            if (elapsed >= 2 && (elapsed - 2) % 12 == 0) {
                if (const auto* cop = pursuit.officer(0)) {
                    if (traffic.target(city.player()) != cop) traffic.clearTarget();
                    auto p = city.player();
                    p.yaw = std::atan2(cop->x - p.x, cop->y - p.y);
                    city.setPlayer(p);
                    facing = p.yaw;
                    pressed |= KEY_A;
                }
            }
        }
        if (city_verify[339] && frame >= unsigned(city_verify[339]) + 40 && !city_verify[343]) {
            if (const auto* drop = pickups.testDropPosition()) {
                auto p = city.player();
                p.yaw = std::atan2(drop->x - p.x, drop->y - p.y);
                city.setPlayer(p);
                facing = p.yaw;
                traffic.clearTarget();
                held |= KEY_UP;
            }
        }
        if (city_verify[343] && frame == unsigned(city_verify[343]) + 55) tap(227, 148);
#elif defined(COP_VERIFY)
        if (frame == 1) {
            const auto start = roads.point(1996, 840);
            city_verify[356] = city.testStart(start.x, start.y, start.height, start.yaw);
            traffic.reset(city);
            facing = city.player().yaw;
        }
        if (frame == 3) {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        }
        if (frame == 5) pressed |= KEY_Y;
        if (frame == 8) pressed |= KEY_A;
        if (frame == 10) display.health = 35;
        if (frame == 11 && !pursuit.level()) pursuit.report(city.player());
        if (frame > 20 && !city_verify[341]) {
            if (const auto* cop = pursuit.officer(0)) {
                auto p = city.player();
                p.yaw = std::atan2(cop->x - p.x, cop->y - p.y);
                traffic.clearTarget();
                city.setPlayer(p);
                facing = p.yaw;
            }
        }
#elif defined(FLEET_VERIFY)
#ifdef FLEET_STREAM_VERIFY
        if (frame == 1) {
            const auto start = roads.point(fleetRoute[0], fleetAlong);
            city_verify[348] = city.testStart(start.x, start.y, start.height, start.yaw);
            traffic.reset(city);
            for (unsigned i = 0; i < Pursuit::kMaxLevel; ++i) pursuit.report(city.player());
        }
#else
        if (frame == 3) {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        }
        if (frame == 5) pressed |= KEY_Y;
        if (frame == 8) pressed |= KEY_A;
        if (frame == 136 || frame == 264 || frame == 392 || frame == 520) pursuit.report(city.player());
        if (frame == fleetMove) {
            const auto start = roads.point(fleetRoute[0], fleetAlong);
            city_verify[348] = city.testStart(start.x, start.y, start.height, start.yaw);
            traffic.clearTarget();
        }
#endif
        if (frame == fleetMove) {
            fleetStartCrossings = city.crossingCount();
            initialAirDispatches = pursuit.airDispatches;
        }
        if (frame > fleetMove && frame < fleetReset && city_verify[348]) {
            auto id = fleetRoute[fleetRouteStep];
            const float next = fleetAlong + 14;
            if (next >= roads.lane(id).length - 30 && fleetRouteStep + 1 < std::size(fleetRoute)) {
                id = fleetRoute[fleetRouteStep + 1];
                auto point = roads.point(id, 25);
                if (city.placeOnFoot(point)) {
                    city.setPlayer(point);
                    ++fleetRouteStep;
                    fleetAlong = 25;
                }
            } else {
                auto point = roads.point(id, std::min(next, roads.lane(id).length - 30));
                if (city.placeOnFoot(point)) {
                    city.setPlayer(point);
                    fleetAlong = next;
                }
            }
        }
        if (frame == fleetReset) pressed |= KEY_START;
#elif defined(WANTED_CAP_VERIFY)
        if (frame == 3) {
            pressed |= KEY_TOUCH;
            touch.px = 200;
            touch.py = 120;
        }
        if (frame == 5) pressed |= KEY_Y;
        if (frame >= 8 && frame <= 80 && (frame - 8) % 12 == 0) pressed |= KEY_A;
        if (frame >= 96 && frame < 245) held |= KEY_UP | KEY_B;
        if (frame == 280) pressed |= KEY_START;
#elif defined(WEAPONS_VERIFY)
        const auto tap = [&](unsigned x, unsigned y) {
            pressed |= KEY_TOUCH;
            touch.px = x;
            touch.py = y;
        };
        if (frame == 4 || frame == 58 || frame == 61 || frame == 65 || frame == 547 || frame == 548) tap(200, 120);
        if (frame == 67 || frame == 489) tap(227, 148);
        if (frame == 59) pressed |= KEY_Y;
        if (frame == 5 || frame == 43 || frame == 134 || frame == 178 || frame == 224 ||
            frame == 268 || frame == 312 || frame == 370 || frame == 448 || frame == 560) pressed |= KEY_A;
        if (frame == 558) pressed |= KEY_Y;
        if (frame >= 43 && frame <= 55) held |= KEY_A;
        const auto atPickup = [&](float x, float y, float z) {
            city.testStart(x, y, z, 0);
            facing = 0;
        };
        switch (frame) {
            case 13: atPickup(84384, 2914, -144); break;
            case 30: atPickup(-2473, -42080, 0); break;
            case 128: atPickup(78140, -6487, 384); break;
            case 172: atPickup(20403, 87143, 19); break;
            case 218: atPickup(38165, 72897, 739); break;
            case 262: atPickup(131706, 69124, 403); break;
            case 306: atPickup(39404, 37365, 1); break;
            case 364: atPickup(7308, -13657, 0); break;
            case 442: atPickup(25497, -11059, 409); break;
            case 556:
                city.reset();
                traffic.reset(city);
                facing = city.player().yaw;
                break;
            case 570:
                city.testStart(-11080, 150, 0, -kPi / 2);
                facing = city.player().yaw;
                break;
        }
        if (frame >= 571 && frame < 930) held |= KEY_UP | KEY_B;
#elif defined(SPAWNS_VERIFY)
        if (frame == 50) {
            city_verify[340] = traffic.testOriginalParking();
            city_verify[341] = city.testStart(7380, 1452, 0, kPi);
            facing = kPi;
            display.health = 35;
        }
        if (frame == 65) city_verify[342] = city.testStart(7380, 1332, 0, kPi);
        if (frame == 100) {
            city_verify[344] = city.testStart(-2473, -41945, 0, kPi);
            facing = kPi;
        }
        if (frame == 115) city_verify[345] = city.testStart(-2473, -42080, 0, kPi);
        if (frame == 150) {
            city_verify[347] = city.testStart(-1878, -5560, 0, kPi);
            facing = kPi;
            motorcycle.reset();
            traffic.reset(city);
        }
        if (frame == 215) {
            city_verify[349] = city.testStart(6029, -21482, 633, kPi);
            facing = kPi;
            helicopter.reset();
        }
        if (frame == 220) {
            auto observer = StreetPosition{6029, -22412, 633, 0};
            city.setWaterPlayer(observer, false);
            facing = 0;
        }
        if (frame == 290) {
            city_verify[351] = swimmerStart(94175, -3412, -252);
            boat.reset();
            alligator.reset();
        }
        if (frame == 384) {
            city_verify[353] = swimmerStart(-17857, -25778, 33);
            boat.reset();
            alligator.reset();
        }
        if (frame >= 385 && frame < 500 && alligator.position() && !city_verify[354]) {
            const auto& gator = *alligator.position();
            city_verify[354] = authoredSwamp(gator) && authoredSwamp(city.player());
            city_verify[355] = std::lround(gator.height);
            auto p = city.player();
            p.yaw = std::atan2(gator.x - p.x, gator.y - p.y);
            city.setWaterPlayer(p, true);
            facing = p.yaw;
        }
        if (frame >= 485 && frame < 870) held |= KEY_UP | KEY_B;
#elif defined(ROSTER_VERIFY)
        const auto show = [&](Roster::Id id) {
            if (id == Roster::kNone) return;
            viewer.selection = unsigned(id) + 1;
            pressed |= KEY_X;
            if (!inspection) pressed |= KEY_SELECT;
        };
        const auto approach = [&](const StreetPosition& vehicle, bool water, float side) {
            auto p = streetOffset(vehicle, side, 0);
            if (water ? city.placeOnWater(p, 25) : city.placeOnFoot(p)) {
                city.setWaterPlayer(p, water);
                pressed |= KEY_X;
            }
        };
        if (frame == 0 || frame == roster.size() + 1) pressed |= KEY_SELECT;
        if (frame >= 1 && frame <= roster.size()) pressed |= KEY_R;
        if (frame == 180) show(testingCar);
        if (frame == 185) {
            if (const auto* car = traffic.testPlacedCar(testingCar)) {
                city_verify[318] = 1;
                catalogCarStart = *car;
                approach(*car, false, -145);
            }
        }
        if (frame >= 188 && frame < 220) held |= KEY_UP;
        if (frame == 226 || frame == 290 || frame == 368 || frame == 453 || frame == 710) {
            pressed |= KEY_START;
            if (inspection) pressed |= KEY_SELECT;
        }
        if (frame == 231) show(testingBike);
        if (frame == 234 && motorcycle.variant() == testingBike) approach(motorcycle.testPosition(), false, 102);
        if (frame >= 237 && frame < 271) held |= KEY_UP;
        if (frame == 303) show(testingHeli);
        if (frame == 307 && helicopter.variant() == testingHeli) approach(helicopter.testPosition(), false, 142);
        if (frame >= 310 && frame < 352) held |= KEY_B;
        if (frame == 375 || frame == 458) {
            city.testStart(-11080, 150, 0, -kPi / 2);
            StreetPosition sea{-12250, 150, 0, -kPi / 2};
            if (city.placeOnWater(sea, 52)) city.setWaterPlayer(sea, true);
            show(frame == 375 ? testingBoat : testingGator);
        }
        if (frame == 381 && boat.variant() == testingBoat) approach(boat.testPosition(), true, -195);
        if (frame >= 385 && frame < 437) held |= KEY_UP;
        if (frame == 710 && city_verify[328] == 0) city_verify[328] = display.health;
        if (frame == 724) {
            const auto& train = metro.position();
            for (float shift : {750.0f, -750.0f, 1250.0f, -1250.0f}) {
                auto p = streetOffset(train, shift, -600);
                p.yaw = std::atan2(train.x - p.x, train.y - p.y);
                if (city.testStart(p.x, p.y, 0, p.yaw)) break;
            }
        }
        if (frame == 915 && city.testStart(-11080, 150, 0, -kPi / 2)) {
            traffic.reset(city);
            const bool car = traffic.placeCar(city, testingCar);
            const bool person = traffic.placePerson(city, roster.pick(Roster::Kind::Person, 0));
            city_verify[335] = car && person && alligator.spawn(city, spawns);
        }
#elif defined(MISSION_VERIFY)
        if (respawn == Respawn::Idle && display.health) {
            const auto stage = mission.progress();
            const auto& player = city.player();
            const StreetPosition* goal = nullptr;
            if (stage == MissionStage::Offer) goal = &checkpoints.position(mission.objective());
            if (bootMission == MissionStage::Offer && stage == MissionStage::Pickup) {
                if (!city_verify[284] && streetDistanceSquared(player, checkpoints.current()) > 1400 * 1400) {
                    mission.expireForTest();
                    city_verify[284] = frame;
                    pickupWaypoint = 0;
                }
                if (pickupWaypoint + 1 < std::size(pickupRoute) &&
                    streetDistanceSquared(player, pickupRoute[pickupWaypoint]) < 70 * 70) ++pickupWaypoint;
                goal = &pickupRoute[pickupWaypoint];
            }
            if (bootMission == MissionStage::Dropoff && stage == MissionStage::Dropoff) {
                if (!city_verify[287] && streetDistanceSquared(player, checkpoints.current()) > 1400 * 1400) {
                    display.health = 0;
                    city_verify[287] = frame;
                    dropoffWaypoint = 0;
                }
                if (dropoffWaypoint + 1 < std::size(dropoffRoute) &&
                    streetDistanceSquared(player, dropoffRoute[dropoffWaypoint]) < 70 * 70) ++dropoffWaypoint;
                goal = &dropoffRoute[dropoffWaypoint];
            }
            if (goal) {
                auto heading = player;
                heading.yaw = std::atan2(goal->x - player.x, goal->y - player.y);
                city.setPlayer(heading);
                held = KEY_UP | KEY_B;
            }
        }
#elif defined(LANES_VERIFY)
        if (frame == 271) {
            touch.px = 196;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if (frame == 275) pressed |= KEY_Y;
        if (frame == 288) pressed |= KEY_A;
        if (frame == 385 && frame < junctionTestFrame) {
            const auto start = roads.point(testRoute[0], testAlong);
            city_verify[257] = city.testStart(start.x, start.y, start.height, start.yaw) &&
                               traffic.testPark(city, roads.point(testRoute[0], 1015)) &&
                               pursuit.testStart(city, testRoute[0], 126);
            initialCrossings = city.crossingCount();
            testSpawnCount = pursuit.spawns;
            traffic.clearTarget();
        }
        if (frame > 385 && frame < junctionTestFrame && city_verify[257]) {
            auto id = testRoute[testRouteStep];
            testAlong += 14;
            if (testAlong >= roads.lane(id).length - 30 && testRouteStep + 1 < std::size(testRoute)) {
                id = testRoute[++testRouteStep];
                testAlong = 25;
            }
            auto p = roads.point(id, std::min(testAlong, roads.lane(id).length - 30));
            if (city.placeOnFoot(p)) city.setPlayer(p);
        }
        if (frame == junctionTestFrame) {
            auto spectator = roads.point(testExit, 1250, 210);
            spectator.yaw -= kPi;
            city_verify[269] = city.testStart(spectator.x, spectator.y, spectator.height, spectator.yaw) &&
                               traffic.testPark(city, roads.point(testExit, 1850, -370)) &&
                               traffic.testDriver(city, 1, testWest, testExit, roads.lane(testWest).length - 735) &&
                               traffic.testDriver(city, 2, testSouth, testExit, roads.lane(testSouth).length - 770);
            pursuit.reset();
            initialWaits = traffic.junctionWaits;
        }
#elif defined(CHECKPOINT_VERIFY)
        static const float startYaw = city.player().yaw;
        if (frame == 2) {
            touch.px = 196;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if (frame == 4 || frame == 12) pressed |= KEY_Y;
        if (frame == 10) pressed |= KEY_A;
        if (frame >= 14 && frame < 44) held |= KEY_UP | KEY_B;
        if (frame == 45) {
            city_verify[231] = city.testStart(1070, 145, 0, 0);
            traffic.clearTarget();
        }
        if (frame >= 46 && frame < 62) held |= KEY_UP | KEY_B;
        if (frame == 220) {
            city.testStart(0, 0, 0, startYaw);
            traffic.reset(city);
            auto ready = city.player();
            ready.yaw -= 6 * .038f;
            ready = streetOffset(ready, 0, 207);
            if (city.placeOnFoot(ready)) city.setPlayer(ready);
        }
        if (frame == 260) display.health = 25;
        if (frame == 264) pressed |= KEY_X;
        if (frame >= 268 && frame < 650) held |= KEY_UP;
        if (frame >= 458 && frame < 471) held |= KEY_RIGHT;
        if (frame >= 483 && frame < 496) held |= KEY_LEFT;
        if (frame == 720) pressed |= KEY_START;
#elif defined(SUPPLIES_VERIFY)
        static const float startYaw = city.player().yaw;
        if (frame == 4 || frame == 22 || frame == 122) pressed |= KEY_Y;
        if (frame == 8 || frame == 86 || frame == 127 || frame == 174) pressed |= KEY_A;
        if (frame == 2 || frame == 151 || frame == 172 || frame == 270) {
            touch.px = 197;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if (frame == 20 || frame == 80 || frame == 140) {
            touch.px = 231;
            touch.py = 150;
            pressed |= KEY_TOUCH;
        }
        if (frame >= 25 && frame < 69) held |= KEY_UP | KEY_B;
        if (frame == 120) {
            city.testStart(0, 0, 0, startYaw);
            traffic.reset(city);
        }
        if (frame == 160) {
            city.testStart(1120, 190, 0, startYaw);
            traffic.clearTarget();
        }
        if (frame == 166) display.health = 73;
        if (frame == 173) {
            weapons.testSet(0, 7);
        }
        if (frame == 220) pressed |= KEY_START;
        if (frame >= 232 && frame < 238) held |= KEY_LEFT;
        if (frame >= 240 && frame < 262) held |= KEY_UP | KEY_B;
        if (frame == 264) pressed |= KEY_X;
        if (frame >= 268 && frame < 601) held |= KEY_UP;
        if (frame >= 458 && frame < 471) held |= KEY_RIGHT;
        if (frame >= 483 && frame < 496) held |= KEY_LEFT;
#elif defined(VITALS_VERIFY)
        if (frame == 4 || frame == 154 || frame == 168) pressed |= KEY_Y;
        if (frame == 6 || frame == 145 || frame == 147 || frame == 170 || frame == 270) {
            touch.px = 197;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if ((frame >= 10 && frame <= 131 && (frame - 10) % 11 == 0) ||
            frame == 11 || frame == 143 || frame == 155 || frame == 175) pressed |= KEY_A;
        if (frame == 165 || frame == 220 || frame == 701) pressed |= KEY_START;
        if (frame == 175 || frame == 176) {
            // Move out of line of sight without invalidating the existing lock.
            auto position = city.player();
            position.height += frame == 175 ? 250 : -250;
            city.setPlayer(position);
        }
        // Accelerate through the existing taxi course, then drive into its wall.
        if (frame >= 232 && frame < 238) held |= KEY_LEFT;
        if (frame >= 240 && frame < 262) held |= KEY_UP | KEY_B;
        if (frame == 264) pressed |= KEY_X;
        if (frame >= 268 && frame < 700) held |= KEY_UP;
        if (frame >= 458 && frame < 471) held |= KEY_RIGHT;
        if (frame >= 483 && frame < 496) held |= KEY_LEFT;
#else
        static unsigned menuTicks = 0;
        if (frame == 4 || frame == 45 || frame == 95 || frame == 113 || frame == 130) pressed |= KEY_Y;
        if (frame == 10 || frame == 99 || frame == 118 || frame == 166) pressed |= KEY_A;
        if (frame == 70 || frame == 140) {
            touch.px = 198;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if (frame == 66 || frame == 128) {
            touch.px = 77;
            touch.py = 108;
            pressed |= KEY_TOUCH;
        }
        if (frame >= 116 && frame < 120) held |= KEY_TOUCH;
        if (frame >= 150 && frame < 165) held |= KEY_UP | KEY_B;
        if (frame == 182) {
            if (menuTicks == 0 || menuTicks == 6 || menuTicks == 12) {
                touch.px = 215;
                touch.py = menuTicks == 6 ? 120 : 15;
                pressed |= KEY_TOUCH;
            }
            ++menuTicks;
        }
        if (frame == 218) pressed |= KEY_START;
#endif
#elif defined(BIKE_VERIFY)
        // Board using the normal route from the original street spawn.
        if (frame >= 4 && frame < 63) held |= KEY_RIGHT;
        if (frame >= 69 && frame < 135) held |= KEY_UP | KEY_B;
        if (frame == 2 || frame == 145 || frame == 492 || frame == 518) pressed |= KEY_X;
        if (frame >= 155 && frame < 444) held |= KEY_UP;
        if (frame >= 446 && frame < 484) held |= KEY_DOWN;
        if (frame >= 468 && frame < 484) held |= KEY_LEFT;
        if (frame >= 531 && frame < 555) held |= KEY_UP | KEY_LEFT;
#elif defined(HELI_VERIFY)
        // Walk from the real spawn and use the same controls as the release.
        if (frame >= 4 && frame < 73) held |= KEY_RIGHT;
        if (frame >= 80 && frame < 242) held |= KEY_UP | KEY_B;
        if (frame == 244 || frame == 650 || frame == 862 || frame == 880) pressed |= KEY_X;
        if (frame >= 250 && frame < 373) held |= KEY_B;
        if (frame >= 376 && frame < 386) held |= KEY_LEFT;
        if (frame >= 390 && frame < 400) held |= KEY_RIGHT;
        if (frame >= 405 && frame < 638) held |= KEY_UP;
        if (frame >= 665 && frame < 858) held |= KEY_Y;
        if (frame >= 885 && frame < 1024) held |= KEY_B;
        if (frame >= 905 && frame < 1010) held |= KEY_RIGHT;
#else
        // Hit an original civilian and take an occupied car with the normal controls.
        if (frame >= 12 && frame < 18) held |= KEY_LEFT;
        if (frame == 20) pressed |= KEY_A;
        if (frame == 58) {
            held |= KEY_L | KEY_R;
            pressed |= KEY_L | KEY_R;
        }
        if (frame >= 92 && frame < 117) held |= KEY_UP | KEY_R;
        if (frame == 9 || frame == 118 || frame == 150) pressed |= KEY_X;
        if (frame >= 122 && frame < 143) held |= KEY_UP | KEY_LEFT;
        // Repeat the original heading and lane change through two NitroFS boundaries.
        if (frame == 160 || frame == 727) pressed |= KEY_START;
        if (frame >= 172 && frame < 178) held |= KEY_LEFT;
        if (frame >= 180 && frame < 202) held |= KEY_UP | KEY_B;
        if (frame == 204 || frame == 591 || frame == 671) pressed |= KEY_X;
        if (frame >= 208 && frame < 541) held |= KEY_UP;
        if (frame >= 398 && frame < 411) held |= KEY_RIGHT;
        if (frame >= 423 && frame < 436) held |= KEY_LEFT;
        if (frame >= 541 && frame < 591) held |= KEY_DOWN;
        if (frame >= 593 && frame < 604) held |= KEY_DOWN | KEY_B;
        if (frame >= 675 && frame < 700) held |= KEY_DOWN | KEY_RIGHT;
        if (frame >= 700 && frame < 722) held |= KEY_UP;
        if (frame == 742 || frame == 756) pressed |= KEY_SELECT;
        if (frame == 759 || frame == 790 || frame == 800 || frame == 819) pressed |= KEY_Y;
        if (frame == 757) {
            touch.px = 198;
            touch.py = 126;
            pressed |= KEY_TOUCH;
        }
        if (frame >= 759 && frame < 774) held |= KEY_Y;
        if (frame == 767) pressed |= KEY_A;
#ifdef WANTED_VERIFY
        if (frame == 775) pressed |= KEY_A; // Recoil still prevents firing.
        if (frame == 781) pressed |= KEY_A;
        if (frame >= 820 && frame < 903) held |= KEY_RIGHT;
        if (frame >= 910 && frame < 1073) held |= KEY_UP | KEY_B;
        // Start the escape check on the pavement beside the existing helicopter.
        if (frame == 1100) {
            city_verify[182] = pursuit.level() && city.testStart(-1300, 0, 0, -kPi / 2);
            traffic.clearTarget();
            recoil = 0;
        }
        if (frame == 1103) pressed |= KEY_X;
        if (frame >= 1106 && frame < 1340) held |= KEY_B;
        if (frame >= 1250 && frame < 1460) held |= KEY_UP;
#else
        if (frame == 825) pressed |= KEY_START;
        if (frame >= 827 && frame < 869) held |= KEY_UP;
        if (frame >= 837 && frame < 854) held |= KEY_B;
        if (frame == 837 || frame == 875) pressed |= KEY_B;
        if (frame == 875) held |= KEY_B;
        // Start on the actual sloped north beach, then swim across a cell seam and back.
        if (frame == 912) {
            city_verify[77] = city.testStart(-3000, 7150, 0, 0);
            traffic.reset(city);
            avatar.reset();
            action = {};
            recoil = 0;
            facing = city.player().yaw;
        }
        if (frame >= 918 && frame < 1080) held |= KEY_UP | KEY_B;
        if (frame >= 1080 && frame < 1163) held |= KEY_RIGHT;
        if (frame == 1090) pressed |= KEY_Y;
        if (frame >= 1167 && frame < 1335) held |= KEY_UP | KEY_B;
        if (frame == 1350) {
            city_verify[89] = city.testStart(-13440, 840, -17, kPi / 2);
            traffic.reset(city);
            avatar.reset();
            action = {};
            recoil = 0;
            facing = city.player().yaw;
        }
        if (frame >= 1356 && frame < 1396) held |= KEY_UP | KEY_B;
        if (frame >= 1410 && frame < 1500) held |= KEY_DOWN | KEY_B;
        // Walk into the western sea, approach the parked hull by swimming,
        // then exercise the normal boat input and swim off it in the next cell.
        if (frame == 1580) {
            city_verify[94] = city.testStart(-11080, 150, 0, -kPi / 2);
            auto land = city.player();
            city_verify[110] = !city.placeOnWater(land, 100);
            traffic.reset(city);
            boat.reset();
            avatar.reset();
            action = {};
            recoil = 0;
            facing = city.player().yaw;
        }
        if (frame >= 1586 && frame < 1704) held |= KEY_UP | KEY_B;
        if (frame == 1705 || frame == 1915 || frame == 1930 || frame == 1970) pressed |= KEY_X;
        if (frame >= 1713 && frame < 1886) held |= KEY_UP;
        if (frame >= 1810 && frame < 1820) held |= KEY_LEFT;
        if (frame >= 1825 && frame < 1835) held |= KEY_RIGHT;
        if ((frame >= 1886 && frame < 1914) || (frame >= 1935 && frame < 1965)) held |= KEY_DOWN;
#endif
#endif
#endif
        bool hudChanged = false, tappedReload = false;
        if ((pressed & KEY_SELECT) && display.health && respawn == Respawn::Idle) {
            inspection = !inspection;
            display.menu = false;
            traffic.clearTarget();
            recoil = 0;
            catalogHint = "";
            setViewMode(inspection);
            hudChanged = true;
        }
        if (pressed & KEY_TOUCH) {
            const auto button = hud.buttonAt(touch.px, touch.py);
            if (button == TouchHud::Button::Menu) {
                display.menu = !display.menu;
                hudChanged = true;
            } else if (!display.menu && !inspection && display.health) {
                if (button == TouchHud::Button::Reload && weapons.equipped() != Weapon::Fists) {
                    tappedReload = true;
                } else if (button == TouchHud::Button::Weapon || button == TouchHud::Button::Reload) {
                    weapons.next();
                    if (isReload(action.motion) || action.motion == Motion::Throw) action = {};
                    recoil = 0;
                    hudChanged = true;
                }
            }
        }
        if (display.menu) {
#ifdef HUD_VERIFY
            ++city_verify[195];
#endif
            swiWaitForVBlank();
            if (hudChanged) hud.draw(city, display);
            continue;
        }
        const bool resetUnavailable = respawn == Respawn::Unavailable && (pressed & KEY_START);
        const bool dead = !display.health;
        const bool retry = mission.active() && (missionTimedOut || (pressed & KEY_START));
        if (!inspection && !resetUnavailable &&
            (respawn != Respawn::Idle || retry || dead)) {
            if (respawn == Respawn::Idle) {
                arrivalCause = dead ? ArrivalCause::Death : ArrivalCause::Retry;
                display.prompt = dead ? "RESPAWNING AT DOWNTOWN HOSPITAL" :
                    missionTimedOut ? "TIME UP  LOADING CHECKPOINT" : "RETRYING FROM CHECKPOINT";
                missionTimedOut = false;
                traffic.parkControlled(true);
                if (motorcycle.occupied()) motorcycle.park();
                if (boat.occupied()) boat.abandon();
                if (helicopter.occupied()) helicopter.abandon();
                traffic.clearTarget();
                city.setWaterPlayer(dead ? hospital.arrival() : checkpoints.current(), false);
                if (dead) {
                    pursuit.reset();
                    display.wanted = 0;
                }
                action = {};
                recoil = fireWait = 0;
                projectile.reset();
                display.target = nullptr;
                display.reloading = false;
                respawn = Respawn::Loading;
                respawnDelay = 24;
                hudChanged = true;
            }
            if (respawn == Respawn::Loading) {
                auto arrival = city.prepareArrival();
                if (respawnDelay) --respawnDelay;
                if (arrival == City::Arrival::Ready && !respawnDelay) {
                    StreetPosition spawn;
                    const bool hospitalArrival = arrivalCause == ArrivalCause::Death;
                    const auto& destination = hospitalArrival ? hospital.arrival() : checkpoints.current();
                    if (safeArrival(destination, spawn) || (hospitalArrival && safeArrival(hospital.fallback(), spawn))) {
                        city.setWaterPlayer(spawn, false);
                        avatar.reset();
                        facing = spawn.yaw;
                        display.health = HudState::kFullHealth;
                        respawn = Respawn::Idle;
                        if (hospitalArrival && mission.active()) {
                            mission.retryLeg();
                            mission.saveProgress(checkpoints.number());
                        }
#ifdef COP_VERIFY
                        if (hospitalArrival) {
                            city_verify[341] = frame;
                            city_verify[342] = display.health == HudState::kFullHealth && city.collisionReady(spawn) &&
                                               streetDistanceSquared(spawn, hospital.arrival()) < 300 * 300;
                            city_verify[343] = !pursuit.level() && !pursuit.cruiser() && !pursuit.aircraft();
                            city_verify[344] = weapons.rounds() == 11 && weapons.equipped() == Weapon::Pistol;
                        }
#endif
                        if (arrivalCause == ArrivalCause::Retry) {
                            mission.retryLeg();
                            mission.saveProgress(checkpoints.number());
#ifdef MISSION_VERIFY
                            if (mission.progress() == MissionStage::Pickup && checkpoints.number() == 2 &&
                                city_verify[284] && mission.secondsLeft() == 90) city_verify[285] = frame;
                            if (mission.progress() == MissionStage::Dropoff && checkpoints.number() == 3 &&
                                city_verify[287] && mission.secondsLeft() == 90) city_verify[288] = frame;
#endif
                        }
#ifdef MISSION_VERIFY
                        if (arrivalCause == ArrivalCause::Restore) city_verify[295] = checkpoints.number();
#endif
                        const char* arrivalText = arrivalCause == ArrivalCause::Restore ? "SAVE LOADED AT CP %u" :
                            arrivalCause == ArrivalCause::Retry ? "MISSION RETRY AT CP %u" : "DOWNTOWN HOSPITAL";
                        std::snprintf(message, sizeof(message), arrivalText, checkpoints.number());
                        messageUntil = frame + 120;
                        held = pressed = 0;
                        tappedReload = false;
                        hudChanged = true;
                    } else {
                        arrival = City::Arrival::Unavailable;
                    }
                }
                if (arrival == City::Arrival::Unavailable) {
                    if (arrivalCause == ArrivalCause::Death || checkpoints.number() == 1) {
                        respawn = Respawn::Unavailable;
                    } else {
                        checkpoints.useStart();
                        city.setWaterPlayer(checkpoints.current(), false);
                    }
                    hudChanged = true;
                }
            }
            if (respawn != Respawn::Idle) {
                updateMissionHud();
                if (respawn == Respawn::Unavailable) display.prompt = "RESPAWN FAILED  START RESET";
                else if (arrivalCause == ArrivalCause::Death) display.prompt = "RESPAWNING AT DOWNTOWN HOSPITAL";
                std::snprintf(status, sizeof(status), "%s",
                              respawn == Respawn::Unavailable ? "UNAVAILABLE" : "ARRIVING");
                swiWaitForVBlank();
                if (hudChanged) hud.draw(city, display);
                continue;
            }
        }
        unsigned submitted;
        CityTriangles background;
        unsigned charFaces = 0;
        Traffic::DrawPlan crowd;
        float lift = 0;
        unsigned aimFaces = 0;
        bool aiming = false;
        unsigned boatFaces = 0;
        unsigned helicopterFaces = 0;
        unsigned bikeFaces = 0;
        unsigned gatorFaces = 0, trainFaces = 0;
        Checkpoints::DrawPlan checkpointDraw;
        Pickups::DrawPlan pickupDraw;
        unsigned collected = 0;
        Pursuit::DrawPlan police;
        const StreetPosition* locked = nullptr;
        StreetPosition character = city.player();
        roster.beginFrame();
        if (!inspection && frame % 12 == 0) {
            boat.assignSpawn(city, spawns);
            helicopter.assignSpawn(city, spawns);
            motorcycle.assignSpawn(city, traffic, spawns);
        }
        boat.appearance(roster.get(boat.variant()));
        helicopter.appearance(roster.get(helicopter.variant()));
        motorcycle.appearance(roster.get(motorcycle.variant()));
#ifdef ROSTER_VERIFY
        const bool worldDraw = !inspection;
#endif
        if (inspection) {
            viewer.input(held, pressed, roster);
            if (pressed & (KEY_L | KEY_R | KEY_Y)) catalogHint = "";
            const auto id = viewer.selection ? Roster::Id(viewer.selection - 1) : Roster::kNone;
            const auto* model = roster.get(id, true);
            submitted = viewer.draw(avatar, model, frame);
            std::snprintf(catalogName, sizeof(catalogName), "%s", viewer.selection ? roster.entry(id).name : "Johnny");
            for (auto& ch : catalogName) if (ch == '_') ch = ' ';
            display.catalogName = catalogName;
            display.catalogIndex = viewer.selection + 1;
            display.catalogCount = roster.size() + 1;
            display.catalogAction = !viewer.selection ? "X CHANGE JOHNNY MESH GROUP" : !model ? "READING NITROFS" :
                roster.entry(id).kind == Roster::Kind::Metro ? "METRO RUNS ON THE RAILS" :
                roster.entry(id).kind == Roster::Kind::Weapon ? "PICKUP AT ORIGINAL LOCATION" : "X USE NEARBY SPAWN POINT";
            if (model && (pressed & KEY_X)) {
                bool placed = false;
                if (travelMode(traffic, boat, helicopter, motorcycle) != Travel::Foot) {
                    catalogHint = "EXIT YOUR VEHICLE FIRST";
                } else {
                    switch (roster.entry(id).kind) {
                        case Roster::Kind::Car: placed = !city.swimming() && traffic.placeCar(city, id); break;
                        case Roster::Kind::Bike: placed = motorcycle.assignSpawn(city, traffic, spawns, id); break;
                        case Roster::Kind::Boat: placed = boat.assignSpawn(city, spawns, id); break;
                        case Roster::Kind::Helicopter: placed = helicopter.assignSpawn(city, spawns, id); break;
                        case Roster::Kind::Person: placed = !city.swimming() && traffic.placePerson(city, id); break;
                        case Roster::Kind::Alligator: placed = alligator.spawn(city, spawns); break;
                        case Roster::Kind::Metro:
                        case Roster::Kind::Weapon:
                        case Roster::Kind::Count: break;
                    }
                    const auto kind = roster.entry(id).kind;
                    catalogHint = kind == Roster::Kind::Metro ? "METRO RUNS ON THE RAILS" :
                        kind == Roster::Kind::Weapon ? "FIND THE PICKUP ON THE MAP" :
                        kind == Roster::Kind::Alligator ? "FIND AN ORIGINAL SWAMP ZONE" : "NO SUITABLE SPAWN NEARBY";
                }
                if (placed) {
                    inspection = false;
                    setViewMode(false);
                    std::snprintf(message, sizeof(message), "PLACED %s", catalogName);
                    messageUntil = frame + 110;
                }
                hudChanged = true;
            }
        } else {
            if (pressed & KEY_START) {
                if (!city.reset()) {
                    iprintf("\x1b[5;1H Could not reload the start.");
                    while (pmMainLoop()) swiWaitForVBlank();
                    return 1;
                }
                pursuit.reset();
                traffic.reset(city);
                boat.reset();
                helicopter.reset();
                motorcycle.reset();
                alligator.reset();
                pickups.reset();
                checkpoints.reset(city.player());
                avatar.reset();
                action = {};
                recoil = fireWait = 0;
                weapons.reset();
                projectile.reset();
                display.health = HudState::kFullHealth;
                respawn = Respawn::Idle;
                missionTimedOut = false;
                if (mission.active()) {
                    mission.retryLeg();
                    mission.saveProgress(checkpoints.number());
                }
                messageUntil = 0;
                facing = city.player().yaw;
            }
            if ((pressed & KEY_X) && action.motion != Motion::Jump && action.motion != Motion::Climb) {
                auto carUse = Traffic::CarUse::None;
                const bool switched = helicopter.occupied() ? helicopter.disembark(city) :
                                      boat.occupied() ? boat.disembark(city) :
                                      motorcycle.occupied() ? motorcycle.dismount(city, traffic) :
                                      city.swimming() ? boat.board(city) :
                                      !traffic.driving() && helicopter.inReach(city.player()) ? helicopter.board(city) :
                                      !traffic.driving() && motorcycle.inReach(city.player()) ? motorcycle.mount(city) :
                                      (carUse = traffic.useCar(city)) != Traffic::CarUse::None;
                if (carUse == Traffic::CarUse::Theft) pursuit.report(city.player());
                if (switched) {
                    traffic.clearTarget();
                    avatar.reset();
                    action = {};
                    recoil = 0;
                    facing = city.player().yaw;
                }
            }
            const bool driving = traffic.driving();
            const bool boating = boat.occupied();
            const bool piloting = helicopter.occupied();
            const bool riding = motorcycle.occupied();
            const bool onVehicle = driving || boating || piloting || riding;
            float impact = 0;
            if (driving) {
                impact = traffic.drive(city, held);
            } else if (riding) {
                impact = motorcycle.ride(city, traffic, held);
                avatar.update(motorcycle.reversing() ? Motion::BikeReverse : Motion::BikeRide, 0);
                character = motorcycle.rider();
                facing = character.yaw;
                charFaces = avatar.worldTriangleCount(true);
            } else if (piloting) {
                helicopter.fly(city, held);
                avatar.update(Motion::Seated, 0);
                character = helicopter.rider();
                facing = character.yaw;
                charFaces = avatar.worldTriangleCount(true);
            } else if (boating) {
                boat.drive(city, held);
                avatar.update(Motion::Seated, 0);
                character = boat.rider(frame);
                facing = character.yaw;
                charFaces = avatar.worldTriangleCount(true);
            } else if (action.motion == Motion::Climb) {
                const auto& bank = city.player();
                const float phase = float(action.frame) / avatar.durationFrames(Motion::Climb);
                const float along = phase * phase * (3 - 2 * phase);
                character.x = climbStart.x + (bank.x - climbStart.x) * along;
                character.y = climbStart.y + (bank.y - climbStart.y) * along;
                character.height = climbStart.height + (bank.height - climbStart.height) * along;
                action.animate(avatar, Motion::Idle, 0);
                charFaces = avatar.worldTriangleCount();
            } else {
                const bool wasSwimming = city.swimming();
                const auto equipped = weapons.equipped();
                const auto& spec = weaponSpec(equipped);
                const bool trigger = (pressed & KEY_A) || (spec.automatic && (held & KEY_A));
                if (!wasSwimming) {
                    action.input(held, equipped == Weapon::Fists ? pressed : pressed & ~KEY_A);
                    if (action.motion == Motion::Idle && weapons.canReload() &&
                        (tappedReload || (!fireWait && !weapons.rounds() && trigger))) {
                        action.motion = reloadMotion(equipped);
                        hudChanged = true;
                    }
                }
                if (!wasSwimming && (pressed & KEY_Y)) {
                    traffic.toggleTarget(city);
                    recoil = 0;
                }
                locked = traffic.target(city.player());
                if (locked) {
                    auto oriented = city.player();
                    const float yaw = std::atan2(locked->x - oriented.x, locked->y - oriented.y);
                    const float turn = std::clamp(std::remainder(yaw - oriented.yaw, 2 * kPi), -.18f, .18f);
                    oriented.yaw = std::remainder(oriented.yaw + turn, 2 * kPi);
                    city.setPlayer(oriented);
                    unsigned strafe = 0;
                    if (held & KEY_LEFT) strafe |= KEY_L;
                    if (held & KEY_RIGHT) strafe |= KEY_R;
                    held = (held & ~(KEY_LEFT | KEY_RIGHT)) | strafe;
                }
                const bool throwable = spec.pose == WeaponPose::Throw;
                const bool missile = spec.attack == Attack::Rocket;
                const bool readyToFire = !wasSwimming && equipped != Weapon::Fists &&
                                         action.motion == Motion::Idle && trigger && !fireWait && weapons.rounds();
                if (readyToFire && throwable && !projectile.flying()) action.motion = Motion::Throw;
                const bool released = action.motion == Motion::Throw && action.frame == 12;
                if ((released || (readyToFire && !throwable && (!missile || !projectile.flying()))) && weapons.fire()) {
#ifdef WEAPONS_VERIFY
                    city_verify[337] |= 1u << unsigned(equipped);
#endif
                    if (released || missile) {
                        auto from = city.player();
                        if (locked) from.yaw = std::atan2(locked->x - from.x, locked->y - from.y);
                        projectile.launch(spec.attack, weapons.model(), from, locked, spec.range,
                                          locked && locked == pursuit.airTarget());
                    } else if (traffic.shoot(city, spec)) {
                        pursuit.report(city.player());
                    }
                    recoil = released ? 0 : 10;
                    fireWait = spec.delay;
                    hudChanged = true;
                }
                const StreetPosition previous = city.player();
                const Motion requested = motionForKeys(held);
                const bool reloading = isReload(action.motion);
                const float step = wasSwimming ? avatar.step(Motion::Swim) * ((held & KEY_B) ? .96f : .62f) :
                                   action.motion == Motion::Punch || action.motion == Motion::Throw || reloading ?
                                   0 : avatar.step(requested);
                city.input(held, step);
                if (!wasSwimming && !city.swimming() &&
                    (traffic.blocksOnFoot(city.player()) ||
                     helicopter.blocksWalker(city.player()) ||
                     motorcycle.blocksWalker(city.player()))) {
                    auto restored = previous;
                    restored.yaw = city.player().yaw;
                    city.setPlayer(restored);
                }
                if (wasSwimming && city.swimming() && boat.blocksSwimmer(city.player())) {
                    auto restored = previous;
                    restored.yaw = city.player().yaw;
                    city.setWaterPlayer(restored, true);
                }
                const auto& position = city.player();
                character = position;
                const float dx = position.x - previous.x, dy = position.y - previous.y;
                const float moved = std::hypot(dx, dy);
                float target = position.yaw;
                if (moved > .01f) {
                    target = std::atan2(dx, dy);
                    if (!wasSwimming && (requested == Motion::BackWalk || requested == Motion::BackRun)) target += kPi;
                }
                if (locked) target = std::atan2(locked->x - position.x, locked->y - position.y);
                facing += std::clamp(std::remainder(target - facing, 2 * kPi), -.22f, .22f);
                if (city.swimming()) {
                    if (!wasSwimming) {
                        traffic.clearTarget();
                        recoil = 0;
                        action = {};
                    }
                    avatar.update(moved > .01f ? Motion::Swim : Motion::SwimIdle, moved);
                } else if (wasSwimming && position.height - previous.height > 45) {
                    climbStart = previous;
                    character = previous;
                    facing = target;
                    action.motion = Motion::Climb;
                    action.animate(avatar, Motion::Idle, 0);
                } else {
                    if (action.motion == Motion::Punch && action.frame == 8) traffic.punch(city, facing);
                    lift = action.animate(avatar, requested, moved);
                    if (reloading && action.motion == Motion::Idle) {
                        weapons.reload();
                        hudChanged = true;
                    }
                }
                charFaces = avatar.worldTriangleCount();
            }
            if (impact >= 18) {
                const unsigned damage = std::lround(impact - 5);
                display.health -= std::min(display.health, damage);
                hudChanged = true;
            }
            city.streamStep();
            const bool projectileImpact = projectile.step(city, pursuit.airTarget());
            if (projectileImpact && traffic.blast(city, projectile.impact(), projectile.radius(), projectile.attack())) {
                pursuit.report(city.player());
                hudChanged = true;
            }
            const unsigned biteDamage = alligator.update(city, spawns, display.health && !onVehicle, frame);
            if (biteDamage) {
                display.health -= std::min(display.health, biteDamage);
                std::snprintf(message, sizeof(message), "ALLIGATOR BITE");
                messageUntil = frame + 90;
                hudChanged = true;
            }
            metro.update();
            const bool onFoot = display.health && !onVehicle && !city.swimming();
            const auto beforePickup = weapons.equipped();
            collected = pickups.update(city, onFoot && lift < 30 && action.motion != Motion::Climb,
                                       weapons, display.health < HudState::kFullHealth);
            if (collected) {
                if (collected & Pickups::Ammo) {
                    if (weapons.equipped() != beforePickup) {
                        if (isReload(action.motion) || action.motion == Motion::Throw) {
                            action = {};
                            avatar.update(Motion::Idle, 0);
                        }
                        recoil = 0;
                    }
                    const auto* name = weaponSpec(pickups.collectedWeapon()).name;
                    if (pickups.collectedDrop() && pickups.collectedRounds()) {
                        std::snprintf(message, sizeof(message), "%s  +%u AMMO", name, pickups.collectedRounds());
                    } else {
                        std::snprintf(message, sizeof(message), "PICKED UP %s", name);
                    }
                }
                if (collected & Pickups::Health) {
                    const unsigned heal = std::min(Pickups::kHealPerPickup, HudState::kFullHealth - display.health);
                    display.health += heal;
                    if (!pickups.collectedDrop()) std::snprintf(message, sizeof(message), "HEALTH +%u", heal);
                }
                messageUntil = frame + 95;
                hudChanged = true;
            }
            const bool groundedOnFoot = onFoot && avatar.motion() != Motion::Jump && avatar.motion() != Motion::Climb;
            const bool checkpointChanged = checkpoints.update(city, groundedOnFoot);
            if (checkpointChanged) {
                std::snprintf(message, sizeof(message), "CHECKPOINT %u ACTIVE", checkpoints.number());
                messageUntil = frame + 120;
                hudChanged = true;
            }
            const auto travel = travelMode(traffic, boat, helicopter, motorcycle);
            const auto event = display.health ? mission.update(city, checkpoints, travel, groundedOnFoot, pursuit.level()) :
                                                DeliveryMission::Event::None;
            missionTimedOut = event == DeliveryMission::Event::TimedOut;
#ifdef CAMPAIGN_VERIFY
            if (event == DeliveryMission::Event::Accepted) ++city_verify[376];
            if (event == DeliveryMission::Event::PickedUp) ++city_verify[377];
            if (event == DeliveryMission::Event::Delivered) ++city_verify[378];
            if (missionTimedOut) ++city_verify[379];
            if (frame > 155 && frame < 205 && mission.progress() == DeliveryMission::Stage::Pickup &&
                mission.secondsLeft() > 0 && checkpoints.number() == 2) city_verify[380] = 1;
            if (mission.progress() == DeliveryMission::Stage::Complete) city_verify[381] = 1;
            city_verify[382] = mission.saveAvailable();
            if (frame == 311) city_verify[383] = !pursuit.level() && mission.objective() == 2;
#endif
            const char* deliveryMessage = event == DeliveryMission::Event::Accepted ? mission.title() :
                event == DeliveryMission::Event::PickedUp ? mission.hint() :
                event == DeliveryMission::Event::Delivered ? "MISSION COMPLETE" : nullptr;
            if (deliveryMessage || (checkpointChanged && mission.active())) mission.saveProgress(checkpoints.number());
            if (deliveryMessage) {
                std::snprintf(message, sizeof(message), "%s", deliveryMessage);
                messageUntil = frame + 110;
                hudChanged = true;
            }
#ifdef MISSION_VERIFY
            if (event == DeliveryMission::Event::Accepted) city_verify[283] = frame;
            if (event == DeliveryMission::Event::PickedUp) city_verify[286] = frame;
            if (event == DeliveryMission::Event::Delivered) city_verify[289] = frame;
            city_verify[290] = mission.objective();
            city_verify[291] = checkpoints.number();
            city_verify[292] = std::lround(city.player().x);
            city_verify[293] = std::lround(city.player().y);
            city_verify[294] = mission.secondsLeft();
            city_verify[296] = mission.saveAvailable();
            city_verify[297] = static_cast<unsigned>(mission.progress());
#endif
            traffic.update(city);
            locked = traffic.target(city.player());
            const bool aerial = piloting && !helicopter.landed();
            const auto* deployment = pursuit.deployment();
            const auto* crash = pursuit.crashPosition();
            const auto& player = city.player();
            const bool lookingAtAircraft = locked && locked == pursuit.airTarget();
            const auto* pointOfInterest = deployment ? deployment : crash;
            const bool lookingAtAction = onFoot && !locked && pointOfInterest &&
                streetDistanceSquared(player, *pointOfInterest) > 480.0f * 480.0f &&
                streetVisible({player.x, player.y, player.height, player.yaw, 0}, *pointOfInterest, 130, 3100);
            const float focus = lookingAtAircraft ?
                std::clamp(215 + 525 * (locked->height - player.height - 238) /
                           (425 + std::sqrt(streetDistanceSquared(player, *locked))), 180.0f, 485.0f) :
                lookingAtAction ? 218.0f : 112.0f;
            footFocus += std::clamp(focus - footFocus, -8.0f, 8.0f);
            const auto camera = piloting ? city.chaseCamera(1150, 665, 0, 120) :
                                boating ? city.chaseCamera(1000, 465, 0, 65) :
                                riding ? city.chaseCamera(495, 243, 0, 105) :
                                driving ? city.chaseCamera(675, 310) :
                                locked ? city.chaseCamera(425, 238, -150, lookingAtAircraft ? footFocus : 112) :
                                city.swimming() ? city.chaseCamera(365, 160, 0, 19) : city.chaseCamera(425, 248, 0, footFocus);
            auto torso = city.player();
            torso.height += onVehicle ? 115 : city.swimming() ? 74 : 112 + lift;
#ifdef GUARDS_VERIFY
            const unsigned previousGuardHits = pursuit.guardHits;
#endif
#ifdef AIRDROP_VERIFY
            const unsigned previousAirHits = pursuit.airTeamHits;
#endif
            const unsigned policeHit = pursuit.update(city, traffic, camera, !aerial && !boating && !city.swimming(),
                                                       display.health && !aerial ? &torso : nullptr);
            if (policeHit) {
                const unsigned lost = std::min(display.health, policeHit);
                display.health -= lost;
#ifdef AIRDROP_VERIFY
                if (lost && pursuit.airTeamHits > previousAirHits) ++city_verify[351];
#endif
#ifdef GUARDS_VERIFY
                if (pursuit.guardHits > previousGuardHits && lost) {
                    const unsigned level = pursuit.level();
                    if (level == 4 || level == 5) ++city_verify[level == 4 ? 342 : 347];
                }
#endif
#ifdef COP_VERIFY
                if (!city_verify[336]) {
                    city_verify[336] = frame;
                    city_verify[337] = display.health;
                }
                if (!display.health) city_verify[340] = frame;
#endif
                std::snprintf(message, sizeof(message), "POLICE HIT  -%u HP", lost);
                messageUntil = frame + 72;
                hudChanged = true;
            }
            const auto applyBlast = [&](const Blast& blast, const char* label) {
                const unsigned lost = std::min(display.health, blast.damage(city, torso, blast.personPower));
                display.health -= lost;
                traffic.damageFromBlast(city, blast);
                pursuit.damageFromBlast(city, blast);
                motorcycle.damageFromBlast(city, blast);
                if (lost) {
                    std::snprintf(message, sizeof(message), "%s  -%u HP", label, lost);
                    messageUntil = frame + 85;
                }
                hudChanged = true;
                return lost;
            };
            if (const auto* impact = pursuit.crashImpact()) {
                const Blast blast{*impact};
#ifdef VEHICLE_CHAIN_VERIFY
                city_verify[368] = traffic.testStageChain(city, blast);
#endif
#ifdef CRASH_DAMAGE_VERIFY
                ++city_verify[360];
#ifdef CRASH_FAR_VERIFY
                constexpr float testDistance = 700;
#else
                constexpr float testDistance = 300;
#endif
                for (unsigned i = 0; i < 16; ++i) {
                    auto anchor = blast.center;
                    anchor.yaw += i * (2 * kPi / 16);
                    auto probe = streetOffset(anchor, 0, testDistance);
                    if (!city.placeOnFoot(probe) || traffic.blocksOnFoot(probe)) continue;
                    auto from = blast.center;
                    from.height += 70;
                    torso = probe;
                    torso.height += 112;
                    if (city.projectileBlocked(from, torso)) continue;
                    city.setPlayer(probe);
                    display.health = HudState::kFullHealth;
                    city_verify[352] = 1;
                    break;
                }
                traffic.testStageCrash(city, blast);
#endif
                const unsigned lost = applyBlast(blast, "HELI BLAST");
#ifdef VEHICLE_CHAIN_VERIFY
                city_verify[381] = traffic.testChainCar(0).burning() &&
                    traffic.testChainCar(1).fire() == Vehicle::Fire::Smoke && traffic.testChainCar(2).health() > 30;
#endif
#ifdef CRASH_DAMAGE_VERIFY
                city_verify[361] = lost;
                traffic.testCrashHealth(&city_verify[362]);
#else
                (void)lost;
#endif
            }
            VehicleFires vehicleFires;
            traffic.collectVehicles(vehicleFires);
            pursuit.collectVehicles(vehicleFires);
            motorcycle.collectVehicles(vehicleFires);
            vehicleFires.update();
            if (projectileImpact) {
                const auto attack = projectile.attack();
                const unsigned power = attack == Attack::Rocket ? 128 : attack == Attack::Grenade ? 82 : 45;
                vehicleFires.damageVehicles(city, {projectile.impact(), projectile.radius(), 0, power});
            }
            for (unsigned i = 0; i < vehicleFires.impactCount(); ++i) {
                const auto blast = Blast::fromVehicle(vehicleFires.impact(i));
#ifdef VEHICLE_CHAIN_VERIFY
                const auto fixture = [&](unsigned car) {
                    return streetDistanceSquared(traffic.testChainCar(car).position, blast.center) < 1;
                };
                if (city_verify[368]) {
                    for (unsigned car = 0; car < 3; ++car) {
                        if (!fixture(car)) continue;
                        city_verify[369 + car] = frame;
                        ++city_verify[372];
                    }
                }
                if (fixture(0)) {
                    for (unsigned step = 0; step < 16; ++step) {
                        auto center = blast.center;
                        center.yaw += step * (2 * kPi / 16);
                        auto p = streetOffset(center, 0, 435);
                        if (!city.placeOnFoot(p) || traffic.blocksOnFoot(p)) continue;
                        if (streetDistanceSquared(p, traffic.testChainCar(1).position) < 180.0f * 180.0f ||
                            streetDistanceSquared(p, traffic.testChainCar(2).position) < 180.0f * 180.0f) continue;
                        p.yaw = std::atan2(blast.center.x - p.x, blast.center.y - p.y);
                        auto body = p;
                        body.height += 112;
                        if (!blast.damage(city, body, blast.personPower)) continue;
                        torso = body;
                        city.setPlayer(p);
                        facing = p.yaw;
                        display.health = HudState::kFullHealth;
                        break;
                    }
                }
                const unsigned npcBefore = traffic.testChainPersonHealth();
                const unsigned lost = applyBlast(blast, "CAR BLAST");
                if (fixture(0)) {
                    city_verify[373] = lost;
                    city_verify[374] = npcBefore - traffic.testChainPersonHealth();
                }
#else
                applyBlast(blast, "CAR BLAST");
#endif
            }
            locked = traffic.target(city.player());
            const bool aircraftLocked = locked && locked == pursuit.airTarget();
            traffic.prepareModels(camera);
            const bool marker = locked && streetVisible(camera, *locked, 210, 3100);
            const bool raisedAim = aircraftLocked && locked->height > torso.height + 80;
#ifdef HELI_CRASH_VERIFY
            if (aircraftLocked && marker) ++city_verify[357];
            if (raisedAim) ++city_verify[359];
#endif
            const bool reloadPose = isReload(avatar.motion());
            const bool throwing = avatar.motion() == Motion::Throw;
            const auto pose = weaponSpec(weapons.equipped()).pose;
            aiming = weapons.equipped() != Weapon::Fists && onFoot &&
                     action.motion == Motion::Idle && !reloadPose && !throwing;
            const bool holding = aiming || (onFoot && (reloadPose || (throwing && action.frame > 0 && action.frame <= 12)));
            const bool inHand = holding && (pose != WeaponPose::Throw || weapons.rounds());
            const auto* heldWeapon = inHand ? roster.get(weapons.model(), true) : nullptr;
#ifdef WEAPONS_VERIFY
            if (heldWeapon) city_verify[338] |= 1u << unsigned(weapons.equipped());
            if (projectile.flying()) ++city_verify[350];
            if (isReload(avatar.motion())) city_verify[351] |= 1u << unsigned(weapons.equipped());
#endif
            const bool flash = aiming && heldWeapon && recoil >= 8 && pose != WeaponPose::Throw;
            aimFaces = (marker ? kMarkerFaces : 0) + (heldWeapon ? heldWeapon->faces(true) : 0) +
                       (flash ? Avatar::kFlashFaces : 0);
            const bool boatWake = boating && boat.moving();
            const unsigned wakeFaces = city.swimming() || boatWake ? kWakeFaces : 0;
            boatFaces = boat.visible(city, camera) ? boat.triangleCount() : 0;
            helicopterFaces = helicopter.visible(city, camera) ? helicopter.triangleCount() : 0;
            bikeFaces = motorcycle.visible(city, camera) ? motorcycle.triangleCount() : 0;
            const unsigned otherFaces = aimFaces + wakeFaces + boatFaces + helicopterFaces + bikeFaces;
            const bool reinforcementLod = !onVehicle && pursuit.level() >= 3;
            if (reinforcementLod) charFaces = avatar.worldTriangleCount(true);
            constexpr int kSceneryReserve = 385;
            const unsigned localRoom = std::max(0, int(kPolygonBudget) - kSceneryReserve -
                                                    int(charFaces + otherFaces + traffic.drivenFaces()));
            constexpr unsigned kPickupBudget = 98;
            const auto dropsDraw = pickups.plan(roster, camera, std::min(76u, localRoom), true);
            const unsigned effectRoom = localRoom - dropsDraw.triangles;
            const auto fireDraw = vehicleFires.plan(camera, std::min(48u, effectRoom));
#ifdef VEHICLE_CHAIN_VERIFY
            for (unsigned i = 0; i < fireDraw.count; ++i) {
                const auto& fx = fireDraw.effects[i];
                if (fx.stage == Vehicle::Fire::Smoke && fx.smoke) ++city_verify[375];
                if (fx.stage == Vehicle::Fire::Burning && fx.fire) ++city_verify[376];
                if (fx.stage == Vehicle::Fire::Blast && fx.fire) ++city_verify[377];
            }
            city_verify[378] = std::max(int(city_verify[378]), int(fireDraw.faces));
#endif
            const unsigned sceneRoom = effectRoom - fireDraw.faces;
            police = pursuit.plan(camera, sceneRoom, aircraftLocked);
            const auto hospitalDraw = hospital.plan(roster, city, camera, sceneRoom - police.faces);
#ifdef SWAT_VERIFY
            if (swatTrial && swatTrial <= 2 && swatAimAt && !swatKilledAt &&
                pursuit.lastDropWeapon == swatWeapon && pickups.testDropCount()) {
                swatKilledAt = frame;
                const unsigned base = swatTrial == 1 ? 340 : 344;
                city_verify[base] = pursuit.lastDropRounds == swatRounds && swatRounds > 0;
                city_verify[base + 1] = pursuit.lastDropRounds;
            }
            if (swatTrial && swatTrial <= 2 && pickups.collectedDrop() && pickups.collectedWeapon() == swatWeapon) {
                const unsigned base = swatTrial == 1 ? 340 : 344;
                city_verify[base + 2] = pickups.collectedRounds();
                city_verify[base + 3] = weapons.equipped() == swatWeapon &&
                                       weapons.rounds() + weapons.reserve() == pickups.collectedRounds();
                swatKilledAt = swatAimAt = 0;
                if (swatTrial == 1) {
                    swatTrial = 3;
                    swatNext = frame + 48;
                } else {
                    swatTrial = 4;
                    city_verify[356] = frame;
                }
            }
            for (unsigned i = 0; i < police.foot.size(); ++i) {
                const auto& ped = police.foot[i];
                if (ped.weapon && ped.model && ped.model->frames() == 45) {
                    const auto weapon = pursuit.testOfficerWeapon(i);
                    if (ped.twoHanded == (weapon == Weapon::Shotgun)) city_verify[348] |= 1u << unsigned(weapon);
                }
            }
            city_verify[349] = pursuit.shotsByWeapon[unsigned(Weapon::Shotgun)];
            city_verify[350] = pursuit.shotsByWeapon[unsigned(Weapon::Uzi)];
            if (dropsDraw.count) ++city_verify[351];
            city_verify[352] = weapons.testSlot(Weapon::Shotgun).owned && weapons.testSlot(Weapon::Uzi).owned;
            city_verify[357] = roster.loadErrors();
            city_verify[358] = pursuit.officerKills;
#endif
#ifdef LOOT_VERIFY
            if (pursuit.officerKills && !city_verify[339]) {
                city_verify[336] = pursuit.officerKills;
                city_verify[337] = pursuit.shots;
                city_verify[338] = pursuit.lastDropRounds;
                city_verify[339] = frame;
            }
            city_verify[340] = std::max(int(city_verify[340]), int(pickups.testDropCount()));
            if (dropsDraw.count) ++city_verify[341];
            for (const auto& ped : police.foot) if (ped.model && ped.pose >= 36) ++city_verify[342];
            if (pickups.collectedDrop() && !city_verify[343]) {
                city_verify[343] = frame;
                city_verify[344] = pickups.collectedRounds();
                city_verify[345] = weapons.reserve();
                city_verify[346] = !pickups.testDropCount();
                city_verify[349] = weapons.rounds();
            }
            if (city_verify[343] && frame == unsigned(city_verify[343]) + 50) {
                city_verify[347] = weapons.reserve() == unsigned(city_verify[345]) && !pickups.testDropCount();
            }
            if (city_verify[343] && frame == unsigned(city_verify[343]) + 110) {
                city_verify[348] = weapons.rounds() == 12 &&
                    weapons.reserve() + (12 - city_verify[349]) == unsigned(city_verify[345]);
            }
            city_verify[350] = roster.loadErrors();
            city_verify[351] = pursuit.officerHits;
            city_verify[354] = pursuit.exits;
#endif
#ifdef COP_VERIFY
            for (const auto& ped : police.foot) {
                if (ped.model && ped.pose >= 30) ++city_verify[345];
                if (ped.model && ped.weapon) ++city_verify[346];
                if (ped.flash) ++city_verify[347];
            }
            if (hospitalDraw.ambulance && hospitalDraw.medic) ++city_verify[348];
            city_verify[338] = pursuit.exits;
            city_verify[339] = pursuit.hits;
            city_verify[349] = pursuit.shots;
            city_verify[350] = roster.loadErrors();
            city_verify[351] = std::max(int(city_verify[351]), int(pursuit.level()));
            if (const auto* cruiser = pursuit.cruiser()) {
                ++city_verify[352];
                const int range = std::lround(std::sqrt(streetDistanceSquared(city.player(), *cruiser)));
                if (!city_verify[353] || range < city_verify[353]) {
                    city_verify[353] = range;
                    city_verify[354] = std::lround(cruiser->x);
                    city_verify[355] = std::lround(cruiser->y);
                }
            }
#endif
            const unsigned wildlifeRoom = sceneRoom - police.faces - hospitalDraw.faces;
            gatorFaces = alligator.prepare(roster, camera, std::min(wildlifeRoom, 155u));
            trainFaces = metro.prepare(roster, camera, std::min(wildlifeRoom - gatorFaces, 180u));
            const unsigned propRoomWithProjectile = wildlifeRoom - gatorFaces - trainFaces;
            const unsigned projectileFaces = projectile.prepare(roster, camera, propRoomWithProjectile);
            const unsigned propRoom = propRoomWithProjectile - projectileFaces;
            checkpointDraw = checkpoints.plan(camera, std::min(76u, propRoom), mission.objective(),
                                              mission.marker(checkpoints));
            pickupDraw = pickups.plan(roster, camera,
                                      std::min(kPickupBudget - dropsDraw.triangles, propRoom - checkpointDraw.triangles),
                                      false);
            const unsigned effects = otherFaces + police.faces + hospitalDraw.faces + pickupDraw.triangles + checkpointDraw.triangles +
                                     gatorFaces + trainFaces + projectileFaces + dropsDraw.triangles + fireDraw.faces;
            const auto crowdBudget = [&] (unsigned reserve) {
                return unsigned(std::max(0, int(kPolygonBudget) - int(charFaces + effects + reserve)));
            };
            crowd = traffic.plan(camera, crowdBudget(onVehicle ? 640 : 500));
            const bool dense = !onVehicle &&
                               (crowd.total() >= 285 || boatFaces + helicopterFaces + bikeFaces + police.faces > 400);
            const bool avatarLod = boating || piloting || riding || reinforcementLod || dense;
            if (dense) {
                charFaces = avatar.worldTriangleCount(true);
                crowd = traffic.plan(camera, crowdBudget(700));
            }
            background = city.draw(camera, kPolygonBudget - charFaces - effects - crowd.total(), aerial);
            traffic.draw(crowd, city.renderOriginX(), city.renderOriginY());
            pursuit.draw(police, city.renderOriginX(), city.renderOriginY(), projectile);
            hospital.draw(hospitalDraw, city);
            alligator.draw(city, frame);
            metro.draw(city);
            projectile.draw(city);
            vehicleFires.draw(fireDraw, projectile, city.renderOriginX(), city.renderOriginY(), frame);
            if (boatFaces) boat.draw(city.renderOriginX(), city.renderOriginY(), frame);
            if (helicopterFaces) helicopter.draw(city.renderOriginX(), city.renderOriginY());
            if (bikeFaces) motorcycle.draw(city.renderOriginX(), city.renderOriginY());
            checkpoints.draw(checkpointDraw, city, frame, mission.objective());
            pickups.draw(pickupDraw, city, frame);
            pickups.draw(dropsDraw, city, frame);
            if (boatWake) {
                const auto wake = boat.wake();
                drawWaterWake(wake, wake.yaw, 1.67f, frame, city.renderOriginX(), city.renderOriginY());
            } else if (wakeFaces) {
                drawWaterWake(city.player(), facing, avatar.motion() == Motion::Swim ? 1.07f : .72f,
                              frame, city.renderOriginX(), city.renderOriginY());
            }
            if (charFaces) {
                avatar.drawWorld(character.x - city.renderOriginX(), character.y - city.renderOriginY(),
                                 character.height, facing, lift, avatarLod, heldWeapon, pose, aiming, recoil, flash,
                                 riding ? motorcycle.bank() : 0, raisedAim && aiming);
            }
            if (marker) drawTargetMarker(*locked, camera, city.renderOriginX(), city.renderOriginY(), aircraftLocked);
            submitted = background.total() + charFaces + crowd.total() + effects;
        }
        display.weapon = weapons.equipped();
        display.ammo = weapons.rounds();
        display.reserve = weapons.reserve();

        while (GFX_BUSY) {}
        int polygons, vertices;
        glGetInt(GL_GET_POLYGON_RAM_COUNT, &polygons);
        glGetInt(GL_GET_VERTEX_RAM_COUNT, &vertices);
#ifdef CITY_VERIFY
#ifdef HELI_CRASH_VERIFY
        const bool heliAcquired = locked && locked == pursuit.airTarget();
        if (pursuit.level() < 5 && frame < 119 && pursuit.aircraft()) ++city_verify[337];
        if (pursuit.level() == 5 && pursuit.airTarget()) ++city_verify[338];
        if (sawAircraft && frame == sawAircraft) city_verify[339] = heliAcquired;
        if (sawAircraft && frame == sawAircraft + 4) city_verify[340] = !locked;
        if (sawAircraft && frame >= sawAircraft + 8 && heliAcquired) city_verify[341] = 1;
        city_verify[342] = pursuit.aircraftHits;
        city_verify[343] = pursuit.aircraftDowns;
        city_verify[344] = pursuit.aircraftImpacts;
        if (const auto* crash = pursuit.crashPosition()) {
            if (pursuit.testAircraftFalling() && police.air && previousCrashHeight > crash->height) ++city_verify[345];
            previousCrashHeight = crash->height;
            if (pursuit.level() == 5 && !pursuit.airTarget() && !heliAcquired) ++city_verify[348];
            if (!weapons.rounds()) city_verify[349] = 1;
        }
        if (police.crashFire) ++city_verify[346];
        if (police.crashSmoke) ++city_verify[347];
        if (police.crashFire && pursuit.level() == 5) ++city_verify[350];
        if (firstImpact && frame == firstImpact + 84) city_verify[351] = !pursuit.aircraft() && pursuit.level() == 5;
        if (firstImpact && frame == firstImpact + 105) city_verify[353] = !pursuit.aircraft() && !pursuit.level();
        city_verify[354] = roster.loadErrors();
        if (projectile.flying()) ++city_verify[355];
#endif
#ifdef AIRDROP_VERIFY
        if (frame > 1 && frame < 119 && (pursuit.aircraft() || pursuit.descents)) ++city_verify[337];
        if (pursuit.level() == 5 && pursuit.aircraft()) ++city_verify[338];
        city_verify[339] = pursuit.dropApproaches;
        city_verify[340] = pursuit.descents;
        city_verify[341] = pursuit.landings;
        if (police.rope != Pursuit::kOfficerSlots && police.air && police.foot[police.rope].model && police.airLod) {
            ++city_verify[342];
        }
        for (unsigned i = 0; i < Pursuit::kAirTeamSize; ++i) {
            const unsigned index = Pursuit::kAirTeamStart + i;
            if (const auto* airborne = pursuit.testAirborne(i)) {
                if (previousDescentHeight[i] > airborne->height) ++city_verify[343];
                if (pursuit.officer(index)) ++city_verify[356];
                previousDescentHeight[i] = airborne->height;
            } else if (pursuit.officer(index)) {
                if (police.foot[index].model) ++city_verify[347];
                if (city.collisionReady(*pursuit.officer(index))) ++city_verify[354];
                if (police.foot[index].flash) ++city_verify[357];
            }
        }
        city_verify[344] = pursuit.airTeamChase;
        city_verify[345] = pursuit.airTeamShots;
        city_verify[346] = pursuit.airTeamHits;
        city_verify[349] = pursuit.dropAborts;
        city_verify[350] = roster.loadErrors();
        if (frame == 800) {
            city_verify[348] = !pursuit.level() && !pursuit.aircraft() && police.rope == Pursuit::kOfficerSlots;
            for (unsigned i = Pursuit::kAirTeamStart; i < Pursuit::kOfficerSlots; ++i) {
                if (pursuit.officer(i)) city_verify[348] = 0;
            }
        }
#endif
#ifdef GUARDS_VERIFY
        const auto* shotgunGuard = pursuit.officer(Pursuit::kMaxLevel);
        const auto* uziGuard = pursuit.officer(Pursuit::kMaxLevel + 1);
        if (pursuit.level() < 4 && (pursuit.guardExits || pursuit.guardShots) && frame < 115) ++city_verify[337];
        if (frame < 199 && shotgunGuard && uziGuard && pursuit.testGuardWeapon(Pursuit::kMaxLevel) == Weapon::Shotgun &&
            pursuit.testGuardWeapon(Pursuit::kMaxLevel + 1) == Weapon::Uzi && !pursuit.guardShots) ++city_verify[339];
        if (frame >= 199 && frame < 310 && shotgunGuard &&
            streetDistanceSquared(firstGuardPosition, *shotgunGuard) < 1) ++city_verify[341];
        if (frame < 315) city_verify[343] = pursuit.guardShots;
        if (pursuit.officer(Pursuit::kMaxLevel + Roadblocks::kCarsPer) &&
            pursuit.officer(Pursuit::kAirTeamStart - 1)) ++city_verify[346];
        city_verify[348] = pursuit.guardExits;
        city_verify[349] = pursuit.guardShots;
        if (guardAimAt && !guardDropAt) {
            if (pursuit.officer(guardTarget) && locked == pursuit.officer(guardTarget)) city_verify[351] = 1;
            if (city_verify[351] && !pursuit.officer(guardTarget) && pickups.testDropCount()) {
                guardDropAt = frame;
                city_verify[352] = pursuit.lastDropRounds == guardAmmo && guardAmmo;
                city_verify[353] = pursuit.lastDropRounds;
            }
        }
        if (pickups.collectedDrop() && pickups.collectedWeapon() == Weapon::Shotgun &&
            pickups.collectedRounds() == guardAmmo) city_verify[354] = 1;
        if (frame == 690) {
            city_verify[355] = !pursuit.level() && !pursuit.roadblock(0) && !pursuit.roadblock(1);
            for (unsigned i = Pursuit::kMaxLevel; i < Pursuit::kAirTeamStart; ++i) {
                if (pursuit.officer(i)) city_verify[355] = 0;
            }
        }
        city_verify[356] = roster.loadErrors();
        for (unsigned i = Pursuit::kMaxLevel; i < Pursuit::kAirTeamStart; ++i) {
            const auto& ped = police.foot[i];
            if (ped.model) ++city_verify[357];
            if (ped.weapon) ++city_verify[ped.twoHanded ? 350 : 358];
            if (ped.flash) ++city_verify[359];
        }
#endif
#ifdef ROADBLOCK_VERIFY
        const unsigned roadblockStars = pursuit.level();
        unsigned roadblockCount = 0, barrierDraws = 0, swatVehicles = 0;
        unsigned renderedSwat = 0;
        const auto& roadblocks = pursuit.testRoadblocks();
        for (unsigned i = 0; i < Roadblocks::kMax; ++i) {
            if (!pursuit.roadblock(i)) continue;
            ++roadblockCount;
            const auto approach = roadblocks.approach(i);
            const auto reverse = roads.reverseOf(approach);
            unsigned blockedLanes = 0;
            for (const auto lane : {approach, reverse}) {
                if (lane == Roads::kNone) continue;
                for (unsigned car = 0; car < Roadblocks::kCarsPer; ++car) {
                    const auto* suv = roadblocks.vehicle(i, car);
                    const auto point = roads.point(lane, roads.along(lane, suv->position));
                    if (pursuit.roadObstacle(point, 95) != suv || !traffic.blocksRoadVehicle(point, 95)) continue;
                    ++blockedLanes;
                    break;
                }
            }
            if (blockedLanes == 2) ++city_verify[346];
            for (const bool barrier : police.barriers[i]) barrierDraws += barrier;
        }
        for (unsigned i = 0; i < Pursuit::kMaxLevel; ++i) {
            if (!pursuit.testSwatTransport(i)) continue;
            ++swatVehicles;
            if (police.ground[i] && police.suv) ++renderedSwat;
        }
        if (roadblockStars == 3) {
            ++city_verify[338];
            if (roadblockCount || swatVehicles) ++city_verify[339];
            if (pursuit.cruiser() && !pursuit.testSwatTransport(0)) city_verify[356] = 1;
        }
        if (roadblockStars == 4 || roadblockStars == 5) {
            const unsigned at = 340 + 3 * (roadblockStars - 4);
            city_verify[at] = std::max(int(city_verify[at]), int(roadblockCount));
            city_verify[at + 1] = std::max(int(city_verify[at + 1]), int(swatVehicles));
            city_verify[at + 2] = std::max(int(city_verify[at + 2]), int(barrierDraws));
        }
        if (roadblockCount == 2 && roads.junctionAtEnd(roadblocks.approach(0)) !=
                                   roads.junctionAtEnd(roadblocks.approach(1))) ++city_verify[347];
        if (renderedSwat) ++city_verify[348];
        if (frame == 470) city_verify[349] = !roadblockStars && !roadblockCount && !swatVehicles;
        if (frame >= 375 && frame < 470 && city_verify[359] && city.crossingCount() > startCrossings &&
            roadblocks.approach(0) == firstBlockApproach && roadblockStars == 5) ++city_verify[351];
        city_verify[352] = roster.loadErrors();
        if (barrierDraws == 2 && renderedSwat) ++city_verify[353];
        if (police.suv) {
            city_verify[354] = police.suv->faces(true);
            city_verify[355] = police.suv->faces(false);
        }
        if (roadblockStars >= 4 && city_verify[356] && pursuit.cruiser() &&
            !pursuit.testSwatTransport(0)) ++city_verify[357];
#endif
#ifdef FLEET_VERIFY
        const auto wanted = pursuit.level();
        unsigned groundUnits = 0;
        for (unsigned i = 0; i < wanted; ++i) if (pursuit.cruiser(i)) ++groundUnits;
        if (wanted) city_verify[335 + wanted] = std::max(int(city_verify[335 + wanted]), int(groundUnits));
        if (frame == 8) city_verify[341] = wanted == 1 && traffic.targetHits == 1;
        if (wanted < 5 && pursuit.aircraft()) ++city_verify[342];
        if (const auto* aircraft = pursuit.aircraft()) {
            ++city_verify[343];
            if (streetDistanceSquared(previousAir, *aircraft) > 1) ++city_verify[344];
            if (groundUnits == Pursuit::kMaxLevel) ++city_verify[345];
            if (frame > fleetMove && city.crossingCount() > fleetStartCrossings &&
                pursuit.airDispatches == initialAirDispatches) ++city_verify[349];
            previousAir = *aircraft;
        }
        if (police.air) ++city_verify[346];
        if (police.air && police.cars) ++city_verify[347];
        if (frame > fleetMove && frame < fleetReset) city_verify[350] = city.crossingCount() - fleetStartCrossings;
        if (frame == fleetReset) city_verify[351] = !wanted && !pursuit.cruiser() && !pursuit.aircraft();
        city_verify[352] = roster.loadErrors();
        city_verify[353] = pursuit.laneChanges;
        city_verify[354] = pursuit.airDispatches;
        city_verify[355] = std::max(int(city_verify[355]), int(police.cars));
#endif
#ifdef WANTED_CAP_VERIFY
        if (frame >= 8 && frame <= 80 && (frame - 8) % 12 == 0) {
            city_verify[336 + (frame - 8) / 12] = pursuit.level();
        }
        if (frame == 5) city_verify[343] = locked != nullptr;
        if (frame == 80) city_verify[344] = traffic.targetHits;
        if (pursuit.level() == Pursuit::kMaxLevel && pursuit.cruiser()) ++city_verify[345];
        if (pursuit.level() == Pursuit::kMaxLevel && police.faces) ++city_verify[346];
        if (frame == 280) city_verify[347] = !pursuit.level() && !pursuit.cruiser();
#endif
#ifdef WEAPONS_VERIFY
        if (collected & Pickups::Ammo) city_verify[336] |= 1u << unsigned(pickups.collectedWeapon());
        if (frame == 5) city_verify[339] = display.ammo == 11 && display.weapon == Weapon::Pistol;
        if (frame == 13) city_verify[340] = display.reserve == 12;
        if (frame == 30) city_verify[341] = display.weapon == Weapon::AK47 && display.ammo == 30 && display.reserve == 34;
        if (frame == 55) city_verify[342] = display.ammo == 27;
        if (frame == 58) city_verify[343] = display.weapon == Weapon::Fists;
        if (frame == 61) city_verify[344] = display.weapon == Weapon::Pistol && display.ammo == 11 && display.reserve == 12;
        if (frame == 65) city_verify[345] = display.weapon == Weapon::AK47 && display.ammo == 27 && display.reserve == 34;
        if (frame == 125) city_verify[346] = display.ammo == 30 && display.reserve == 31;
        if (frame == 345) city_verify[347] = display.weapon == Weapon::Grenade && display.ammo == 63 && !display.reserve;
        if (frame == 416) city_verify[348] = display.weapon == Weapon::Molotov && display.ammo == 63 && !display.reserve;
        if (frame == 449) city_verify[349] = display.weapon == Weapon::RPG && display.ammo == 0 && display.reserve == 4;
        if (frame == 566) {
            city_verify[352] = weapons.testSlot(Weapon::RPG).rounds == 1 && weapons.testSlot(Weapon::RPG).reserve == 3;
            city_verify[353] = weapons.testSlot(Weapon::Uzi).rounds == 31 && weapons.testSlot(Weapon::Uzi).reserve == 32 &&
                               weapons.testSlot(Weapon::Shotgun).rounds == 7 && !weapons.testSlot(Weapon::Shotgun).reserve &&
                               weapons.testSlot(Weapon::Sniper).rounds == 4 && !weapons.testSlot(Weapon::Sniper).reserve &&
                               weapons.testSlot(Weapon::Flame).rounds == 63 && !weapons.testSlot(Weapon::Flame).reserve;
        }
        city_verify[354] = roster.loadErrors();
        if (frame == 558) city_verify[355] = locked != nullptr;
        if (frame == 560) city_verify[356] = traffic.targetHits;
#endif
#ifdef SPAWNS_VERIFY
        if (frame == 65 && (collected & Pickups::Health)) city_verify[343] = display.health;
        if (frame == 115 && (collected & Pickups::Ammo)) city_verify[346] = display.reserve;
        if (frame >= 150 && frame < 215 && motorcycle.variant() != Roster::kNone &&
            authoredVehicle(motorcycle.testPosition())) city_verify[348] = 1;
        if (frame >= 220 && frame < 290 && helicopter.variant() != Roster::kNone &&
            authoredVehicle(helicopter.testPosition())) city_verify[350] = 1;
        if (frame >= 290 && frame < 384 && boat.variant() != Roster::kNone &&
            authoredVehicle(boat.testPosition())) city_verify[352] = 1;
        if (frame >= 290 && frame < 384 && alligator.position()) ++city_verify[356];
        if (frame >= 384 && gatorFaces) ++city_verify[357];
        if ((frame >= 50 && frame < 65) || (frame >= 100 && frame < 115)) {
            const unsigned slot = frame < 65 ? 359 : 360;
            city_verify[slot] = std::max(int(city_verify[slot]), int(pickupDraw.triangles));
        }
        city_verify[358] = roster.loadErrors();
#endif
#ifdef ROSTER_VERIFY
        if (!worldDraw && frame >= 1 && frame <= roster.size() && submitted) ++city_verify[309];
        if (worldDraw) {
            city_verify[311] = city_verify[313] ? std::min(int(city_verify[311]), int(submitted)) : submitted;
            city_verify[312] = std::max(int(city_verify[312]), int(submitted));
            ++city_verify[313];
            city_verify[314] = roster.loadCount();
            city_verify[315] = roster.loadErrors();
            const auto visibleCars = traffic.testVisibleCars(crowd), visiblePeople = traffic.testVisiblePeople(crowd);
            city_verify[316] = std::max(int(city_verify[316]), int(visibleCars));
            city_verify[317] = std::max(int(city_verify[317]), int(visiblePeople));
            if (frame >= 185 && frame < 226 && traffic.driving()) {
                city_verify[319] = 1;
                if (streetDistanceSquared(city.player(), catalogCarStart) > 170 * 170) city_verify[320] = 1;
            }
            if (motorcycle.variant() == testingBike && motorcycle.occupied()) {
                city_verify[321] = 1;
                if (motorcycle.speedKmh() > 3) city_verify[322] = 1;
            }
            if (helicopter.variant() == testingHeli && helicopter.occupied()) {
                city_verify[323] = 1;
                if (!helicopter.landed() && helicopter.altitudeMeters() > 1) city_verify[324] = 1;
            }
            if (boat.variant() == testingBoat && boat.occupied()) {
                city_verify[325] = 1;
                if (boat.speedKmh() > 3) city_verify[326] = 1;
            }
            if (gatorFaces) ++city_verify[327];
            if (trainFaces) ++city_verify[329];
            if (gatorFaces && visibleCars && visiblePeople) ++city_verify[330];
        }
#endif
        city_verify[1] = 4;
        city_verify[5] = frame + 1;
        if (!inspection) {
            city_verify[6] = std::max(int(city_verify[6]), int(submitted));
            city_verify[7] = frame == 0 ? int(submitted) : std::min(int(city_verify[7]), int(submitted));
            city_verify[8] = std::max(int(city_verify[8]), polygons);
            if (GFX_CONTROL & GL_POLY_OVERFLOW) ++city_verify[9];
            city_verify[11] = std::max(int(city_verify[11]), int(crowd.total()));
            city_verify[15] = std::max(int(city_verify[15]), vertices);
            if (submitted < 1200) ++city_verify[16];
            ++city_verify[17];
            city_verify[18] = city.readCount(0);
            city_verify[19] = city.readCount(1);
            city_verify[20] = city.evictionCount(0);
            city_verify[21] = city.streamErrorCount();
            city_verify[22] = city.crossingCount();
            if (background.lod) ++city_verify[23];
            city_verify[24] = traffic.hitCount;
            city_verify[25] = traffic.hijackCount;
            city_verify[26] = std::max(int(city_verify[26]), int(traffic.fleeingDrivers()));
            city_verify[27] = std::max(int(city_verify[27]), int(lift));
            if (traffic.driving()) ++city_verify[28];
            city_verify[41] = std::max(int(city_verify[41]), traffic.speedKmh());
            city_verify[49] = std::max(int(city_verify[49]), int(crowd.carCount));
            city_verify[50] = std::max(int(city_verify[50]), int(crowd.pedestrianCount));
            city_verify[51] = std::max(int(city_verify[51]), int(crowd.driverCount));
            city_verify[52] = std::max(int(city_verify[52]), int(traffic.movingCars));
            city_verify[53] = std::max(int(city_verify[53]), int(traffic.movingPeople));
            city_verify[54] = traffic.driverRespawns;
            city_verify[55] = traffic.civilianRespawns;
            if (crowd.carCount >= 2 && crowd.pedestrianCount >= 2) ++city_verify[56];
            if (charFaces && charFaces < avatar.triangleCount()) ++city_verify[63];
            city_verify[57] = traffic.boardedCount;
            city_verify[58] = traffic.exitCount;
        }
        static StreetPosition exitSpot, reverseStart;
        const auto& p = city.player();
#ifdef HUD_VERIFY
#if defined(LANES_VERIFY)
        city_verify[252] = roads.laneCount();
        if (frame == 270) {
            city_verify[253] = traffic.laneSamples;
            city_verify[254] = traffic.junctionTurns;
            city_verify[255] = traffic.laneChanges;
        }
        if (frame == 288) city_verify[256] = traffic.targetHits && pursuit.level();
        if (frame == 384) city_verify[258] = pursuit.spawns;
        if (frame >= 385 && frame < junctionTestFrame) {
            city_verify[259] = pursuit.completedPasses;
            city_verify[260] = pursuit.routesFound;
            city_verify[262] = city.crossingCount() - initialCrossings;
            city_verify[264] = pursuit.passes;
            city_verify[265] = pursuit.laneChanges;
            if (const auto* cruiser = pursuit.cruiser(); cruiser && pursuit.spawns == testSpawnCount) {
                const int cell = city.testSector(*cruiser);
                if (cell >= 0 && cell != lastCruiserCell && lastCruiserCell >= 0) ++city_verify[261];
                lastCruiserCell = cell;
                city_verify[266] = std::lround(cruiser->x);
                city_verify[267] = std::lround(cruiser->y);
                city_verify[263] = std::lround(std::sqrt(streetDistanceSquared(*cruiser, p)));
                if (frame >= 700 && police.faces) ++city_verify[268];
            }
        }
        if (frame >= junctionTestFrame && city_verify[269]) {
            city_verify[270] = traffic.junctionWaits - initialWaits;
            if (traffic.testClearedJunction(1, testWest)) city_verify[271] = 1;
            if (traffic.testClearedJunction(2, testSouth)) city_verify[272] = 1;
            traffic.testPosition(1, &city_verify[274]);
            traffic.testPosition(2, &city_verify[277]);
        }
#elif defined(CHECKPOINT_VERIFY)
        static StreetPosition crash;
        static unsigned savedWanted = 0, deathReads = 0;
        if (!frame) city_verify[228] = checkpoints.number() == 1 && display.health == 100;
        if (frame == 10) city_verify[229] = display.ammo == 11 && traffic.targetHits == 1;
        if (frame == 44) city_verify[230] = display.reserve == 12;
        if (frame == 45) city_verify[232] = checkpoints.number() == 1;
        if (frame == 63) city_verify[233] = checkpoints.number() == 2;
        if (frame == 220) city_verify[234] = checkpoints.number() == 2;
        if (frame == 264) city_verify[235] = traffic.driving();
        city_verify[236] = std::max(int(city_verify[236]), int(checkpointDraw.triangles));
        if (!display.health && !city_verify[237]) {
            city_verify[237] = frame;
            crash = p;
            savedWanted = pursuit.level();
            deathReads = city.readCount(0) + city.readCount(1);
            city_verify[238] = traffic.driving() && streetDistanceSquared(p, checkpoints.current()) > 6000 * 6000;
        }
        if (city_verify[237] && !city_verify[239] && display.health) {
            city_verify[239] = frame;
            city_verify[240] = display.health == 100 && checkpoints.number() == 2 && !traffic.driving() &&
                               streetDistanceSquared(p, checkpoints.current()) < 330 * 330;
            city_verify[241] = display.ammo == 11 && display.reserve == 12 && display.weapon == Weapon::Pistol;
            const auto* ammo = pickups.nearest(Pickups::Ammo, {});
            city_verify[242] = ammo && ammo->x != 240;
            city_verify[243] = traffic.blocksRoadVehicle(crash, 0);
            city_verify[244] = savedWanted && pursuit.level() == savedWanted;
            city_verify[245] = city.readCount(0) + city.readCount(1) - deathReads;
        }
        if (frame == 720) city_verify[246] = checkpoints.number() == 1 && !display.reserve &&
                                           display.ammo == 12 && streetDistanceSquared(p, checkpoints.current()) < 1;
#elif defined(SUPPLIES_VERIFY)
        if (frame == 8) city_verify[208] = display.ammo == 11 && !display.reserve && recoil == 10;
        if (frame == 20) city_verify[209] = display.ammo == 11 && !display.reserve && action.motion == Motion::Idle;
        if (collected & Pickups::Ammo && !city_verify[210]) city_verify[210] = frame;
        if (frame == 76) city_verify[211] = display.ammo == 11 && display.reserve == 12;
        if (frame == 80) city_verify[212] = action.motion == Motion::Reload && avatar.motion() == Motion::Reload;
        if (frame == 86) city_verify[213] = display.ammo == 11 && display.reserve == 12 && !recoil;
        if (frame == 117) city_verify[214] = display.ammo == 12 && display.reserve == 11 && action.motion == Motion::Idle;
        if (frame == 151) city_verify[215] = display.weapon == Weapon::Fists && action.motion == Motion::Idle &&
                                           display.ammo == 11 && display.reserve == 11;
        if (frame == 160) {
            const auto* health = pickups.nearest(Pickups::Health, p);
            city_verify[216] = display.health == 100 && health && streetDistanceSquared(p, *health) < 1;
        }
        if (frame == 166) city_verify[217] = (collected & Pickups::Health) && display.health == 100;
        if (frame == 174) city_verify[218] = action.motion == Motion::Reload && !display.ammo && display.reserve == 7;
        if (frame == 211) city_verify[219] = display.ammo == 7 && !display.reserve && action.motion == Motion::Idle;
        if (frame == 220) {
            const auto* ammo = pickups.nearest(Pickups::Ammo, p);
            city_verify[220] = display.ammo == 12 && !display.reserve && ammo && ammo->x == 240;
        }
        city_verify[221] = std::max(int(city_verify[221]), int(pickupDraw.triangles));
        if (frame == 264) city_verify[222] = traffic.driving();
        if (frame == 600) city_verify[223] = city.crossingCount();
        if (frame == 85) city_verify[224] = aimFaces;
#elif defined(VITALS_VERIFY)
        if (frame == 4) city_verify[184] = locked && !aiming && display.ammo == HudState::kPistolRounds;
        if (frame == 10) city_verify[197] = display.ammo == 11 && traffic.targetHits == 1 && recoil == 10;
        if (frame == 11) city_verify[198] = display.ammo == 11 && traffic.targetHits == 1 && recoil == 9;
        if (frame == 131) city_verify[199] = !display.ammo && traffic.targetHits == 12 && recoil == 10;
        if (frame == 143) city_verify[200] = !display.ammo && traffic.targetHits == 12 && !recoil;
        if (frame == 147) city_verify[201] = !display.ammo && display.weapon == Weapon::Pistol;
        if (frame == 165) city_verify[202] = display.ammo == 12 && display.health == 100 && !locked;
        if (frame == 175) city_verify[203] = display.ammo == 11 && traffic.targetHits == 12 && !pursuit.level() && recoil == 10;
        if (frame == 264) city_verify[206] = traffic.driving();
        if (frame >= 220 && frame <= 700 && display.health < HudState::kFullHealth) {
            if (!city_verify[204]) {
                city_verify[204] = display.health;
                city_verify[205] = frame;
            }
        }
        if (frame == 701) city_verify[207] = display.ammo == 12 && display.health == 100 && !traffic.driving();
#else
        if (frame == 4) city_verify[184] = locked && display.weapon == Weapon::Fists && !aiming;
        if (frame == 20) city_verify[185] = locked && traffic.hitCount == 1 && !traffic.targetHits && !pursuit.level();
        if (frame == 45) city_verify[186] = !locked;
        if (frame == 66) city_verify[187] = display.weapon == Weapon::Fists;
        if (frame == 70) city_verify[188] = display.weapon == Weapon::Pistol;
        if (frame == 95) city_verify[189] = locked && aiming;
        if (frame == 99) city_verify[190] = traffic.targetHits == 1 && pursuit.level() == 1 && recoil == 10;
        if (frame == 118) city_verify[191] = !locked && display.weapon == Weapon::Pistol &&
                                           recoil == 0 && traffic.targetHits == 1;
        if (frame == 140) city_verify[192] = display.weapon == Weapon::Fists && locked && !aiming;
        if (frame == 218) city_verify[193] = display.weapon == Weapon::Fists && !locked && !pursuit.level();
        city_verify[194] = std::max(int(city_verify[194]), int(aimFaces));
        if (frame == 182) city_verify[196] = !display.menu && display.weapon == Weapon::Fists;
#endif
#endif
#ifdef WANTED_VERIFY
        static StreetPosition lastCruiser;
        static bool lastActive = false;
        static unsigned chaseCrossings = 0, chaseReads = 0;
        if (frame == 36) city_verify[156] = traffic.hitCount && !pursuit.level();
        if (frame == 118) city_verify[157] = traffic.hijackCount && pursuit.level() == 1;
        if (frame == 150) city_verify[158] = !traffic.driving() && pursuit.level() == 1;
        if (frame == 160) city_verify[159] = !pursuit.level() && !pursuit.cruiser();
        if (frame == 204) {
            city_verify[160] = traffic.driving() && pursuit.level() == 1;
            chaseCrossings = city.crossingCount();
            chaseReads = city.readCount(0) + city.readCount(1);
        }
        if (frame == 540) {
            city_verify[161] = city.crossingCount() - chaseCrossings;
            city_verify[162] = city.readCount(0) + city.readCount(1) - chaseReads;
            city_verify[163] = pursuit.level();
        }
        if (frame == 671) city_verify[164] = traffic.driving() && pursuit.level() == 1;
        if (frame == 767) city_verify[165] = traffic.targetHits && pursuit.level() == 1;
        if (frame == 775) city_verify[166] = traffic.targetHits == 1 && pursuit.level() == 1;
        if (frame == 781) city_verify[167] = traffic.targetHits == 2 && pursuit.level() == 2;
        if (const auto* cruiser = pursuit.cruiser()) {
            ++city_verify[168];
            const float step = lastActive ? streetDistanceSquared(*cruiser, lastCruiser) : 0;
            if (step >= 1 && step <= 50 * 50) ++city_verify[169];
            if (step >= 1 && step <= 50 * 50 && frame >= 204 && frame <= 540 && traffic.driving()) {
                ++city_verify[180];
                if (city.crossingCount() > chaseCrossings) ++city_verify[181];
            }
            if (pursuit.closingIn()) ++city_verify[170];
            lastCruiser = *cruiser;
            lastActive = true;
            if (police.faces) {
                ++city_verify[171];
                city_verify[172] = std::max(int(city_verify[172]), int(police.faces));
                if (police.lod) ++city_verify[173];
                if (traffic.driving() && frame >= 204 && frame <= 540) city_verify[174] = frame;
                if (frame >= 782 && frame < 1075) city_verify[175] = frame;
            }
        } else {
            lastActive = false;
        }
        if (pursuit.level()) {
            auto& minimum = city_verify[176];
            minimum = minimum ? std::min(int(minimum), int(submitted)) : int(submitted);
        }
        if (frame == 1103) city_verify[177] = helicopter.occupied() && pursuit.level() == 2;
        if (frame >= 1106 && helicopter.occupied() && !pursuit.level() && !city_verify[178]) city_verify[178] = frame;
#endif
        if (frame == 9) city_verify[36] = !traffic.driving();
        if (frame == 118) city_verify[37] = traffic.driving() && traffic.hijackCount == 1;
        if (frame == 150) city_verify[59] = !traffic.driving() && traffic.exitCount == 1;
        if (frame == 160) city_verify[60] = city.crossingCount();
        if (frame == 204) city_verify[61] = traffic.driving();
        if (frame == 540) {
            city_verify[38] = city.crossingCount() - city_verify[60];
            city_verify[39] = std::lround(p.x);
            city_verify[40] = std::lround(p.y);
        }
        if (frame == 591) {
            city_verify[42] = !traffic.driving();
            exitSpot = p;
        }
        if (frame == 603) city_verify[46] = std::lround(std::hypot(p.x - exitSpot.x, p.y - exitSpot.y));
        if (frame == 671) {
            city_verify[43] = traffic.driving();
            reverseStart = p;
        }
        if (frame == 699) {
            city_verify[44] = std::lround((reverseStart.x - p.x) * std::sin(reverseStart.yaw) +
                                         (reverseStart.y - p.y) * std::cos(reverseStart.yaw));
            city_verify[45] = std::lround((p.yaw - reverseStart.yaw) * 1000);
        }
        if (frame == 727) city_verify[47] = !traffic.driving() && p.x == 0 && p.y == 0;
        if (frame == 742) city_verify[48] = inspection && submitted == avatar.triangleCount();
        city_verify[64] = traffic.targetHits;
        if (frame == 759 && locked) city_verify[65] = std::lround(std::sqrt(streetDistanceSquared(*locked, p)));
        if (frame == 774) city_verify[66] = locked != nullptr;
        if (frame == 790) city_verify[67] = locked == nullptr;
        if (frame == 800) city_verify[68] = locked != nullptr;
        if (frame == 819) city_verify[69] = locked == nullptr;
        if (aimFaces) ++city_verify[70];
        if (recoil >= 8 && aimFaces) ++city_verify[71];
        city_verify[72] = std::max(int(city_verify[72]), int(aimFaces));
        if (frame == 844) city_verify[73] = avatar.motion() == Motion::Run;
        if (frame == 859) city_verify[74] = avatar.motion() == Motion::Walk;
        if (frame == 875) city_verify[75] = avatar.motion() == Motion::Idle;
        if (frame == 598) city_verify[76] = avatar.motion() == Motion::BackRun;
        if (frame >= 912) {
            if (city.swimming()) {
                ++city_verify[78];
                city_verify[79] = std::lround(p.height);
                city_verify[80] = std::max(int(city_verify[80]), int(p.y));
            }
            if (avatar.motion() == Motion::Swim) ++city_verify[81];
            if (avatar.motion() == Motion::SwimIdle) ++city_verify[82];
            if (avatar.motion() == Motion::Climb) ++city_verify[83];
        }
        if (frame == 1080) city_verify[84] = city.crossingCount();
        if (frame == 1091) city_verify[85] = city.swimming() && locked == nullptr;
        if (frame == 1334) {
            city_verify[86] = !city.swimming();
            city_verify[87] = std::lround(p.y);
            city_verify[88] = std::lround(p.height);
        }
        if (frame == 1400) city_verify[90] = city.swimming();
        if (frame == 1565) {
            city_verify[91] = !city.swimming() && p.height > -80;
            city_verify[92] = std::lround(p.x);
            city_verify[93] = std::lround(p.height);
        }
        static unsigned crossingsAtBoard = 0;
        if (frame == 1704) city_verify[95] = city.swimming() && boat.inReach(p);
        if (frame == 1705) {
            city_verify[96] = boat.occupied() && !city.swimming() && avatar.motion() == Motion::Seated;
            crossingsAtBoard = city.crossingCount();
        }
        city_verify[97] = std::max(int(city_verify[97]), int(boatFaces));
        if (frame == 1885) {
            city_verify[98] = std::lround(p.y);
            city_verify[99] = city.crossingCount() - crossingsAtBoard;
            city_verify[107] = std::lround(p.x + 12250);
        }
        if (frame == 1915) city_verify[100] = !boat.occupied() && city.swimming();
        if (frame == 1930) city_verify[101] = boat.occupied();
        if (frame == 1960) city_verify[102] = boat.occupied() && boat.reversing();
        if (frame == 1970) city_verify[103] = !boat.occupied() && city.swimming();
        if (boat.occupied() && !inspection) {
            ++city_verify[104];
            auto& minimum = city_verify[105];
            minimum = minimum ? std::min(int(minimum), int(submitted)) : int(submitted);
            city_verify[106] = std::max(int(city_verify[106]), boat.speedKmh());
        }
#ifdef HELI_VERIFY
        static unsigned flightStartCell = 0, flightReads = 0, flightCrossings = 0;
        if (frame == 243) city_verify[112] = helicopter.inReach(p);
        if (frame == 244) {
            city_verify[113] = helicopter.occupied() && helicopter.landed() && avatar.motion() == Motion::Seated;
            flightStartCell = city.sectorNumber();
            flightCrossings = city.crossingCount();
            flightReads = city.readCount(0) + city.readCount(1);
        }
        if (frame == 375) city_verify[114] = std::lround(p.height);
        if (frame == 389) city_verify[115] = std::lround(p.yaw * 1000);
        if (frame == 400) city_verify[116] = std::lround(p.yaw * 1000);
        if (frame == 646) {
            city_verify[117] = std::lround(p.x);
            city_verify[118] = city.crossingCount() - flightCrossings;
            city_verify[119] = city.readCount(0) + city.readCount(1) - flightReads;
            city_verify[120] = city.sectorNumber() != flightStartCell;
        }
        if (frame == 650) city_verify[121] = helicopter.occupied() && !helicopter.landed();
        if (frame == 725) city_verify[122] = std::lround(p.height);
        if (frame == 861) city_verify[123] = helicopter.occupied() && helicopter.landed();
        if (frame == 862) city_verify[124] = !helicopter.occupied() && !city.swimming();
        if (frame == 880) city_verify[125] = helicopter.occupied();
        if (helicopter.occupied() && !inspection) {
            ++city_verify[126];
            auto& low = city_verify[127];
            low = low ? std::min(int(low), int(submitted)) : int(submitted);
            city_verify[128] = std::max(int(city_verify[128]), int(helicopterFaces));
            if (!helicopter.landed() && background.lod) ++city_verify[129];
        }
#endif
#ifdef BIKE_VERIFY
        static unsigned bikeReads = 0, bikeCrossings = 0;
        if (frame == 2) city_verify[136] = !motorcycle.occupied() && !traffic.driving();
        if (frame == 144) {
            city_verify[137] = motorcycle.inReach(p);
            city_verify[152] = std::lround(p.x);
            city_verify[153] = std::lround(p.y);
        }
        if (frame == 145) {
            city_verify[138] = motorcycle.occupied() && avatar.motion() == Motion::BikeRide;
            bikeReads = city.readCount(0) + city.readCount(1);
            bikeCrossings = city.crossingCount();
        }
        city_verify[139] = std::max(int(city_verify[139]), int(bikeFaces));
        if (frame == 443) {
            city_verify[140] = std::lround(p.x);
            city_verify[141] = city.crossingCount() - bikeCrossings;
            city_verify[142] = city.readCount(0) + city.readCount(1) - bikeReads;
            city_verify[154] = std::lround(p.y);
        }
        if (frame == 482) city_verify[143] = motorcycle.reversing() && avatar.motion() == Motion::BikeReverse;
        city_verify[144] = std::max(int(city_verify[144]), int(std::lround(std::abs(motorcycle.bank()) * 1000)));
        if (frame == 492) city_verify[145] = !motorcycle.occupied() && !city.swimming();
        if (frame == 518) city_verify[146] = motorcycle.occupied();
        if (motorcycle.occupied() && !inspection) {
            auto& minimum = city_verify[147];
            minimum = minimum ? std::min(int(minimum), int(submitted)) : int(submitted);
            city_verify[148] = std::max(int(city_verify[148]), motorcycle.speedKmh());
            ++city_verify[149];
        }
#endif
#endif
        glFlush(0);
        swiWaitForVBlank();
#ifdef CITY_VERIFY
#ifdef CITY_CAPTURE_FRAME
        if (frame == CITY_CAPTURE_FRAME + 1) {
            city_verify[29] = 0;
            city_verify[30] = submitted;
            city_verify[31] = unsigned(avatar.motion());
            city_verify[32] = traffic.driving();
            city_verify[33] = polygons;
            city_verify[34] = background.detail;
            city_verify[35] = background.lod;
            city_verify[62] = (crowd.carCount << 16) | (crowd.pedestrianCount << 8) | crowd.driverCount;
            city_verify[108] = boat.occupied();
            city_verify[109] = boatFaces;
            city_verify[130] = helicopter.occupied() && !helicopter.landed();
            city_verify[131] = helicopterFaces;
            city_verify[150] = motorcycle.occupied();
            city_verify[151] = bikeFaces;
            city_verify[179] = police.faces;
        }
#endif
#endif
        display.submitted = submitted;
        display.polygons = polygons;
        if (frame % 6 == 0 || hudChanged || (pressed & (KEY_A | KEY_X | KEY_Y | KEY_START))) {
            display.target = locked;
            display.ammoPickup = pickups.nearest(Pickups::Ammo, city.player());
            display.healthPickup = pickups.nearest(Pickups::Health, city.player());
            updateMissionHud();
            display.nextCheckpoint = checkpoints.otherNearby(city.player());
            display.reloading = isReload(action.motion);
            display.wanted = pursuit.level();
            const auto travel = travelMode(traffic, boat, helicopter, motorcycle);
            switch (travel) {
                case Travel::Any:
                    break;
                case Travel::Helicopter:
                    std::snprintf(status, sizeof(status), "HELI %d M", helicopter.altitudeMeters());
                    display.prompt = "B UP / Y DOWN";
                    break;
                case Travel::Boat:
                    std::snprintf(status, sizeof(status), "BOAT %d KMH", boat.speedKmh());
                    display.prompt = "X LEAVE BOAT";
                    break;
                case Travel::Bike:
                    std::snprintf(status, sizeof(status), "BIKE %dK %u%%", motorcycle.speedKmh(), motorcycle.health());
                    display.prompt = motorcycle.burning() ? "BIKE ON FIRE  X LEAVE" :
                                     motorcycle.health() ? "X LEAVE MOTORCYCLE" : "BIKE DISABLED  X DISMOUNT";
                    break;
                case Travel::Taxi:
                    std::snprintf(status, sizeof(status), "CAR %dK %u%%", traffic.speedKmh(), traffic.vehicleHealth());
                    display.prompt = traffic.vehicleBurning() ? "CAR ON FIRE  X LEAVE" :
                                     traffic.vehicleHealth() ? "X LEAVE CAR" : "CAR DISABLED  X LEAVE";
                    break;
                case Travel::Foot:
                    if (locked) {
                        const int metres = int(std::sqrt(streetDistanceSquared(city.player(), *locked)) / 100);
                        std::snprintf(status, sizeof(status), locked == pursuit.airTarget() ? "HELI %d M" : "LOCKED %d M", metres);
                    } else if (pursuit.crashPosition()) {
                        std::snprintf(status, sizeof(status), "HELI DOWN");
                    } else {
                        std::snprintf(status, sizeof(status), "%s", city.swimming() ? "SWIMMING" : "ON FOOT");
                    }
                    display.prompt = city.swimming() ?
                        (boat.inReach(city.player()) ? "X BOARD SPEEDBOAT" : "HOLD B TO SWIM FASTER") :
                        helicopter.inReach(city.player()) ? "X BOARD HELICOPTER" :
                        motorcycle.inReach(city.player()) ? "X TAKE DIRT BIKE" : traffic.prompt(city.player());
                    if (!*display.prompt) display.prompt = mission.hint();
                    if (!city.swimming() && display.weapon != Weapon::Fists && !display.ammo) {
                        display.prompt = weapons.canReload() ? "A OR TAP AMMO TO RELOAD" : "OUT OF AMMO  FIND SUPPLIES";
                    }
                    break;
            }
            if (frame < messageUntil) display.prompt = message;
            if (display.reloading) display.prompt = "RELOADING";
            if (!display.health) display.prompt = "RESPAWNING AT DOWNTOWN HOSPITAL";
            if (inspection) display.prompt = catalogHint;
            hud.draw(city, display);
        }
#ifdef HUD_VERIFY
#if defined(SWAT_VERIFY)
        if (pickups.collectedDrop()) {
            const unsigned slot = pickups.collectedWeapon() == Weapon::Uzi ? 1 : 0;
            auto& pixels = hud_verify_pixels[slot];
#elif defined(LOOT_VERIFY)
        if ((city_verify[339] && frame == unsigned(city_verify[339]) + 25) || frame == unsigned(city_verify[343])) {
            auto& pixels = hud_verify_pixels[frame == unsigned(city_verify[343]) ? 1 : 0];
#elif defined(COP_VERIFY)
        if (frame == unsigned(city_verify[336]) || frame == unsigned(city_verify[341])) {
            auto& pixels = hud_verify_pixels[frame == unsigned(city_verify[336]) ? 0 : 1];
#elif defined(FLEET_VERIFY)
        if (frame == 130 || frame == 694) {
            auto& pixels = hud_verify_pixels[frame == 130 ? 0 : 1];
#elif defined(WANTED_CAP_VERIFY)
        if (frame == 80 || frame == 280) {
            auto& pixels = hud_verify_pixels[frame == 80 ? 0 : 1];
#elif defined(WEAPONS_VERIFY)
        if (frame == 34 || frame == 61) {
            auto& pixels = hud_verify_pixels[frame == 34 ? 0 : 1];
#elif defined(MISSION_VERIFY)
        if ((city_verify[283] && frame == unsigned(city_verify[283])) ||
            (city_verify[286] && frame == unsigned(city_verify[286])) ||
            (city_verify[289] && frame == unsigned(city_verify[289]))) {
            auto& pixels = hud_verify_pixels[frame == unsigned(city_verify[283]) ? 0 : 1];
#elif defined(LANES_VERIFY)
        if (frame == 267 || frame == 920) {
            auto& pixels = hud_verify_pixels[frame == 267 ? 0 : 1];
#elif defined(CHECKPOINT_VERIFY)
        if (frame == 64 || (city_verify[239] && frame == unsigned(city_verify[239]))) {
            auto& pixels = hud_verify_pixels[frame == 64 ? 0 : 1];
#elif defined(SUPPLIES_VERIFY)
        if (frame == 89 || frame == 167) {
            auto& pixels = hud_verify_pixels[frame == 89 ? 0 : 1];
#elif defined(VITALS_VERIFY)
        if (frame == 143 || (city_verify[205] && frame == unsigned(city_verify[205]))) {
            auto& pixels = hud_verify_pixels[frame == 143 ? 0 : 1];
#else
        if (frame == 20 || frame == 101) {
            auto& pixels = hud_verify_pixels[frame == 20 ? 0 : 1];
#endif
            std::memcpy(pixels, BG_BMP_RAM_SUB(0), sizeof(pixels));
            DC_FlushRange(pixels, sizeof(pixels));
        }
#endif
        if (recoil) --recoil;
        if (fireWait) --fireWait;
        ++frame;
    }
    return 0;
}
