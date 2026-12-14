#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

class OpeningVoice {
public:
    ~OpeningVoice() { stop(); }

    void play(unsigned textKey);
    void stop();
    void close();

private:
    struct Clip {
        std::uint16_t key, reserved;
        std::uint32_t offset, bytes;
    };
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

    bool load();

    File file{nullptr, std::fclose};
    std::array<Clip, 9> clips{};
    std::vector<std::uint32_t> samples;
    int channel = -1;
    bool powered = false;
};
