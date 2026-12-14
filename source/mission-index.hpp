#pragma once

#include "script-commands.hpp"

#include <cstdint>
#include <string>
#include <vector>

class MissionIndex {
public:
    enum class State { Unread, Missing, Invalid, Ready };
    static constexpr unsigned kRowsPerPage = 8;
    static constexpr unsigned kHexColumns = 8;
    static constexpr const char* kDirectory = "nitro:/mission-index";
    static constexpr std::uint32_t kNoReference = 0xffffffff;

    struct Entry {
        std::uint32_t reference = 0, group = 0, titleKey = 0, goalKey = 0;
        char contact[17]{};
        char title[40]{};
    };

    struct Script {
        std::uint32_t offset;
        std::uint16_t first, count;
    };
    struct Objective {
        std::uint32_t offset;
        std::uint16_t key, reserved;
    };
    struct OpeningLine {
        enum class Kind : std::uint8_t { Dialogue, Caption, Goal, Objective, OpeningObjective };
        Kind kind;
        std::uint16_t key;
        std::string speaker, text;
    };

    void load(const char* directory);
    void loadScripts(const char* directory);
    void loadOpening(const char* directory);
    void loadCommands(const char* directory, unsigned row);
    unsigned readBytes(const char* directory, unsigned offset, unsigned char* data, unsigned count) const;
    std::string readObjectiveText(const char* directory, unsigned key) const;
    State state() const { return result; }
    State scriptState() const { return scriptResult; }
    unsigned size() const { return entries.size(); }
    const Entry& entry(unsigned index) const { return entries[index]; }
    const Script& script(unsigned index) const { return scripts[index]; }
    const Objective& objective(unsigned row, unsigned index) const { return objectives[scripts[row].first + index]; }
    unsigned scriptSize() const { return byteCount; }
    unsigned commandCount() const { return commands.size(); }
    const ScriptCommand& command(unsigned index) const { return commands[index]; }
    unsigned commandAt(unsigned offset) const;
    unsigned openingCount() const { return opening.size(); }
    const OpeningLine& openingLine(unsigned page) const { return opening[page]; }
    const std::string& openingTitle() const { return firstMissionTitle; }

private:
    State result = State::Unread, scriptResult = State::Unread;
    std::vector<Entry> entries;
    std::vector<Script> scripts;
    std::vector<Objective> objectives;
    std::vector<ScriptCommand> commands;
    std::vector<OpeningLine> opening;
    std::string firstMissionTitle;
    unsigned commandRow = kNoReference;
    unsigned byteCount = 0;
};
