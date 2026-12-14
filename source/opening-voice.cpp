#include "opening-voice.hpp"

#include <nds.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace {

constexpr unsigned kRate = 22050;
constexpr unsigned kMaxClipBytes = 512 * 1024;

}  // namespace

bool OpeningVoice::load() {
    if (file) return true;
    File audio(std::fopen("nitro:/mission-index/opening-voices.bin", "rb"), std::fclose);
    struct Header { char magic[4]; std::uint16_t rate, count; };
    static_assert(sizeof(Header) == 8 && sizeof(Clip) == 12);
    Header header{};
    if (!audio || std::fread(&header, sizeof(header), 1, audio.get()) != 1 ||
        std::memcmp(header.magic, "OVA1", 4) || header.rate != kRate || header.count != clips.size() ||
        std::fread(clips.data(), sizeof(Clip), clips.size(), audio.get()) != clips.size()) return false;

    unsigned next = sizeof(Header) + sizeof(Clip) * clips.size();
    unsigned previousKey = 0;
    for (const auto& clip : clips) {
        if (clip.key <= previousKey || clip.reserved || clip.offset != next ||
            !clip.bytes || (clip.bytes & 3) || clip.bytes > kMaxClipBytes) return false;
        previousKey = clip.key;
        next += clip.bytes;
    }
    if (std::fseek(audio.get(), 0, SEEK_END) != 0 || std::ftell(audio.get()) != long(next)) return false;
    file = std::move(audio);
    return true;
}

void OpeningVoice::play(unsigned textKey) {
    stop();
    if (!load()) return;
    const auto clip = std::find_if(clips.begin(), clips.end(), [textKey](const Clip& item) { return item.key == textKey; });
    if (clip == clips.end() || std::fseek(file.get(), clip->offset, SEEK_SET) != 0) return;
    samples.resize(clip->bytes / sizeof(std::uint32_t));
    if (std::fread(samples.data(), sizeof(std::uint32_t), samples.size(), file.get()) != samples.size()) return;
    if (!powered) {
        soundEnable();
        powered = true;
    }
    DC_FlushRange(samples.data(), clip->bytes);
    channel = soundPlaySample(samples.data(), SoundFormat_16Bit, clip->bytes, kRate, 127, 64, false, 0);
}

void OpeningVoice::stop() {
    if (channel < 0) return;
    soundKill(channel);
    // ARM7 must finish using the buffer before ARM9 reloads or frees it.
    soundSynchronize();
    channel = -1;
}

void OpeningVoice::close() {
    stop();
    file.reset();
    std::vector<std::uint32_t>().swap(samples);
}
