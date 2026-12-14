#include "blast.hpp"

#include <algorithm>
#include <cmath>

unsigned Blast::damage(const City& city, StreetPosition target, unsigned peak) const {
    auto origin = center;
    origin.height += 70;
    const float heightDelta = target.height - origin.height;
    const float squared = streetDistanceSquared(origin, target) + heightDelta * heightDelta;
    if (!peak || squared >= radius * radius || city.projectileBlocked(origin, target)) return 0;
    return std::max(1l, std::lround(peak * (1.0f - std::sqrt(squared) / radius)));
}
