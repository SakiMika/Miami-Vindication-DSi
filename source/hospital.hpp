#pragma once

#include "roster.hpp"

class Hospital {
public:
    struct DrawPlan {
        const Roster::Model* ambulance = nullptr;
        const Roster::Model* medic = nullptr;
        unsigned faces = 0;
    };

    bool load(const Roster& roster);
    const StreetPosition& arrival() const { return entrance; }
    const StreetPosition& fallback() const { return medic; }
    DrawPlan plan(Roster& roster, const City& city, const StreetCamera& camera, unsigned budget) const;
    void draw(const DrawPlan& plan, const City& city) const;

private:
    StreetPosition entrance, medic, ambulance;
    Roster::Id medicId = Roster::kNone, ambulanceId = Roster::kNone;
};
