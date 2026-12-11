#pragma once

#include "city.hpp"

enum class Weapon { Fists, Pistol };

struct HudState {
    static constexpr unsigned kFullHealth = 100, kPistolRounds = 12;
    Weapon weapon = Weapon::Fists;
    bool menu = false, inspection = false, twl = false;
    const StreetPosition* target = nullptr;
    const StreetPosition* police = nullptr;
    const char* status = "";
    const char* prompt = "";
    unsigned wanted = 0, submitted = 0;
    unsigned health = kFullHealth, ammo = kPistolRounds;
    int polygons = 0;
};

class TouchHud {
public:
    enum class Button { None, Menu, Weapon };

    bool load();
    static Button buttonAt(unsigned x, unsigned y);
    void draw(const City& city, const HudState& state);

private:
    enum class Art {
        Fists, Pistol, Shield, Arrow, Frame, Target, Skyline, Heart, HealthBar,
        Ammo0, Ammo1, Ammo2, Ammo3, Ammo4, Ammo5, Ammo6, Ammo7, Ammo8, Ammo9,
        AmmoSlash, EmptyAmmo, Count
    };
    struct Sprite {
        int width = 0, height = 0;
        std::vector<u16> pixels;
    };

    bool loadArt();
    void rectangle(int x, int y, int width, int height, u16 color);
    void text(int x, int y, const char* value, u16 color, int scale = 1);
    void drawArt(Art id, int x, int y, int opacity = 31, int columns = 256);
    void drawAmmo(unsigned rounds, int right, int y);
    void mapFrame();
    void playerArrow(int x, int y, float yaw);
    void minimap(const City& city, const HudState& state);
    const Sprite& sprite(Art id) const { return art[static_cast<unsigned>(id)]; }

    std::array<Sprite, static_cast<unsigned>(Art::Count)> art;
    std::array<u16, 256> mapPalette{};
    std::vector<u8> map;
    std::vector<u16> screen;
    u16* bitmap = nullptr;
    u16 water = 0;
    int west = 0, south = 0, width = 0, height = 0, step = 0;
};
