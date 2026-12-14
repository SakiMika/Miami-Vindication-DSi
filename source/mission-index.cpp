#include "mission-index.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
constexpr unsigned kStringIndexMask = 0xfff;
constexpr unsigned kStringBankShift = 12;

struct Bank {
    unsigned id;
    const char* file;
};
constexpr Bank kChapterOne{0x5, "ch1.english"};
constexpr Bank kBanks[]{
    {0x4, "ch2.english"}, kChapterOne, {0x7, "ch3.english"},
    {0x8, "ch4.english"}, {0x9, "ch5.english"}, {0xa, "chx.english"}, {0xc, "chr.english"},
};

File openFile(const char* directory, const char* name) {
    const auto path = std::string(directory) + "/" + name;
    return File(std::fopen(path.c_str(), "rb"), std::fclose);
}

bool printable(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](unsigned char ch) { return ch >= 32 && ch <= 126; });
}

bool readMap(FILE* file, std::vector<MissionIndex::Entry>& entries) {
    std::uint32_t count;
    if (std::fread(&count, sizeof(count), 1, file) != 1 || count == 0 || count > 512) return false;
    entries.resize(count);
    for (auto& entry : entries) {
        std::uint32_t fields[4], metadata[7];
        if (std::fread(fields, sizeof(fields), 1, file) != 1) return false;
        const auto contactLength = fields[3];
        if (fields[2] > 0xffff ||
            contactLength >= sizeof(entry.contact) ||
            std::fread(entry.contact, 1, contactLength, file) != contactLength ||
            !printable({entry.contact, contactLength}) ||
            std::fread(metadata, sizeof(metadata), 1, file) != 1 || metadata[5] > 0xffff) return false;
        entry.reference = fields[0];
        entry.group = fields[1];
        entry.titleKey = metadata[5];
        entry.goalKey = fields[2];
    }
    // The Android v1.0.6 file ends with a two-byte zero terminator.
    return std::fgetc(file) == 0 && std::fgetc(file) == 0 && std::fgetc(file) == EOF && !std::ferror(file);
}

unsigned read16(const char* data) {
    return static_cast<unsigned char>(data[0]) | (static_cast<unsigned char>(data[1]) << 8);
}

struct StringBank {
    std::vector<char> data;
    std::vector<std::string_view> strings;

    bool load(const char* directory, const Bank& bank) {
        auto file = openFile(directory, bank.file);
        if (!file || std::fseek(file.get(), 0, SEEK_END) != 0) return false;
        const auto size = std::ftell(file.get());
        if (size < 2 || size > 65536 || std::fseek(file.get(), 0, SEEK_SET) != 0) return false;
        data.resize(static_cast<unsigned>(size));
        if (std::fread(data.data(), 1, data.size(), file.get()) != data.size()) return false;

        const auto count = read16(data.data());
        if (count > kStringIndexMask + 1) return false;
        strings.resize(count);
        unsigned offset = 2;
        for (auto& value : strings) {
            if (data.size() - offset < 2) return false;
            const auto length = read16(data.data() + offset);
            offset += 2;
            if (length > data.size() - offset) return false;
            value = {data.data() + offset, length};
            offset += length;
        }
        return offset == data.size();
    }

    std::string_view text(unsigned key) const {
        const auto index = key & kStringIndexMask;
        return index < strings.size() ? strings[index] : std::string_view{};
    }
};

void readTitles(const char* directory, const Bank& bank, std::vector<MissionIndex::Entry>& entries) {
    StringBank strings;
    if (!strings.load(directory, bank)) return;
    for (auto& entry : entries) {
        if ((entry.titleKey >> kStringBankShift) != bank.id) continue;
        const auto title = strings.text(entry.titleKey);
        if (title.size() < sizeof(entry.title) && printable(title)) {
            std::copy(title.begin(), title.end(), entry.title);
        }
    }
}

}  // namespace

void MissionIndex::load(const char* directory) {
    if (result != State::Unread) return;
    const auto file = openFile(directory, "Missions.gmap");
    if (!file) {
        result = State::Missing;
        return;
    }
    if (!readMap(file.get(), entries)) {
        entries.clear();
        result = State::Invalid;
        return;
    }
    for (const auto& bank : kBanks) readTitles(directory, bank, entries);
    result = State::Ready;
}

void MissionIndex::loadOpening(const char* directory) {
    if (!opening.empty()) return;
    const auto index = openFile(directory, "opening.idx");
    struct Header { char magic[4]; std::uint16_t title, lines; };
    struct Entry { std::uint16_t key; std::uint8_t kind, reserved; };
    static_assert(sizeof(Header) == 8 && sizeof(Entry) == 4);
    Header header{};
    if (!index || std::fread(&header, sizeof(header), 1, index.get()) != 1 ||
        std::memcmp(header.magic, "MOP1", 4) || !header.lines || header.lines > 64 ||
        (header.title >> kStringBankShift) != kChapterOne.id) return;
    StringBank strings, speakers;
    if (!strings.load(directory, kChapterOne) || !speakers.load(directory, {kChapterOne.id, "ch1.character"})) return;
    const auto title = strings.text(header.title);
    if (title.empty() || title.size() > 38 || !printable(title)) return;

    using Kind = OpeningLine::Kind;
    std::vector<OpeningLine> lines;
    lines.reserve(header.lines);
    bool reachedGoal = false;
    for (unsigned i = 0; i < header.lines; ++i) {
        Entry entry{};
        if (std::fread(&entry, sizeof(entry), 1, index.get()) != 1 || entry.reserved ||
            entry.kind > unsigned(Kind::OpeningObjective) || (entry.key >> kStringBankShift) != kChapterOne.id) return;
        const auto kind = Kind(entry.kind);
        if ((reachedGoal && kind != Kind::Objective) || (!reachedGoal && kind == Kind::Objective)) return;
        if (kind == Kind::Goal) reachedGoal = true;
        const auto text = strings.text(entry.key);
        if (text.empty() || text.size() > 192 || !printable(text)) return;
        OpeningLine line{kind, entry.key, {}, {}};
        if (kind == Kind::Dialogue) {
            const auto speaker = speakers.text(entry.key);
            if (speaker.empty() || speaker.size() > 24 || !printable(speaker)) return;
            line.speaker = speaker;
        }
        // These two control markers delimit highlighted text in the Android string bank.
        for (unsigned at = 0; at < text.size(); ++at) {
            if (text[at] == '\\' && at + 1 < text.size() && (text[at + 1] == '0' || text[at + 1] == '1')) ++at;
            else line.text += text[at];
        }
        if (line.text.empty()) return;
        lines.push_back(std::move(line));
    }
    if (!reachedGoal || lines.front().kind != Kind::Dialogue || lines.back().kind != Kind::Objective ||
        std::fgetc(index.get()) != EOF || std::ferror(index.get())) return;
    firstMissionTitle = title;
    opening.swap(lines);
}

void MissionIndex::loadScripts(const char* directory) {
    if (scriptResult != State::Unread || result != State::Ready) return;
    const auto index = openFile(directory, "scripts.idx");
    const auto raw = openFile(directory, "allscripts_pyarray.bin");
    if (!index || !raw) {
        scriptResult = State::Missing;
        return;
    }
    scriptResult = State::Invalid;
    struct Header { char magic[4]; std::uint32_t size; std::uint16_t rows, keys; };
    static_assert(sizeof(Header) == 12 && sizeof(Script) == 8 && sizeof(Objective) == 8);
    Header header{};
    if (std::fread(&header, sizeof(header), 1, index.get()) != 1 || std::memcmp(header.magic, "MSI1", 4) ||
        header.rows != entries.size() || header.keys < header.rows || header.keys > 4096 ||
        header.size < 12 || header.size > 1024 * 1024 || std::fseek(raw.get(), 0, SEEK_END) != 0 ||
        std::ftell(raw.get()) != long(header.size)) return;

    std::vector<Script> rows(header.rows);
    std::vector<Objective> keys(header.keys);
    if (std::fread(rows.data(), sizeof(Script), rows.size(), index.get()) != rows.size() ||
        std::fread(keys.data(), sizeof(Objective), keys.size(), index.get()) != keys.size() ||
        std::fgetc(index.get()) != EOF || std::ferror(index.get())) return;
    unsigned used = 0;
    for (unsigned i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.offset < 4 || row.offset > header.size - 8 ||
            row.first != used || !row.count || used + row.count > keys.size() ||
            keys[used].key != entries[i].goalKey) return;
        for (unsigned j = 0; j < row.count; ++j) {
            const auto& key = keys[used + j];
            if (key.reserved || (key.offset != kNoReference &&
                (key.offset < row.offset || key.offset > header.size - 8))) return;
        }
        used += row.count;
    }
    if (used != keys.size()) return;
    scripts.swap(rows);
    objectives.swap(keys);
    byteCount = header.size;
    scriptResult = State::Ready;
}

void MissionIndex::loadCommands(const char* directory, unsigned row) {
    if (scriptResult != State::Ready || row >= scripts.size() || row == commandRow) return;
    commandRow = kNoReference;
    commands.clear();
    const auto& source = scripts[row];
    std::uint32_t end = byteCount;
    for (const auto& other : scripts) {
        if (other.offset > source.offset) end = std::min(end, other.offset);
    }
    // Read the inspected range once. The next anchor bounds the scan but does
    // not identify the end of an original script record.
    std::vector<unsigned char> bytes(end - source.offset);
    if (readBytes(directory, source.offset, bytes.data(), bytes.size()) != bytes.size()) return;
    std::vector<unsigned> starts{source.offset};
    for (unsigned i = 0; i < source.count; ++i) {
        const auto offset = objective(row, i).offset;
        if (offset != kNoReference && offset < end) starts.push_back(offset);
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    commands = decodeScriptCommands(bytes, source.offset, starts);
    if (!commands.empty()) commandRow = row;
}

unsigned MissionIndex::commandAt(unsigned offset) const {
    const auto match = std::lower_bound(commands.begin(), commands.end(), offset,
                                        [](const ScriptCommand& command, unsigned target) { return command.offset < target; });
    return match != commands.end() && match->offset == offset ? unsigned(match - commands.begin()) : 0;
}

unsigned MissionIndex::readBytes(const char* directory, unsigned offset, unsigned char* data, unsigned count) const {
    if (scriptResult != State::Ready || offset >= byteCount) return 0;
    const auto file = openFile(directory, "allscripts_pyarray.bin");
    if (!file || std::fseek(file.get(), offset, SEEK_SET) != 0) return 0;
    return std::fread(data, 1, std::min(count, byteCount - offset), file.get());
}

std::string MissionIndex::readObjectiveText(const char* directory, unsigned key) const {
    for (const auto& bank : kBanks) {
        if (bank.id != (key >> kStringBankShift)) continue;
        StringBank strings;
        if (!strings.load(directory, bank)) return {};
        const auto value = strings.text(key);
        if (printable(value)) return std::string(value);
    }
    return {};
}
