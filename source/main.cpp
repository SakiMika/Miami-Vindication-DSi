#include <nds.h>
#include <filesystem.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "avatar.hpp"
#include "boat.hpp"
#include "city.hpp"
#include "helicopter.hpp"
#include "hud.hpp"
#include "motorcycle.hpp"
#include "pursuit.hpp"
#include "traffic.hpp"

#ifdef CITY_VERIFY
extern "C" {
volatile s32 city_verify[208] = {0x4d424b31};
#ifdef HUD_VERIFY
alignas(4) u16 hud_verify_pixels[2][256 * 192]{};
#endif
}
#endif

namespace {

constexpr float kPi = 3.14159265f;
constexpr unsigned kPolygonBudget = 1560;
constexpr unsigned kMarkerFaces = 2;
constexpr unsigned kWakeFaces = 8;

enum class Travel { Foot, Taxi, Boat, Helicopter, Bike };

Travel travelMode(const Traffic& traffic, const Boat& boat, const Helicopter& helicopter,
                  const Motorcycle& motorcycle) {
    if (helicopter.occupied()) return Travel::Helicopter;
    if (boat.occupied()) return Travel::Boat;
    if (motorcycle.occupied()) return Travel::Bike;
    if (traffic.driving()) return Travel::Taxi;
    return Travel::Foot;
}

void drawTargetMarker(const StreetPosition& target, const StreetCamera& camera, int originX, int originY) {
    constexpr float units = 4096.0f / 3200.0f;
    glPushMatrix();
    glTranslatef32(std::lround((target.x - originX) * units), std::lround((target.height + 222) * units),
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

    void input(unsigned held, unsigned pressed) {
        if (pressed & KEY_START) *this = {};
        if (pressed & KEY_Y) part = (part + 1) % 3;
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

    unsigned draw(const Avatar& avatar) const {
        glLoadIdentity();
        glTranslatef32(0, 0, floattof32(-distance));
        glRotateXi(int(pitch * DEGREES_IN_CIRCLE / (2 * kPi)));
        glRotateYi(int(yaw * DEGREES_IN_CIRCLE / (2 * kPi)));
        return avatar.drawInspection(part);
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
#ifdef CITY_VERIFY
    vramSetBankD(VRAM_D_LCD);
#endif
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
    Avatar avatar;
    Traffic traffic;
    Boat boat;
    Helicopter helicopter;
    Motorcycle motorcycle;
    Pursuit pursuit;
    static TouchHud hud;
    const bool mounted = mountRom(argc, argv);
    const bool cityReady = mounted && city.loadTextures(Traffic::kTextureBytes + Avatar::kSidearmTextureBytes +
                                                        Boat::kTextureBytes + Helicopter::kTextureBytes +
                                                        Motorcycle::kTextureBytes + VehicleModel::kPoliceTextureBytes) &&
                           city.load();
    const bool avatarReady = cityReady && avatar.load();
    const bool trafficReady = avatarReady && traffic.load();
    const bool boatReady = trafficReady && boat.load();
    const bool helicopterReady = boatReady && helicopter.load();
    const bool motorcycleReady = helicopterReady && motorcycle.load();
    const bool pursuitReady = motorcycleReady && pursuit.load();
    const bool hudReady = pursuitReady && hud.load();
    if (trafficReady) traffic.reset(city);
#ifdef CITY_VERIFY
    city_verify[1] = hudReady ? 3 : (!mounted ? 10 : !cityReady ? 11 : !avatarReady ? 12 :
                                       !trafficReady ? 13 : !boatReady ? 14 : !helicopterReady ? 15 :
                                       !motorcycleReady ? 16 : !pursuitReady ? 17 : 18);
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
                !avatarReady ? "Could not load the character." :
                !trafficReady ? "Could not load street traffic." :
                !boatReady ? "Could not load the speedboat." :
                !helicopterReady ? "Could not load the helicopter." :
                !motorcycleReady ? "Could not load the motorcycle." :
                !pursuitReady ? "Could not load the police car." : "Could not load HUD assets.");
        while (pmMainLoop()) swiWaitForVBlank();
        return 1;
    }

    Viewer viewer;
    FootAction action;
    StreetPosition climbStart;
    unsigned recoil = 0;
    HudState display;
    display.twl = twl;
    char status[16] = "ON FOOT";
    display.status = status;
    bool& inspection = display.inspection;
    float facing = city.player().yaw;
    unsigned frame = 0;
    hud.draw(city, display);
    while (pmMainLoop()) {
        scanKeys();
        unsigned held = keysHeld(), pressed = keysDown();
        touchPosition touch{};
        if (pressed & KEY_TOUCH) touchRead(&touch);
#ifdef CITY_VERIFY
#if defined(HUD_VERIFY)
#ifdef VITALS_VERIFY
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
        bool hudChanged = false;
        if (pressed & KEY_SELECT) {
            inspection = !inspection;
            display.menu = false;
            traffic.clearTarget();
            recoil = 0;
            setViewMode(inspection);
            hudChanged = true;
        }
        if (pressed & KEY_TOUCH) {
            const auto button = hud.buttonAt(touch.px, touch.py);
            if (button == TouchHud::Button::Menu) {
                display.menu = !display.menu;
                hudChanged = true;
            } else if (button == TouchHud::Button::Weapon && !display.menu && !inspection) {
                display.weapon = display.weapon == Weapon::Fists ? Weapon::Pistol : Weapon::Fists;
                recoil = 0;
                hudChanged = true;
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
        if (!display.health && !inspection && !(pressed & KEY_START)) {
            display.prompt = "OUT OF HEALTH  START RESET";
            swiWaitForVBlank();
            if (hudChanged) hud.draw(city, display);
            continue;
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
        Pursuit::DrawPlan police;
        const StreetPosition* locked = nullptr;
        StreetPosition character = city.player();
        if (inspection) {
            viewer.input(held, pressed);
            submitted = viewer.draw(avatar);
        } else {
            if (pressed & KEY_START) {
                if (!city.reset()) {
                    iprintf("\x1b[5;1H Could not reload the start.");
                    while (pmMainLoop()) swiWaitForVBlank();
                    return 1;
                }
                traffic.reset(city);
                boat.reset();
                helicopter.reset();
                motorcycle.reset();
                pursuit.reset();
                avatar.reset();
                action = {};
                recoil = 0;
                display.weapon = Weapon::Fists;
                display.health = HudState::kFullHealth;
                display.ammo = HudState::kPistolRounds;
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
                if (!wasSwimming) {
                    action.input(held, display.weapon == Weapon::Pistol ? pressed & ~KEY_A : pressed);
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
                    if (display.weapon == Weapon::Pistol && action.motion == Motion::Idle &&
                        (pressed & KEY_A) && !recoil && display.ammo) {
                        --display.ammo;
                        if (traffic.hitTarget(city)) pursuit.report(city.player());
                        recoil = 10;
                    }
                    unsigned strafe = 0;
                    if (held & KEY_LEFT) strafe |= KEY_L;
                    if (held & KEY_RIGHT) strafe |= KEY_R;
                    held = (held & ~(KEY_LEFT | KEY_RIGHT)) | strafe;
                }
                const StreetPosition previous = city.player();
                const Motion requested = motionForKeys(held);
                const float step = wasSwimming ? avatar.step(Motion::Swim) * ((held & KEY_B) ? .96f : .62f) :
                                   action.motion == Motion::Punch ? 0 : avatar.step(requested);
                city.input(held, step);
                if (!wasSwimming && !city.swimming() &&
                    (traffic.blocksOnFoot(city.player()) || pursuit.blocksOnFoot(city.player()) ||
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
                }
                charFaces = avatar.worldTriangleCount();
            }
            if (impact >= 18) {
                const unsigned damage = std::lround(impact - 5);
                display.health -= std::min(display.health, damage);
                hudChanged = true;
            }
            city.streamStep();
            traffic.update(city);
            locked = traffic.target(city.player());
            const bool aerial = piloting && !helicopter.landed();
            const auto camera = piloting ? city.chaseCamera(1150, 665, 0, 120) :
                                boating ? city.chaseCamera(1000, 465, 0, 65) :
                                riding ? city.chaseCamera(495, 243, 0, 105) :
                                driving ? city.chaseCamera(675, 310) :
                                locked ? city.chaseCamera(425, 238, -150) :
                                city.swimming() ? city.chaseCamera(365, 160, 0, 19) : city.chaseCamera();
            pursuit.update(city, traffic, camera, !aerial && !boating && !city.swimming());
            const bool marker = locked && streetVisible(camera, *locked, 210, 3100);
            const bool onVehicle = driving || boating || piloting || riding;
            aiming = locked && display.weapon == Weapon::Pistol && !onVehicle &&
                     !city.swimming() && action.motion == Motion::Idle;
            aimFaces = (marker ? kMarkerFaces : 0) +
                       (aiming ? avatar.sidearmFaces() + (recoil >= 8 ? Avatar::kFlashFaces : 0) : 0);
            const bool boatWake = boating && boat.moving();
            const unsigned wakeFaces = city.swimming() || boatWake ? kWakeFaces : 0;
            boatFaces = boat.visible(city, camera) ? boat.triangleCount() : 0;
            helicopterFaces = helicopter.visible(city, camera) ? helicopter.triangleCount() : 0;
            bikeFaces = motorcycle.visible(city, camera) ? motorcycle.triangleCount() : 0;
            const unsigned otherFaces = aimFaces + wakeFaces + boatFaces + helicopterFaces + bikeFaces;
            const unsigned policeRoom = std::max(0, int(kPolygonBudget) -
                                                    int(charFaces + otherFaces + traffic.drivenFaces()));
            police = pursuit.plan(camera, policeRoom);
            const unsigned effects = otherFaces + police.faces;
            const auto crowdBudget = [&] (unsigned reserve) {
                return unsigned(std::max(0, int(kPolygonBudget) - int(charFaces + effects + reserve)));
            };
            crowd = traffic.plan(camera, crowdBudget(onVehicle ? 640 : 500));
            const bool dense = !onVehicle &&
                               (crowd.total() >= 285 || boatFaces + helicopterFaces + bikeFaces + police.faces > 400);
            const bool avatarLod = boating || piloting || riding || dense;
            if (dense) {
                charFaces = avatar.worldTriangleCount(true);
                crowd = traffic.plan(camera, crowdBudget(700));
            }
            background = city.draw(camera, kPolygonBudget - charFaces - effects - crowd.total(), aerial);
            traffic.draw(crowd, city.renderOriginX(), city.renderOriginY());
            pursuit.draw(police, city.renderOriginX(), city.renderOriginY());
            if (boatFaces) boat.draw(city.renderOriginX(), city.renderOriginY(), frame);
            if (helicopterFaces) helicopter.draw(city.renderOriginX(), city.renderOriginY());
            if (bikeFaces) motorcycle.draw(city.renderOriginX(), city.renderOriginY());
            if (boatWake) {
                const auto wake = boat.wake();
                drawWaterWake(wake, wake.yaw, 1.67f, frame, city.renderOriginX(), city.renderOriginY());
            } else if (wakeFaces) {
                drawWaterWake(city.player(), facing, avatar.motion() == Motion::Swim ? 1.07f : .72f,
                              frame, city.renderOriginX(), city.renderOriginY());
            }
            if (charFaces) {
                avatar.drawWorld(character.x - city.renderOriginX(), character.y - city.renderOriginY(),
                                 character.height, facing, lift, avatarLod, aiming, recoil,
                                 riding ? motorcycle.bank() : 0);
            }
            if (marker) drawTargetMarker(*locked, camera, city.renderOriginX(), city.renderOriginY());
            submitted = background.total() + charFaces + crowd.total() + effects;
        }

        while (GFX_BUSY) {}
        int polygons, vertices;
        glGetInt(GL_GET_POLYGON_RAM_COUNT, &polygons);
        glGetInt(GL_GET_VERTEX_RAM_COUNT, &vertices);
#ifdef CITY_VERIFY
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
#ifdef VITALS_VERIFY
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
        if (frame == CITY_CAPTURE_FRAME) REG_DISPCAPCNT = DCAP_BANK(3) | DCAP_ENABLE | DCAP_SIZE(3);
        if (frame == CITY_CAPTURE_FRAME + 1) {
            city_verify[29] = !(REG_DISPCAPCNT & DCAP_ENABLE);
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
        display.submitted = submitted;
        display.polygons = polygons;
        if (frame % 6 == 0 || hudChanged || (pressed & (KEY_A | KEY_X | KEY_Y | KEY_START))) {
            display.target = locked;
            display.police = pursuit.cruiser();
            display.wanted = pursuit.level();
            const auto travel = travelMode(traffic, boat, helicopter, motorcycle);
            switch (travel) {
                case Travel::Helicopter:
                    std::snprintf(status, sizeof(status), "HELI %d M", helicopter.altitudeMeters());
                    display.prompt = "B UP / Y DOWN";
                    break;
                case Travel::Boat:
                    std::snprintf(status, sizeof(status), "BOAT %d KMH", boat.speedKmh());
                    display.prompt = "X LEAVE SPEEDBOAT";
                    break;
                case Travel::Bike:
                    std::snprintf(status, sizeof(status), "BIKE %d KMH", motorcycle.speedKmh());
                    display.prompt = "X LEAVE DIRT BIKE";
                    break;
                case Travel::Taxi:
                    std::snprintf(status, sizeof(status), "TAXI %d KMH", traffic.speedKmh());
                    display.prompt = "X LEAVE TAXI";
                    break;
                case Travel::Foot:
                    if (locked) {
                        const int metres = int(std::sqrt(streetDistanceSquared(city.player(), *locked)) / 100);
                        std::snprintf(status, sizeof(status), "LOCKED %d M", metres);
                    } else {
                        std::snprintf(status, sizeof(status), "%s", city.swimming() ? "SWIMMING" : "ON FOOT");
                    }
                    display.prompt = city.swimming() ?
                        (boat.inReach(city.player()) ? "X BOARD SPEEDBOAT" : "HOLD B TO SWIM FASTER") :
                        helicopter.inReach(city.player()) ? "X BOARD HELICOPTER" :
                        motorcycle.inReach(city.player()) ? "X TAKE DIRT BIKE" : traffic.prompt(city.player());
                    if (!*display.prompt) display.prompt = display.weapon == Weapon::Fists ?
                        "A PUNCH  /  Y LOCK" : "Y LOCK  /  A FIRE";
                    if (!city.swimming() && display.weapon == Weapon::Pistol && !display.ammo) {
                        display.prompt = "OUT OF AMMO";
                    }
                    break;
            }
            if (!display.health) display.prompt = "OUT OF HEALTH  START RESET";
            if (inspection) display.prompt = "SELECT RETURN TO STREET";
            hud.draw(city, display);
        }
#ifdef HUD_VERIFY
#ifdef VITALS_VERIFY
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
        ++frame;
    }
    return 0;
}
