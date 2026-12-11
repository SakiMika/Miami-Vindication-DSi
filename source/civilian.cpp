#include "civilian.hpp"

#include <cmath>

bool CivilianModel::Mesh::load(FILE* file, unsigned poses) {
    u16 faces;
    if (std::fread(&faces, sizeof(faces), 1, file) != 1 || !faces || faces > 112) return false;
    triangles = faces;
    std::vector<u32> uv(3 * faces);
    if (std::fread(uv.data(), sizeof(u32), uv.size(), file) != uv.size()) return false;

    const unsigned size = 3 + 11 * faces;
    lists.resize(size * poses);
    for (unsigned i = 0; i < poses; ++i) {
        auto* out = lists.data() + size * i;
        *out++ = size - 1;
        *out++ = FIFO_COMMAND_PACK(FIFO_BEGIN, FIFO_NOP, FIFO_NOP, FIFO_NOP);
        *out++ = GL_TRIANGLES;
        const auto emit = [&](unsigned index) {
            u16 point[3];
            if (std::fread(point, sizeof(u16), 3, file) != 3) return false;
            *out++ = uv[index];
            *out++ = point[0] | (u32(point[1]) << 16);
            *out++ = point[2];
            return true;
        };
        for (unsigned f = 0; f < faces; ++f) {
            *out++ = FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_TEX_COORD, FIFO_VERTEX16);
            if (!emit(3 * f) || !emit(3 * f + 1)) return false;
            *out++ = FIFO_COMMAND_PACK(FIFO_TEX_COORD, FIFO_VERTEX16, FIFO_NOP, FIFO_NOP);
            if (!emit(3 * f + 2)) return false;
        }
    }
    return true;
}

bool CivilianModel::load(FILE* file) {
    u16 flags;
    alignas(4) std::array<u16, 256> palette{};
    alignas(4) std::array<u8, 2048> pixels{};
    if (std::fread(&flags, sizeof(flags), 1, file) != 1 || flags > 1 ||
        std::fread(palette.data(), sizeof(u16), palette.size(), file) != palette.size() ||
        std::fread(pixels.data(), 1, pixels.size(), file) != pixels.size() || !glGenTextures(1, &texture)) return false;
    glBindTexture(GL_TEXTURE_2D, texture);
    if (!glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB256, TEXTURE_SIZE_64, TEXTURE_SIZE_32, 0,
                      TEXGEN_OFF | (flags ? GL_TEXTURE_COLOR0_TRANSPARENT : 0), pixels.data())) return false;
    glColorTableEXT(GL_TEXTURE_2D, 0, palette.size(), 0, 0, palette.data());
    return levels[0].load(file, kIdlePose + 1) && levels[1].load(file, kIdlePose + 1) && seated.load(file, 1);
}

void CivilianModel::drawPose(const StreetPosition& p, int originX, int originY, const u32* list) const {
    constexpr float units = 4096.0f / 3200.0f;
    glPushMatrix();
    glTranslatef32(std::lround((p.x - originX) * units), std::lround((p.height + 2) * units),
                   std::lround((originY - p.y) * units));
    glRotateYi(int(-p.yaw * (DEGREES_IN_CIRCLE / 6.283185307f)));
    glColor(RGB15(31, 31, 31));
    glPolyFmt(POLY_ALPHA(31) | POLY_ID(56) | POLY_CULL_NONE);
    glBindTexture(GL_TEXTURE_2D, texture);
    glCallList(list);
    glPopMatrix(1);
}

void CivilianModel::draw(const StreetPosition& p, int originX, int originY, bool lod, unsigned pose) const {
    drawPose(p, originX, originY, levels[lod].pose(pose));
}

void CivilianModel::drawDriver(const StreetPosition& p, int originX, int originY) const {
    drawPose(p, originX, originY, seated.pose(0));
}
