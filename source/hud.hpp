#pragma once

#include "weapons.hpp"

class MissionIndex;
class Pursuit;

struct HudState {
    enum class MissionPanel { List, Objectives, Commands, Bytecode };
    enum class TitleChoice { NewGame, Missions };
    static constexpr unsigned kFullHealth = 100;
#ifdef VITALS_VERIFY
    static constexpr unsigned kPistolRounds = 12;
#endif
    Weapon weapon = Weapon::Fists;
    bool menu = false, inspection = false, twl = false;
    bool titleMenu = false;
    TitleChoice titleChoice = TitleChoice::NewGame;
    const StreetPosition* target = nullptr;
    const Pursuit* pursuit = nullptr;
    const StreetPosition* ammoPickup = nullptr;
    const StreetPosition* healthPickup = nullptr;
    const StreetPosition* hospital = nullptr;
    const MissionIndex* missionIndex = nullptr;
    const MissionIndex* opening = nullptr;
    unsigned openingPage = 0;
    MissionPanel missionPanel = MissionPanel::List;
    const char* status = "";
    const char* prompt = "";
    const char* catalogName = "";
    const char* catalogAction = "";
    unsigned catalogIndex = 0, catalogCount = 0;
    unsigned missionSelection = 0, missionObjective = 0, missionCommand = 0, missionOffset = 0;
    unsigned wanted = 0, submitted = 0;
    unsigned health = kFullHealth, ammo = 0, reserve = 0;
    bool reloading = false;
    int polygons = 0;
};

class TouchHud {
public:
    enum class Button { None, Menu, Weapon, Reload, MissionIndex, NewGame };

    bool load();
    static Button buttonAt(unsigned x, unsigned y, bool menu);
    static Button titleButtonAt(unsigned x, unsigned y);
    void draw(const City& city, const HudState& state);

private:
    enum class Art {
        Fists, Pistol, Shield, Arrow, Frame, Target, Skyline, Heart, HealthBar,
        Ammo0, Ammo1, Ammo2, Ammo3, Ammo4, Ammo5, Ammo6, Ammo7, Ammo8, Ammo9,
        AmmoSlash, EmptyAmmo, AK47, Uzi, Shotgun, Sniper, Flame, Grenade, Molotov, RPG, Count
    };
    struct Sprite {
        int width = 0, height = 0;
        std::vector<u16> pixels;
    };

    bool loadArt();
    void rectangle(int x, int y, int width, int height, u16 color);
    void text(int x, int y, const char* value, u16 color, int scale = 1);
    void drawArt(Art id, int x, int y, int opacity = 31, int columns = 256);
    void drawAmmo(unsigned rounds, unsigned reserve, bool magazine, int right, int y);
    void mapFrame();
    void playerArrow(int x, int y, float yaw);
    void minimap(const City& city, const HudState& state);
    void drawTitle(const HudState& state);
    void drawOpening(const HudState& state);
    void drawMissionIndex(const HudState& state);
    void drawMissionDetails(const HudState& state);
    void drawMissionCommand(const HudState& state);
    void present();
    const Sprite& sprite(Art id) const { return art[static_cast<unsigned>(id)]; }

    std::array<Sprite, static_cast<unsigned>(Art::Count)> art;
    std::array<u16, 256> mapPalette{};
    std::vector<u8> map;
    std::vector<u16> screen;
    u16* bitmap = nullptr;
    u16 water = 0;
    int west = 0, south = 0, width = 0, height = 0, step = 0;
};
