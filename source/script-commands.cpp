#include "script-commands.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

namespace {

struct Format {
    unsigned opcode;
    const char* name;
    const char* fields;
    const char* labels[7];
};

// Inspector labels describe observed operands. They are not game API names.
// i: signed 32-bit, k: text key, b: boolean byte, s: sized string, f: float.
constexpr Format kFormats[]{
    {0x00, "ENTITY PAIR", "iss", {"MODE", "ENTITY 1", "ENTITY 2"}},
    {0x02, "ENTITY FLAGS", "bbs", {"FLAG 1", "FLAG 2", "ENTITY"}},
    {0x03, "MARKER 03", "", {}},
    {0x05, "ENTITY FLAG", "bs", {"FLAG", "ENTITY"}},
    {0x06, "MARKER 06", "", {}},
    {0x0f, "ENTITY PAIR", "ss", {"ENTITY 1", "ENTITY 2"}},
    {0x18, "ENTITY PAIR FLAGS", "bbss", {"FLAG 1", "FLAG 2", "ENTITY 1", "ENTITY 2"}},
    {0x19, "ENTITY FLAG", "bs", {"FLAG", "ENTITY"}},
    {0x1a, "MARKER AND ENTITY", "ss", {"MARKER", "ENTITY"}},
    {0x1c, "ENTITY ANIMATION REF", "iifs", {"ANIM ID", "MODE", "SCALE", "ENTITY"}},
    {0x1d, "ENTITY WITH TWO VALUES", "iis", {"VALUE 1", "VALUE 2", "ENTITY"}},
    {0x1e, "ENTITY STATE REF", "is", {"STATE", "ENTITY"}},
    {0x1f, "ENTITY STATE VALUES", "isi", {"STATE", "ENTITY", "VALUE"}},
    {0x21, "ENTITY TIMING VALUES", "iis", {"VALUE 1", "VALUE 2", "ENTITY"}},
    {0x22, "TIMED TEXT AND TARGET", "iks", {"DURATION", "TEXT KEY", "TARGET"}},
    {0x27, "TARGET AND ENTITY", "ss", {"TARGET", "ENTITY"}},
    {0x45, "ENTITY PAIR", "ss", {"ENTITY 1", "ENTITY 2"}},
    {0x46, "ENTITY REF", "s", {"ENTITY"}},
    {0x47, "ENTITY REF", "s", {"ENTITY"}},
    {0x4a, "ENTITY FLAG", "bs", {"FLAG", "ENTITY"}},
    {0x4b, "ENTITY FLAGS", "bbs", {"FLAG 1", "FLAG 2", "ENTITY"}},
    {0x4c, "ENTITY REF", "s", {"ENTITY"}},
    {0x4d, "MARKER WITH ENTITY FLAG", "sbs", {"MARKER", "FLAG", "ENTITY"}},
    {0x4e, "ENTITY VALUE", "is", {"VALUE", "ENTITY"}},
    {0x4f, "ENTITY PAIR", "ss", {"ENTITY 1", "ENTITY 2"}},
    {0x51, "VEHICLE REF", "s", {"VEHICLE"}},
    {0x52, "ENTITY FLAG", "bs", {"FLAG", "ENTITY"}},
    {0x54, "SCENE TIMING VALUE", "i", {"DURATION"}},
    {0x55, "CAMERA TARGET", "ssi", {"CAMERA", "TARGET", "DURATION"}},
    {0x57, "SCENE FLAG", "b", {"FLAG"}},
    {0x58, "BEGIN SCENE", "b", {"FLAG"}},
    {0x59, "END SCENE", "", {}},
    {0x5a, "TRANSITION TIMING A", "i", {"DURATION"}},
    {0x5b, "TRANSITION TIMING B", "i", {"DURATION"}},
    {0x5d, "DIALOGUE TEXT REF", "iisiiki", {"VALUE 1", "VALUE 2", "SPEAKER", "VALUE 3", "VALUE 4", "TEXT KEY", "DURATION"}},
    {0x5e, "MARKER 5E", "", {}},
    {0x5f, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x60, "TARGET VALUE", "is", {"VALUE", "TARGET"}},
    {0x62, "SCRIPT FLAG AND VALUE", "bi", {"FLAG", "VALUE"}},
    {0x63, "MISSION ROW", "i", {"ROW INDEX"}},
    {0x64, "MARKER 64", "", {}},
    {0x65, "MISSION TEXT REF", "k", {"TEXT KEY"}},
    {0x66, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x68, "ENTITY REF", "s", {"ENTITY"}},
    {0x69, "ENTITY AT MARKER", "ssb", {"MARKER", "ENTITY", "FLAG"}},
    {0x6a, "ENTITY DESTINATION", "ss", {"DESTINATION", "ENTITY"}},
    {0x6b, "ENTITY REF", "s", {"ENTITY"}},
    {0x6c, "ENTITY VALUE", "is", {"VALUE", "ENTITY"}},
    {0x6d, "MARKER 6D", "", {}},
    {0x6e, "ENTITY REF", "s", {"ENTITY"}},
    {0x71, "TIMED TARGET FLAG", "bis", {"FLAG", "DURATION", "TARGET"}},
    {0x73, "ENTITY TEXT REF", "ks", {"TEXT KEY", "ENTITY"}},
    {0x76, "ENTITY WITH TWO VALUES", "iis", {"VALUE 1", "VALUE 2", "ENTITY"}},
    {0x77, "ENTITY PATH REF", "bss", {"FLAG", "PATH", "ENTITY"}},
    {0x7a, "ENTITY REF", "s", {"ENTITY"}},
    {0x7c, "MARKER 7C", "", {}},
    {0x7d, "MARKER 7D", "", {}},
    {0x7e, "ENTITY VALUE", "is", {"VALUE", "ENTITY"}},
    {0x80, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x81, "MARKER 81", "", {}},
    {0x82, "MARKER 82", "", {}},
    {0x86, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x87, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x89, "MARKER 89", "", {}},
    {0x8a, "TIMING VALUE", "i", {"DURATION"}},
    {0x8b, "MARKER 8B", "", {}},
    {0x8c, "WAIT DURATION", "i", {"DURATION"}},
    {0x8e, "CHECKPOINT REF", "si", {"CHECKPOINT", "VALUE"}},
    {0x90, "ENTITY GROUP", "sssss", {"ENTITY 1", "ENTITY 2", "ENTITY 3", "ENTITY 4", "ENTITY 5"}},
    {0x91, "ENTITY REF", "s", {"ENTITY"}},
    {0x92, "VEHICLE REF", "s", {"VEHICLE"}},
    {0x93, "SCRIPT FLAG AND VALUE", "bi", {"FLAG", "VALUE"}},
    {0x94, "SCRIPT FLAG AND VALUES", "bii", {"FLAG", "VALUE 1", "VALUE 2"}},
    {0x95, "SCENE SETTINGS", "ii", {"VALUE 1", "VALUE 2"}},
    {0x96, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x99, "SCRIPT FLAG", "b", {"FLAG"}},
    {0x9a, "ENTITY FLAG", "bs", {"FLAG", "ENTITY"}},
    {0x9b, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x9c, "SCRIPT VALUE", "i", {"VALUE"}},
    {0x9d, "SCENE FLAG", "b", {"FLAG"}},
    {0x9f, "PATH REF", "s", {"PATH"}},
    {0xa0, "ENTITY PATH LINK", "ss", {"ENTITY", "PATH"}},
    {0xa2, "SCRIPT VALUE", "i", {"VALUE"}},
    {0xa3, "MARKER A3", "", {}},
    {0xa4, "TWO TEXT REFERENCES", "kk", {"BODY KEY", "TITLE KEY"}},
    {0xa5, "TUTORIAL TEXT REF", "kk", {"BODY KEY", "TITLE KEY"}},
    {0xa6, "SCRIPT VALUES", "ii", {"VALUE 1", "VALUE 2"}},
};

struct Reader {
    const std::vector<unsigned char>& bytes;
    unsigned cursor, end;

    bool word(std::uint32_t& out) {
        if (end - cursor < 4) return false;
        const auto* p = &bytes[cursor];
        out = std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) |
              (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
        cursor += 4;
        return true;
    }

    bool operand(char type, std::string& out, unsigned& textKey) {
        if (type == 'b') {
            if (cursor == end || bytes[cursor] > 1) return false;
            out = bytes[cursor++] ? "TRUE" : "FALSE";
            return true;
        }
        std::uint32_t raw;
        if (!word(raw)) return false;
        if (type == 's') {
            if (raw > 96 || raw > end - cursor) return false;
            const auto first = bytes.begin() + cursor;
            if (!std::all_of(first, first + raw, [](unsigned char c) { return c >= 32 && c < 127; })) return false;
            out.assign(first, first + raw);
            cursor += raw;
            if (out.empty()) out = "-";
            return true;
        }

        char label[24];
        if (type == 'f') {
            float value;
            static_assert(sizeof(value) == sizeof(raw));
            std::memcpy(&value, &raw, sizeof(value));
            if (!std::isfinite(value) || std::abs(value) > 10000.0f) return false;
            std::snprintf(label, sizeof(label), "%.5g", double(value));
        } else if (type == 'k' && raw <= 0xffff) {
            if (textKey == ScriptCommand::kNoText) textKey = raw;
            std::snprintf(label, sizeof(label), "%04X", unsigned(raw));
        } else {
            if (type == 'k' && raw < 0xfffffffc) return false;
            std::snprintf(label, sizeof(label), "%ld", long(static_cast<std::int32_t>(raw)));
        }
        out = label;
        return true;
    }
};

}  // namespace

std::vector<ScriptCommand> decodeScriptCommands(const std::vector<unsigned char>& bytes, unsigned origin,
                                                const std::vector<unsigned>& starts) {
    std::vector<ScriptCommand> result;
    const unsigned end = origin + bytes.size();
    for (unsigned i = 0; i < starts.size(); ++i) {
        const auto start = starts[i];
        const auto limit = i + 1 < starts.size() ? starts[i + 1] : end;
        if (start < origin || start >= limit || limit > end) continue;
        Reader reader{bytes, start - origin, limit - origin};
        while (reader.cursor < reader.end) {
            const auto offset = origin + reader.cursor;
            std::uint32_t opcode;
            if (!reader.word(opcode)) break;
            const auto* format = std::lower_bound(std::begin(kFormats), std::end(kFormats), opcode,
                                                  [](const Format& f, unsigned id) { return f.opcode < id; });
            if (format == std::end(kFormats) || format->opcode != opcode) {
                result.push_back({offset, opcode, "UNDECODED OPCODE", ScriptCommand::kNoText, {}});
                break;
            }
            ScriptCommand command{offset, opcode, format->name, ScriptCommand::kNoText, {}};
            bool valid = true;
            for (unsigned field = 0; format->fields[field]; ++field) {
                std::string value;
                if (!reader.operand(format->fields[field], value, command.textKey)) {
                    valid = false;
                    break;
                }
                command.arguments.push_back({format->labels[field], std::move(value)});
            }
            if (!valid) {
                result.push_back({offset, opcode, "UNDECODED OPERANDS", ScriptCommand::kNoText, {}});
                break;
            }
            result.push_back(std::move(command));
        }
    }
    return result;
}
