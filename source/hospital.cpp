#include "hospital.hpp"

#include <cstring>

bool Hospital::load(const Roster& roster) {
    struct Packed { s32 x, y; s16 z, yaw; };
    static_assert(sizeof(Packed) == 12);
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen("nitro:/city/hospital.bin", "rb"), std::fclose);
    char magic[4];
    Packed data[3];
    if (!file || std::fread(magic, 1, 4, file.get()) != 4 || std::memcmp(magic, "MHP1", 4) ||
        std::fread(data, sizeof(Packed), 3, file.get()) != 3 || std::fgetc(file.get()) != EOF) return false;
    StreetPosition* locations[]{&entrance, &medic, &ambulance};
    for (unsigned i = 0; i < 3; ++i) {
        const auto& pos = data[i];
        if (pos.yaw < 0 || pos.yaw >= 360) return false;
        *locations[i] = {float(pos.x), float(pos.y), float(pos.z), pos.yaw * .01745329252f};
    }
    for (unsigned i = 0; i < roster.size(); ++i) {
        const auto& model = roster.entry(i);
        if (model.kind == Roster::Kind::Car && !std::strcmp(model.name, "car_ambulance")) ambulanceId = i;
        if (model.kind == Roster::Kind::Person && !std::strcmp(model.name, "char_paramedic")) medicId = i;
    }
    return medicId != Roster::kNone && ambulanceId != Roster::kNone;
}

Hospital::DrawPlan Hospital::plan(Roster& roster, const City& city, const StreetCamera& camera, unsigned budget) const {
    DrawPlan result;
    if (city.collisionReady(ambulance) && streetVisible(camera, ambulance, 360, 3600)) {
        const auto* van = roster.get(ambulanceId, true);
        if (van && van->faces(true) <= budget) {
            result.ambulance = van;
            result.faces += van->faces(true);
        }
    }
    if (city.collisionReady(medic) && streetVisible(camera, medic, 150, 2500)) {
        const auto* person = roster.get(medicId, true);
        if (person && person->faces(true) <= budget - result.faces) {
            result.medic = person;
            result.faces += person->faces(true);
        }
    }
    return result;
}

void Hospital::draw(const DrawPlan& plan, const City& city) const {
    if (plan.ambulance) plan.ambulance->draw(ambulance, city.renderOriginX(), city.renderOriginY(), 53, true);
    if (plan.medic) plan.medic->draw(medic, city.renderOriginX(), city.renderOriginY(), 54, true, 28);
}
