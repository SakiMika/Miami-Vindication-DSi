#include "mission.hpp"

#include <fat.h>
#include <dirent.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

#if defined(MISSION_VERIFY) || defined(ROSTER_VERIFY) || defined(CAMPAIGN_VERIFY)
extern "C" volatile s32 city_verify[];
#endif

namespace {
using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

bool mounted(const char* path) {
    auto* directory = opendir(path);
    return directory && closedir(directory) == 0;
}

volatile bool storageProbeFinished = false;

int probeStorage(void*) {
    const bool initialized = fatInit(8, false);
    storageProbeFinished = true;
    return initialized;
}

bool mountStorage() {
    // Keep boot bounded when a launcher reports a slot without responding media.
    static Thread probe;
    alignas(8) static u8 stack[8192];
    threadPrepare(&probe, probeStorage, nullptr, stack + sizeof(stack), MAIN_THREAD_PRIO + 2);
    threadAttachLocalStorage(&probe, nullptr);
    threadStart(&probe);
    for (unsigned i = 0; i < 90 && !storageProbeFinished; ++i) threadWaitForVBlank();
    return storageProbeFinished && threadJoin(&probe);
}

u32 hash(const void* data, size_t count, u32 previous = 2166136261u) {
    const auto* bytes = static_cast<const u8*>(data);
    for (size_t i = 0; i < count; ++i) previous = (previous ^ bytes[i]) * 16777619u;
    return previous;
}

bool newer(u32 a, u32 b) { return a != b && a - b < 0x80000000u; }

template <size_t N> bool validText(const char (&value)[N]) {
    if (!value[0] || value[N - 1]) return false;
    for (const char* c = value; *c; ++c) if (*c < 32 || *c > 126) return false;
    return true;
}
}

bool DeliveryMission::Target::valid() const {
    if (reserved[0] || reserved[1] || reserved[2]) return false;
    if (checkpoint || !radius) return checkpoint <= Checkpoints::kCount && !x && !y && !height && !radius;
    return x >= -300000 && x <= 300000 && y >= -300000 && y <= 300000 &&
           height >= -15000 && height <= 25000 && radius >= 60 && radius <= 3500;
}

bool DeliveryMission::load() {
    struct Header { char magic[4]; u16 missions, steps; u32 fingerprint; };
    static_assert(sizeof(Header) == 12);
    const File file(std::fopen("nitro:/missions/campaign.bin", "rb"), std::fclose);
    Header header{};
    if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 ||
        std::memcmp(header.magic, "MCM1", 4) || !header.missions || header.missions > 512 ||
        !header.steps || header.steps > 4096) return false;
    missions.resize(header.missions);
    steps.resize(header.steps);
    if (std::fread(missions.data(), sizeof(Mission), missions.size(), file.get()) != missions.size() ||
        std::fread(steps.data(), sizeof(Step), steps.size(), file.get()) != steps.size() ||
        std::fgetc(file.get()) != EOF || std::ferror(file.get())) return false;

    campaign = hash(steps.data(), steps.size() * sizeof(Step),
                    hash(missions.data(), missions.size() * sizeof(Mission)));
    if (campaign != header.fingerprint) return false;
    unsigned next = 0;
    for (const auto& job : missions) {
        if (!job.id || job.reserved || !job.count || job.first != next || !job.start.valid() ||
            !job.start.exists() || !validText(job.title)) return false;
        next += job.count;
    }
    if (next != steps.size()) return false;
    for (const auto& step : steps) {
        if (step.kind > Kind::Evade || step.travel > Travel::Helicopter || step.seconds > 900 ||
            !step.goal.valid() || !validText(step.hint) || step.reserved[0] || step.reserved[1] ||
            step.reserved[2] || step.minimumWanted > 5) return false;
        if (step.kind == Kind::Evade) {
            if (!step.minimumWanted || step.goal.exists() || step.travel != Travel::Any) return false;
        } else if (step.minimumWanted || (step.kind == Kind::Reach && !step.goal.exists()) ||
                   (step.kind == Kind::Board && step.travel < Travel::Taxi)) {
            return false;
        }
    }
    refreshMarker();
    return true;
}

void DeliveryMission::pathFor(char (&path)[48], unsigned slot) const {
    std::snprintf(path, sizeof(path), "%s/miami-campaign-%c.dat", volume, slot ? 'b' : 'a');
}

bool DeliveryMission::readSlot(unsigned slot, Save& record) const {
    char path[48];
    pathFor(path, slot);
    const File file(std::fopen(path, "rb"), std::fclose);
    if (!file || std::fread(&record, sizeof(record), 1, file.get()) != 1 ||
        std::fgetc(file.get()) != EOF || std::ferror(file.get()) ||
        std::memcmp(record.magic, "MCS1", 4) || record.campaign != campaign ||
        record.mission >= missions.size() || record.stage > u8(Stage::Complete) || record.reserved ||
        record.checkpoint < 1 || record.checkpoint > Checkpoints::kCount ||
        hash(&record, offsetof(Save, checksum)) != record.checksum) return false;
    switch (Stage(record.stage)) {
        case Stage::Offer: return record.step == 0;
        case Stage::Pickup: return record.step == 0;
        case Stage::Dropoff: return record.step > 0 && record.step < missions[record.mission].count;
        case Stage::Complete: return record.step == 0 && record.mission + 1u == missions.size();
    }
    return false;
}

unsigned DeliveryMission::restoreLegacy() {
    const auto& first = missions.front();
    if (first.id != 1 || first.start.checkpoint != 2 || first.count != 2 ||
        steps[0].goal.checkpoint != 3 || steps[1].goal.checkpoint != 4 ||
        steps[0].seconds != 90 || steps[1].seconds != 90 ||
        steps[0].kind != Kind::Reach || steps[1].kind != Kind::Reach ||
        steps[0].travel != Travel::Foot || steps[1].travel != Travel::Foot) return 1;
    struct LegacySave { char magic[4]; u32 generation; u16 id; u8 stage, checkpoint; u32 checksum; };
    static_assert(sizeof(LegacySave) == 16);
    const auto read = [&](char name, LegacySave& save) {
        char path[48];
        std::snprintf(path, sizeof(path), "%s/miami-mission-%c.dat", volume, name);
        const File file(std::fopen(path, "rb"), std::fclose);
        return file && std::fread(&save, sizeof(save), 1, file.get()) == 1 &&
               std::fgetc(file.get()) == EOF && !std::ferror(file.get()) &&
               !std::memcmp(save.magic, "MDS1", 4) && save.id == 1 && save.stage >= 1 && save.stage <= 3 &&
               save.checkpoint >= 1 && save.checkpoint <= Checkpoints::kCount &&
               hash(&save, offsetof(LegacySave, checksum)) == save.checksum;
    };
    LegacySave a{}, b{};
    const bool validA = read('a', a), validB = read('b', b);
    if (!validA && !validB) return 1;
    const auto& found = validB && (!validA || newer(b.generation, a.generation)) ? b : a;
    stage = Stage(found.stage);
    leg = stage == Stage::Dropoff ? 1 : 0;
    if (stage == Stage::Complete && missions.size() > 1) {
        current = 1;
        stage = Stage::Offer;
    }
    retryLeg();
    saveProgress(found.checkpoint);
    return found.checkpoint;
}

unsigned DeliveryMission::restoreProgress() {
    if (!mounted("sd:/") && !mounted("fat:/")) {
        const bool initialized = mountStorage();
#ifdef MISSION_VERIFY
        city_verify[299] = initialized;
#endif
        if (!initialized) return 1;
    }
    volume = mounted("sd:/") ? "sd:" : mounted("fat:/") ? "fat:" : nullptr;
#ifdef ROSTER_VERIFY
    city_verify[334] = volume ? volume[0] : 0;
#endif
#ifdef MISSION_VERIFY
    city_verify[300] = blkDevIsPresent(BlkDevice_TwlSdCard);
    city_verify[301] = blkDevGetSectorCount(BlkDevice_TwlSdCard);
    city_verify[302] = blkDevGetSectorCount(BlkDevice_Dldi);
    city_verify[303] = volume ? volume[0] : 0;
#endif
    if (!volume) return 1;
    Save a{}, b{};
    const bool validA = readSlot(0, a), validB = readSlot(1, b);
    if (!validA && !validB) return restoreLegacy();
    const bool chooseB = validB && (!validA || newer(b.generation, a.generation));
    saved = chooseB ? b : a;
    nextSlot = chooseB ? 0 : 1;
    current = saved.mission;
    leg = saved.step;
    stage = Stage(saved.stage);
    retryLeg();
    return saved.checkpoint;
}

void DeliveryMission::saveProgress(unsigned checkpoint) {
    if (!volume || checkpoint < 1 || checkpoint > Checkpoints::kCount ||
        (!writeFailed && saved.campaign == campaign && saved.mission == current &&
         saved.step == leg && saved.stage == u8(stage) && saved.checkpoint == checkpoint)) return;
    Save record{{'M', 'C', 'S', '1'}, saved.generation + 1, campaign, u16(current), u16(leg),
                u8(stage), u8(checkpoint), 0, 0};
    record.checksum = hash(&record, offsetof(Save, checksum));
    char path[48];
    pathFor(path, nextSlot);
    auto* file = std::fopen(path, "wb");
    writeFailed = true;
    if (!file) return;
    const bool wrote = std::fwrite(&record, sizeof(record), 1, file) == 1 && std::fflush(file) == 0;
    if (std::fclose(file) != 0 || !wrote) return;
    saved = record;
    nextSlot ^= 1;
    writeFailed = false;
}

const DeliveryMission::Target& DeliveryMission::objectiveTarget() const {
    return stage == Stage::Offer ? missions[current].start : objectiveStep().goal;
}

unsigned DeliveryMission::objective() const {
    return stage == Stage::Complete ? 0 : objectiveTarget().checkpoint;
}

const StreetPosition* DeliveryMission::marker(const Checkpoints& points) const {
    if (stage == Stage::Complete) return nullptr;
    const auto& target = objectiveTarget();
    if (target.checkpoint) return &points.position(target.checkpoint);
    return target.exists() ? &coordinateMarker : nullptr;
}

void DeliveryMission::refreshMarker() {
    if (stage == Stage::Complete) return;
    const auto& target = objectiveTarget();
    coordinateMarker = {float(target.x), float(target.y), float(target.height)};
}

const char* DeliveryMission::hint() const {
    if (stage == Stage::Complete) return "CAMPAIGN COMPLETE";
    return active() ? objectiveStep().hint : "WALK TO THE FLAG TO START";
}

const char* DeliveryMission::title() const { return missions[current].title; }

void DeliveryMission::retryLeg() {
    framesLeft = active() ? objectiveStep().seconds * 60u : 0;
    seenWanted = false;
    refreshMarker();
}

bool DeliveryMission::reached(const City& city, const Checkpoints& points, const Target& target) const {
    if (target.checkpoint) return points.reached(city, target.checkpoint);
    if (!target.exists()) return true;
    const auto& player = city.player();
    const float height = player.height - coordinateMarker.height;
    return streetDistanceSquared(player, coordinateMarker) + height * height <= float(target.radius) * target.radius;
}

DeliveryMission::Event DeliveryMission::update(const City& city, const Checkpoints& points, Travel travel,
                                                bool grounded, unsigned wanted) {
    if (stage == Stage::Complete) return Event::None;
    if (stage == Stage::Offer) {
        if (travel != Travel::Foot || !grounded || !reached(city, points, missions[current].start)) return Event::None;
        stage = Stage::Pickup;
        retryLeg();
        return Event::Accepted;
    }
    const auto& step = objectiveStep();
    if (step.seconds && (!framesLeft || !--framesLeft)) return Event::TimedOut;
    if (step.kind == Kind::Evade) {
        seenWanted |= wanted >= step.minimumWanted;
        if (!seenWanted || wanted) return Event::None;
    } else if ((step.travel != Travel::Any && step.travel != travel) || (travel == Travel::Foot && !grounded) ||
               !reached(city, points, step.goal)) {
        return Event::None;
    }
    if (++leg < missions[current].count) {
        stage = Stage::Dropoff;
        retryLeg();
        return Event::PickedUp;
    }
    leg = 0;
    if (current + 1 < missions.size()) {
        ++current;
        stage = Stage::Offer;
    } else {
        stage = Stage::Complete;
    }
    retryLeg();
    return Event::Delivered;
}
