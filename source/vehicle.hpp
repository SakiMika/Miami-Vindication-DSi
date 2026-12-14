#pragma once

#include <array>
#include <vector>

#include "city.hpp"
#include "mesh.hpp"

struct Blast;

struct TexturedMesh {
    unsigned triangles = 0;
    int texture = 0;
    std::vector<u32> commands;

    bool readGeometry(FILE* file, int id);
    void draw() const;
};

bool loadIndexedVehicleTexture(FILE* file, int id, unsigned width, unsigned height, unsigned colors);

class Vehicle {
public:
    enum class Fire { None, Smoke, Burning, Blast };
    static constexpr unsigned kBurnFrames = 90;
    Vehicle() = default;
    explicit Vehicle(const StreetPosition& at) : position(at) {}

    float drive(City& city, unsigned held, RoadVehicle type = RoadVehicle::Car);
    bool advance(const City& city, float speed, float yaw, RoadVehicle type = RoadVehicle::Car);
    bool overlaps(const StreetPosition& point, float padding) const;
    bool inReach(const StreetPosition& pedestrian) const;
    int speedKmh() const;
    void damageFromBlast(const City& city, const Blast& blast);
    void damageFromImpact(float impact);
    void damage(unsigned amount);
    bool updateFire();
    Fire fire() const;
    bool burning() const { return disabled() && fireAge < kBurnFrames; }
    unsigned blastAge() const { return fireAge - kBurnFrames; }
    unsigned health() const { return integrity; }
    bool disabled() const { return !integrity; }
    float speedScale() const { return .40f + .60f * integrity / 100; }
    u16 tint() const {
        const unsigned light = 14 + 17 * integrity / 100;
        return RGB15(light, light, light);
    }

    StreetPosition position;
    float speed = 0, steering = 0, roll = 0;

private:
    unsigned integrity = 100;
    unsigned fireAge = 0;
};

class VehicleModel {
public:
    static constexpr unsigned kTextureBytes = 9216;
    static constexpr unsigned kPoliceTextureBytes = 5120;
    enum class Skin { Taxi, Police };
    bool load(Skin skin = Skin::Taxi);
    unsigned triangleCount(bool lod) const;
    void draw(const Vehicle& car, int originX, int originY, unsigned id, bool lod, bool tintedGlass) const;

private:
    bool loadPart(FILE* file, int id, unsigned width, unsigned height, unsigned colors,
                  std::array<TexturedMesh, 2>& levels, std::array<TexturedMesh, 2>* glass = nullptr);
    std::array<TexturedMesh, 2> bodies, tires;
    std::array<TexturedMesh, 2> windows;
    std::array<coast::Point, 4> wheels{};
};
