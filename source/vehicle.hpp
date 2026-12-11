#pragma once

#include <array>
#include <vector>

#include "city.hpp"
#include "mesh.hpp"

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
    float drive(City& city, unsigned held, RoadVehicle type = RoadVehicle::Car);
    bool advance(const City& city, float speed, float yaw, RoadVehicle type = RoadVehicle::Car);
    bool overlaps(const StreetPosition& point, float padding) const;
    bool inReach(const StreetPosition& pedestrian) const;
    int speedKmh() const;

    StreetPosition position;
    float speed = 0, steering = 0, roll = 0;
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
