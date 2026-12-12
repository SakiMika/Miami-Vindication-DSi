#include "mission.hpp"

#include <fat.h>
#include <dirent.h>

#include <cstddef>
#include <cstdio>
#include <cstring>

#if defined(MISSION_VERIFY) || defined(ROSTER_VERIFY)
extern "C" volatile s32 city_verify[];
#endif

namespace {
using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

bool mounted(const char* path) {
    // Opening the root also works on FAT drivers that reject stat() on mount roots.
    auto* directory = opendir(path);
    if (!directory) return false;
    return closedir(directory) == 0;
}

volatile bool storageProbeFinished = false;

int probeStorage(void*) {
    const bool initialized = fatInit(8, false);
    storageProbeFinished = true;
    return initialized;
}

bool mountStorage() {
    // Launchers can report a slot with no responding media. Keep the game boot bounded.
    static Thread probe;
    alignas(8) static u8 stack[8192];
    threadPrepare(&probe, probeStorage, nullptr, stack + sizeof(stack), MAIN_THREAD_PRIO + 2);
    threadAttachLocalStorage(&probe, nullptr);
    threadStart(&probe);
    for (unsigned i = 0; i < 90 && !storageProbeFinished; ++i) threadWaitForVBlank();
    return storageProbeFinished && threadJoin(&probe);
}
}

bool DeliveryMission::load() {
    struct Definition {
        char magic[4];
        u16 id;
        u8 start, pickup, dropoff, reserved;
        u16 seconds;
    };
    static_assert(sizeof(Definition) == 12);
    File file(std::fopen("nitro:/missions/delivery.bin", "rb"), std::fclose);
    Definition definition{};
    if (!file || std::fread(&definition, sizeof(definition), 1, file.get()) != 1 ||
        std::fgetc(file.get()) != EOF || std::memcmp(definition.magic, "MDL1", 4) ||
        !definition.id || definition.reserved || definition.seconds < 15 || definition.seconds > 300 ||
        definition.start == definition.pickup || definition.start == definition.dropoff ||
        definition.pickup == definition.dropoff) return false;
    checkpoints = {definition.start, definition.pickup, definition.dropoff};
    for (unsigned cp : checkpoints) if (!cp || cp > Checkpoints::kCount) return false;
    id = definition.id;
    secondsPerLeg = definition.seconds;
    return true;
}

u32 DeliveryMission::checksum(const Save& save) {
    u32 hash = 2166136261u;
    const auto* bytes = reinterpret_cast<const u8*>(&save);
    for (unsigned i = 0; i < offsetof(Save, checksum); ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

void DeliveryMission::pathFor(char (&path)[48], unsigned slot) const {
    std::snprintf(path, sizeof(path), "%s/miami-mission-%c.dat", volume, slot ? 'b' : 'a');
}

bool DeliveryMission::readSlot(unsigned slot, Save& record) const {
    char path[48];
    pathFor(path, slot);
    File file(std::fopen(path, "rb"), std::fclose);
    return file && std::fread(&record, sizeof(record), 1, file.get()) == 1 &&
           std::fgetc(file.get()) == EOF && !std::ferror(file.get()) &&
           !std::memcmp(record.magic, "MDS1", 4) && record.id == id &&
           record.stage >= u8(Stage::Pickup) && record.stage <= u8(Stage::Complete) &&
           record.checkpoint >= 1 && record.checkpoint <= Checkpoints::kCount &&
           checksum(record) == record.checksum;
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
    if (!validA && !validB) return 1;
    const u32 difference = b.generation - a.generation;
    const bool chooseB = validB && (!validA || (difference && difference < 0x80000000u));
    saved = chooseB ? b : a;
    nextSlot = chooseB ? 0 : 1;
    stage = static_cast<Stage>(saved.stage);
    retryLeg();
    return saved.checkpoint;
}

void DeliveryMission::saveProgress(unsigned checkpoint) {
    if (!volume || stage == Stage::Offer || checkpoint < 1 || checkpoint > Checkpoints::kCount ||
        (!writeFailed && saved.stage == u8(stage) && saved.checkpoint == checkpoint)) return;
    Save record{{'M', 'D', 'S', '1'}, saved.generation + 1, id, u8(stage), u8(checkpoint), 0};
    record.checksum = checksum(record);
    char path[48];
    pathFor(path, nextSlot);
    // The last valid record stays in the other slot until this write closes successfully.
    auto* file = std::fopen(path, "wb");
    writeFailed = true;
    if (!file) return;
    const bool wrote = std::fwrite(&record, sizeof(record), 1, file) == 1 && std::fflush(file) == 0;
    if (std::fclose(file) != 0 || !wrote) return;
    saved = record;
    nextSlot ^= 1;
    writeFailed = false;
}

unsigned DeliveryMission::objective() const {
    return stage == Stage::Complete ? 0 : checkpoints[static_cast<unsigned>(stage)];
}

void DeliveryMission::retryLeg() {
    framesLeft = active() ? secondsPerLeg * 60 : 0;
}

DeliveryMission::Event DeliveryMission::update(const City& city, const Checkpoints& points, bool onFoot) {
    if (stage == Stage::Complete) return Event::None;
    if (active() && (!framesLeft || !--framesLeft)) return Event::TimedOut;
    if (!onFoot || !points.reached(city, objective())) return Event::None;
    const auto previous = stage;
    stage = static_cast<Stage>(static_cast<unsigned>(stage) + 1);
    retryLeg();
    return previous == Stage::Offer ? Event::Accepted : previous == Stage::Pickup ? Event::PickedUp : Event::Delivered;
}
