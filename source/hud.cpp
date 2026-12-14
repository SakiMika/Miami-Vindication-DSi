#include "hud.hpp"
#include "pursuit.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr int kWidth = 256, kHeight = 192;
constexpr int kMapX = 14, kMapY = 53, kMapW = 124, kMapH = 108;
constexpr int kMenuX = 186, kMenuY = 5, kMenuW = 60, kMenuH = 22;
constexpr int kWeaponX = 151, kWeaponY = 87, kWeaponW = 95, kWeaponH = 85;
constexpr int kAmmoX = 198, kAmmoY = 142, kAmmoW = 47, kAmmoH = 17;
constexpr u16 ink(int r, int g, int b) { return 0x8000 | RGB15(r, g, b); }
constexpr u16 kGround = ink(3, 5, 9), kHeader = ink(5, 8, 13), kPanel = ink(7, 10, 16);
constexpr u16 kEdge = ink(12, 17, 23), kMuted = ink(19, 23, 26), kWhite = ink(29, 30, 31);
constexpr u16 kMint = ink(10, 30, 28), kGold = ink(31, 24, 8), kPolice = ink(31, 10, 8);

using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

u16 blend(u16 dst, u16 src, int opacity) {
    u16 color = 0x8000;
    for (unsigned shift : {0, 5, 10}) {
        const int background = (dst >> shift) & 31, foreground = (src >> shift) & 31;
        color |= ((background * (31 - opacity) + foreground * opacity + 15) / 31) << shift;
    }
    return color;
}

constexpr u8 kGlyphs[][5]{
    {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36}, {0x3e,0x41,0x41,0x41,0x22},
    {0x7f,0x41,0x41,0x22,0x1c}, {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x09,0x01},
    {0x3e,0x41,0x49,0x49,0x7a}, {0x7f,0x08,0x08,0x08,0x7f}, {0x41,0x41,0x7f,0x41,0x41},
    {0x20,0x40,0x41,0x3f,0x01}, {0x7f,0x08,0x14,0x22,0x41}, {0x7f,0x40,0x40,0x40,0x40},
    {0x7f,0x02,0x0c,0x02,0x7f}, {0x7f,0x04,0x08,0x10,0x7f}, {0x3e,0x41,0x41,0x41,0x3e},
    {0x7f,0x09,0x09,0x09,0x06}, {0x3e,0x41,0x51,0x21,0x5e}, {0x7f,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7f,0x01,0x01}, {0x3f,0x40,0x40,0x40,0x3f},
    {0x1f,0x20,0x40,0x20,0x1f}, {0x3f,0x40,0x38,0x40,0x3f}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43},
    {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00}, {0x62,0x51,0x49,0x49,0x46},
    {0x22,0x41,0x49,0x49,0x36}, {0x18,0x14,0x12,0x7f,0x10}, {0x2f,0x49,0x49,0x49,0x31},
    {0x3e,0x49,0x49,0x49,0x32}, {0x01,0x61,0x11,0x09,0x07}, {0x36,0x49,0x49,0x49,0x36},
    {0x26,0x49,0x49,0x49,0x3e},
    {0x20,0x10,0x08,0x04,0x02}, {0x08,0x08,0x08,0x08,0x08}, {0,0x60,0x60,0,0},
    {0x08,0x08,0x3e,0x08,0x08}, {0,0,0x7f,0,0}
};

int glyph(char c) {
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= '0' && c <= '9') return c - '0' + 26;
    constexpr char symbols[] = "/-.+|";
    const char* match = std::strchr(symbols, c);
    return match ? 36 + int(match - symbols) : -1;
}

}  // namespace

bool TouchHud::load() {
    struct Header { char magic[4]; s32 x, y; u16 w, h, size, sea; };
    static_assert(sizeof(Header) == 20);
    Header header{};
    File file(std::fopen("nitro:/city/minimap.bin", "rb"), std::fclose);
    if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
        std::memcmp(header.magic, "MMP3", 4) || !header.w || !header.h ||
        header.w > 1024 || header.h > 1024 || header.size != 200) return false;
    west = header.x;
    south = header.y;
    width = header.w;
    height = header.h;
    step = header.size;
    water = header.sea | 0x8000;
    map.resize(unsigned(width) * height);
    if (std::fread(mapPalette.data(), sizeof(u16), mapPalette.size(), file.get()) != mapPalette.size() ||
        std::fread(map.data(), 1, map.size(), file.get()) != map.size() || std::fgetc(file.get()) != EOF ||
        !loadArt()) return false;
    for (auto& color : mapPalette) color |= 0x8000;

    screen.resize(kWidth * kHeight);
    videoSetModeSub(MODE_5_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    const int bg = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    bitmap = bgGetGfxPtr(bg);
    bgUpdate();
    return true;
}

bool TouchHud::loadArt() {
    File file(std::fopen("nitro:/hud/skin.bin", "rb"), std::fclose);
    char magic[4]{};
    if (!file || std::fread(magic, 1, sizeof(magic), file.get()) != sizeof(magic) ||
        std::memcmp(magic, "MHS4", 4)) return false;
    for (auto& image : art) {
        u16 dimensions[2];
        if (std::fread(dimensions, sizeof(u16), 2, file.get()) != 2 ||
            !dimensions[0] || dimensions[0] > 256 || !dimensions[1] || dimensions[1] > 192) return false;
        image.width = dimensions[0];
        image.height = dimensions[1];
        image.pixels.resize(image.width * image.height);
        if (std::fread(image.pixels.data(), sizeof(u16), image.pixels.size(), file.get()) != image.pixels.size()) {
            return false;
        }
    }
    return sprite(Art::Frame).width >= 16 && sprite(Art::Frame).height >= 16 && std::fgetc(file.get()) == EOF;
}

TouchHud::Button TouchHud::buttonAt(unsigned x, unsigned y) {
    if (x >= kMenuX && x < kMenuX + kMenuW && y >= kMenuY && y < kMenuY + kMenuH) return Button::Menu;
    if (x >= kAmmoX && x < kAmmoX + kAmmoW && y >= kAmmoY && y < kAmmoY + kAmmoH) return Button::Reload;
    if (x >= kWeaponX && x < kWeaponX + kWeaponW && y >= kWeaponY && y < kWeaponY + kWeaponH) return Button::Weapon;
    return Button::None;
}

void TouchHud::rectangle(int x, int y, int w, int h, u16 color) {
    const int left = std::max(0, x), right = std::min(kWidth, x + w);
    for (int row = std::max(0, y); row < std::min(kHeight, y + h); ++row) {
        std::fill_n(screen.data() + row * kWidth + left, std::max(0, right - left), color);
    }
}

void TouchHud::text(int x, int y, const char* value, u16 color, int scale) {
    for (; *value && x + 5 * scale <= kWidth; ++value, x += 6 * scale) {
        const int index = glyph(*value);
        if (index < 0) continue;
        const auto& pixels = kGlyphs[index];
        for (int column = 0; column < 5; ++column) {
            for (int row = 0; row < 7; ++row) {
                if (pixels[column] & (1 << row)) rectangle(x + column * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

void TouchHud::drawArt(Art id, int x, int y, int opacity, int columns) {
    const auto& image = sprite(id);
    const int right = std::min({image.width, kWidth - x, columns});
    for (int row = std::max(0, -y); row < std::min(image.height, kHeight - y); ++row) {
        for (int col = std::max(0, -x); col < right; ++col) {
            const auto color = image.pixels[row * image.width + col];
            if (color & 0x8000) {
                auto& dst = screen[(y + row) * kWidth + x + col];
                dst = opacity == 31 ? color : blend(dst, color, opacity);
            }
        }
    }
}

void TouchHud::drawAmmo(unsigned rounds, unsigned reserve, bool magazine, int right, int y) {
    char label[16];
    const int length = magazine ? std::snprintf(label, sizeof(label), "%u/%u", rounds, reserve) :
                                  std::snprintf(label, sizeof(label), "%u", rounds);
    for (int i = length - 1; i >= 0; --i) {
        const auto digit = label[i] == '/' ? Art::AmmoSlash : i == 0 && !rounds ? Art::EmptyAmmo :
                           static_cast<Art>(static_cast<unsigned>(Art::Ammo0) + (label[i] - '0'));
        right -= sprite(digit).width;
        drawArt(digit, right, y);
        --right;
    }
}

void TouchHud::mapFrame() {
    constexpr int border = 8, w = kMapW + 8, h = kMapH + 7;
    constexpr int x = kMapX - 4, y = kMapY - 4;
    const auto& frame = sprite(Art::Frame);
    const auto stretch = [](int at, int source, int dest) {
        if (at < border) return at;
        if (at >= dest - border) return source - (dest - at);
        return border + (at - border) * (source - 2 * border) / (dest - 2 * border);
    };
    for (int row = 0; row < h; ++row) {
        const int offset = stretch(row, frame.height, h) * frame.width;
        for (int col = 0; col < w; ++col) {
            if (row >= border && row < h - border && col >= border && col < w - border) continue;
            const auto color = frame.pixels[offset + stretch(col, frame.width, w)];
            if (color & 0x8000) screen[(y + row) * kWidth + x + col] = color;
        }
    }
}

void TouchHud::playerArrow(int x, int y, float yaw) {
    constexpr int radius = 10;
    const float cosine = std::cos(yaw), sine = std::sin(yaw);
    const auto& arrow = sprite(Art::Arrow);
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            const int u = std::lround(dx * cosine + dy * sine + (arrow.width - 1) * .5f);
            const int v = std::lround(-dx * sine + dy * cosine + (arrow.height - 1) * .5f);
            if (unsigned(u) >= unsigned(arrow.width) || unsigned(v) >= unsigned(arrow.height)) continue;
            const auto color = arrow.pixels[v * arrow.width + u];
            if (color & 0x8000) screen[(y + dy) * kWidth + x + dx] = color;
        }
    }
}

void TouchHud::minimap(const City& city, const HudState& state) {
    rectangle(10, 38, 132, 134, kPanel);
    rectangle(10, 38, 2, 134, kEdge);
    text(15, 42, "QUICK DELIVERY", kWhite);
    if (state.missionSeconds) {
        char clock[8];
        std::snprintf(clock, sizeof(clock), "%uS", std::min(900u, state.missionSeconds));
        text(state.missionSeconds >= 100 ? 104 : 108, 42, clock, state.missionSeconds <= 10 ? kGold : kMint);
    }
    text(130, 42, "N", kMuted);
    const auto& p = city.player();
    const int centerX = int(std::floor((p.x - west) / step));
    const int centerY = int(std::floor((p.y - south) / step));
    for (int row = 0; row < kMapH; ++row) {
        const int mapY = centerY + kMapH / 2 - row;
        if (mapY < 0 || mapY >= height) {
            rectangle(kMapX, kMapY + row, kMapW, 1, water);
            continue;
        }
        auto* dest = screen.data() + (kMapY + row) * kWidth + kMapX;
        for (int col = 0; col < kMapW; ++col) {
            const int mapX = centerX + col - kMapW / 2;
            dest[col] = mapX < 0 || mapX >= width ? water : mapPalette[map[mapY * width + mapX]];
        }
    }
    const int x = kMapX + kMapW / 2, y = kMapY + kMapH / 2;
    const auto dot = [&](const StreetPosition* point, bool target) {
        if (!point) return;
        const int dx = std::lround((point->x - p.x) / step), dy = std::lround((p.y - point->y) / step);
        if (std::abs(dx) >= kMapW / 2 - 5 || std::abs(dy) >= kMapH / 2 - 5) return;
        if (target) {
            drawArt(Art::Target, x + dx - 4, y + dy - 4);
        } else {
            rectangle(x + dx - 2, y + dy - 2, 5, 5, kGround);
            rectangle(x + dx - 1, y + dy - 1, 3, 3, kPolice);
        }
    };
    const auto labelAt = [&](const StreetPosition* point, const char* label, u16 color) {
        if (!point) return;
        const int dx = std::lround((point->x - p.x) / step), dy = std::lround((p.y - point->y) / step);
        if (std::abs(dx) >= kMapW / 2 - 5 || std::abs(dy) >= kMapH / 2 - 5) return;
        rectangle(x + dx - 3, y + dy - 4, 7, 9, kGround);
        text(x + dx - 2, y + dy - 3, label, color);
    };
    labelAt(state.ammoPickup, "A", kGold);
    labelAt(state.healthPickup, "+", kMint);
    if (state.hospital) {
        const int dx = std::lround((state.hospital->x - p.x) / step), dy = std::lround((p.y - state.hospital->y) / step);
        const auto& icon = sprite(Art::Heart);
        if (std::abs(dx) < (kMapW - icon.width) / 2 - 3 && std::abs(dy) < (kMapH - icon.height) / 2 - 3) {
            drawArt(Art::Heart, x + dx - icon.width / 2, y + dy - icon.height / 2);
        }
    }
    labelAt(state.nextCheckpoint, "C", kGold);
    labelAt(state.checkpoint, "C", kMint);
    if (state.pursuit) {
        for (unsigned i = 0; i < state.pursuit->level(); ++i) {
            const auto* officer = state.pursuit->officer(i);
            dot(officer ? officer : state.pursuit->cruiser(i), false);
        }
        for (unsigned i = Pursuit::kAirTeamStart; i < Pursuit::kOfficerSlots; ++i) dot(state.pursuit->officer(i), false);
        labelAt(state.pursuit->airTarget(), "H", kPolice);
        for (unsigned i = 0; i < Roadblocks::kMax; ++i) labelAt(state.pursuit->roadblock(i), "X", kPolice);
    }
    dot(state.target, true);
    playerArrow(x, y, p.yaw);
    if (state.objective) {
        const float dx = (state.objective->x - p.x) / step, dy = (p.y - state.objective->y) / step;
        const float scale = std::max({1.0f, std::abs(dx) / (kMapW / 2 - 10), std::abs(dy) / (kMapH / 2 - 10)});
        drawArt(Art::MissionFlag, x + std::lround(dx / scale) - 5, y + std::lround(dy / scale) - 7);
    }
    mapFrame();
    char area[20];
    std::snprintf(area, sizeof(area), "AREA %02u-%02u", 1 + city.sectorNumber() % city.sectorColumns(),
                  1 + city.sectorNumber() / city.sectorColumns());
    text(15, 165, area, kMuted);
    if (!state.missionSaveAvailable) text(79, 165, "RAM", kGold);
    char checkpointLabel[16];
    std::snprintf(checkpointLabel, sizeof(checkpointLabel), "CP %u", state.checkpointNumber);
    text(104, 165, checkpointLabel, kMint);
}

void TouchHud::draw(const City& city, const HudState& state) {
    std::fill(screen.begin(), screen.end(), kGround);
    rectangle(0, 0, 256, 32, kHeader);
    drawArt(Art::Skyline, 105, 0, 12);
    rectangle(0, 31, 256, 1, kEdge);
    text(10, 9, "MIAMI", kMint, 2);
    text(75, 13, "STREET VIEW", kMuted);
    rectangle(kMenuX, kMenuY, kMenuW, kMenuH, kEdge);
    rectangle(kMenuX + 1, kMenuY + 1, kMenuW - 2, kMenuH - 2, kPanel);
    const char* button = state.menu ? "RESUME" : "MENU";
    text(kMenuX + (kMenuW - 6 * int(std::strlen(button))) / 2, kMenuY + 7, button, kWhite);

    if (state.menu || state.inspection) {
        rectangle(10, 40, 236, 132, kPanel);
        text(19, 48, state.inspection ? "MODEL CATALOG" : "CONTROLS", kMint);
        if (state.inspection) {
            char index[16];
            std::snprintf(index, sizeof(index), "%u/%u", state.catalogIndex, state.catalogCount);
            text(193, 48, index, kMuted);
            text(19, 65, state.catalogName, kWhite);
            text(19, 83, "L/R MODEL   Y CATEGORY", kWhite);
            text(19, 101, "D-PAD ROTATE   A/B ZOOM", kWhite);
            text(19, 119, state.catalogAction, kGold);
            text(19, 135, "SELECT RETURN TO STREET", kMuted);
        } else {
            text(19, 66, "D-PAD MOVE / STEER   B RUN", kWhite);
            text(19, 81, "A ATTACK   Y LOCK / RELEASE", kWhite);
            text(19, 96, "X VEHICLE   L+R JUMP", kWhite);
            text(19, 111, "HELICOPTER  B UP / Y DOWN", kWhite);
            text(19, 126, "START RETRY / RESET   SELECT VIEWER", kWhite);
        }
        char metrics[64];
        std::snprintf(metrics, sizeof(metrics), "%u TRI / %d GPU  %u/%u CACHE", state.submitted, state.polygons,
                      city.residentCount(0), city.residentCount(1));
        text(19, 153, metrics, kMuted);
    } else {
        minimap(city, state);
        rectangle(151, 38, 95, 43, kPanel);
        drawArt(Art::HealthBar, 157, 42, 9);
        drawArt(Art::HealthBar, 157, 42, 31,
                sprite(Art::HealthBar).width * state.health / HudState::kFullHealth);
        drawArt(Art::Heart, 229, 40, state.health ? 31 : 9);
        text(154, 56, "WANTED", state.wanted ? kGold : kMuted);
        const int shieldWidth = sprite(Art::Shield).width;
        const int shieldsLeft = 245 - int(Pursuit::kMaxLevel) * (shieldWidth + 1) + 1;
        for (unsigned i = 0; i < Pursuit::kMaxLevel; ++i) {
            drawArt(Art::Shield, shieldsLeft + int(i) * (shieldWidth + 1), 55, i < state.wanted ? 31 : 8);
        }
        text(159, 69, state.status, kWhite);

        rectangle(kWeaponX, kWeaponY, kWeaponW, kWeaponH, kMint);
        rectangle(kWeaponX + 1, kWeaponY + 1, kWeaponW - 2, kWeaponH - 2, kPanel);
        const auto& spec = weaponSpec(state.weapon);
        text(159, 94, spec.name, kMint);
        const bool fists = state.weapon == Weapon::Fists;
        const auto weapon = fists ? Art::Fists : state.weapon == Weapon::Pistol ? Art::Pistol :
                             Art(unsigned(Art::AK47) + unsigned(state.weapon) - unsigned(Weapon::AK47));
        drawArt(weapon, kWeaponX + (kWeaponW - sprite(weapon).width) / 2, 103 + (39 - sprite(weapon).height) / 2);
        const bool canReload = !fists && state.reserve && state.ammo < spec.capacity;
        if (!fists) {
            if (canReload) rectangle(kAmmoX, kAmmoY, kAmmoW, kAmmoH, kEdge);
            drawAmmo(state.ammo, state.reserve, spec.capacity != 0, 240, 146);
        }
        text(156, 161, state.reloading ? "RELOADING" : canReload ? "TAP AMMO RELOAD" : "TAP TO SWITCH",
             state.reloading ? kGold : kMuted);
    }
    rectangle(0, 177, 256, 15, kHeader);
    text(10, 181, state.menu ? "TAP RESUME TO CONTINUE" : state.prompt, kWhite);
    text(226, 181, state.twl ? "TWL" : "NTR", kMint);
    DC_FlushRange(screen.data(), screen.size() * sizeof(u16));
    dmaCopyWords(2, screen.data(), bitmap, screen.size() * sizeof(u16));
}
