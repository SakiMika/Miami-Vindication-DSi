#pragma once

#include "mesh.hpp"

#include <cstdint>
#include <vector>

namespace coast {

constexpr unsigned kModelTriangleLimit = 1550;

enum class ModelStatus { Ready, ReadFailed, Unsupported, Damaged, OverBudget };

struct LocalModel {
    std::vector<Mesh> parts;
    unsigned triangles = 0;
};

ModelStatus loadBdae(const char* fileName, LocalModel& output);
const char* modelStatusText(ModelStatus status);

}  // namespace coast
