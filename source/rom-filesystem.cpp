#include "rom-filesystem.hpp"

#include <calico/dev/blk.h>
#include <calico/dev/dldi_defs.h>
#include <calico/nds/env.h>
#include <calico/nds/mm.h>
#include <calico/nds/ntrcard.h>
#include <calico/nds/system.h>
#include <dvm.h>
#include <filesystem.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace {

NitroRom rom{};

bool matchesApplication(const EnvNdsHeader& header) {
    const auto& app = *g_envAppNdsHeader;
    return header.fat_size && header.fnt_size && header.header_crc16 == app.header_crc16 &&
           header.arm9_size == app.arm9_size && header.arm7_size == app.arm7_size &&
           header.fat_rom_offset == app.fat_rom_offset && header.fat_size == app.fat_size &&
           header.fnt_rom_offset == app.fnt_rom_offset && header.fnt_size == app.fnt_size;
}

NitroRomParams filesystemParams(const EnvNdsHeader& header) {
    return {header.fat_rom_offset, header.fat_size, header.fnt_rom_offset, header.fnt_size, 0};
}

bool readCard(void*, u32 offset, void* data, u32 size) {
    return ntrcardRomRead(-1, offset, data, size);
}

void closeCard(void*) { ntrcardClose(); }

bool mountCard() {
    if (g_envBootParam->boot_src != EnvBootSrc_Card || !matchesApplication(*g_envCardNdsHeader) ||
        !ntrcardOpen()) return false;
    static constexpr NitroRomIface io{readCard, closeCard};
    const auto params = filesystemParams(*g_envCardNdsHeader);
    if (!nitroromOpen(&rom, &params, &io, nullptr)) {
        ntrcardClose();
        return false;
    }
    if (nitroFSMount(&rom)) return true;
    nitroromClose(&rom);
    return false;
}

bool readFile(void* handle, u32 offset, void* data, u32 size) {
    auto* file = static_cast<FILE*>(handle);
    return std::fseek(file, offset, SEEK_SET) == 0 && std::fread(data, 1, size, file) == size;
}

void closeFile(void* handle) { std::fclose(static_cast<FILE*>(handle)); }

bool mountFile(const char* path) {
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;
    File file(std::fopen(path, "rb"), std::fclose);
    EnvNdsHeader header{};
    if (!file || std::fread(&header, sizeof(header), 1, file.get()) != 1 || !matchesApplication(header)) return false;
    if (std::fseek(file.get(), 0, SEEK_END) != 0) return false;
    const auto length = std::ftell(file.get());
    if (length < long(sizeof(header))) return false;
    const auto bytes = static_cast<u32>(length);
    const auto fits = [bytes](u32 offset, u32 size) { return offset < bytes && size <= bytes - offset; };
    if (!fits(header.fat_rom_offset, header.fat_size) || !fits(header.fnt_rom_offset, header.fnt_size)) return false;

    static constexpr NitroRomIface io{readFile, closeFile};
    const auto params = filesystemParams(header);
    if (!nitroromOpen(&rom, &params, &io, file.get())) return false;
    file.release();
    if (nitroFSMount(&rom)) return true;
    nitroromClose(&rom);
    return false;
}

template<BlkDevice Device>
bool readSectors(sec_t first, sec_t count, void* data) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    if (!(address & 31) && address >= MM_MAINRAM && address < MM_DTCM) {
        return blkDevReadSectors(Device, data, first, count);
    }
    alignas(32) static unsigned char sector[BLK_SECTOR_SZ];
    auto* output = static_cast<unsigned char*>(data);
    for (sec_t i = 0; i < count; ++i) {
        if (!blkDevReadSectors(Device, sector, first + i, 1)) return false;
        std::memcpy(output + i * BLK_SECTOR_SZ, sector, BLK_SECTOR_SZ);
    }
    return true;
}

template<BlkDevice Device>
bool mountFromVolume(const char* name, const char* launchPath) {
    static constexpr DISC_INTERFACE disc{
        0x4d494100 + unsigned(Device), FEATURE_MEDIUM_CANREAD,
        [] { return blkDevInit(Device); },
        [] { return blkDevIsPresent(Device); },
        readSectors<Device>,
        [](sec_t, sec_t, const void*) { return false; },
        [] { return true; },
        [] { return true; },
    };
    // A boot with only one medium should never initialize the other device.
    if (!blkDevIsPresent(Device) || !dvmProbeMountDiscIface(name, &disc, 8, 8)) return false;
    const std::string volume = std::string(name) + ":/";
    if (launchPath && *launchPath) {
        const char* separator = std::strchr(launchPath, ':');
        const char* relative = separator ? separator + 1 : launchPath;
        if (*relative == '/') ++relative;
        if (mountFile((volume + relative).c_str())) return true;
    }
    return mountFile((volume + "MIAMI.NDS").c_str());
}

}  // namespace

bool mountRomFilesystem(const char* launchPath) {
    // Direct boot can be accompanied by a synthetic or unavailable FAT path.
    if (mountCard()) return true;
    if (launchPath && *launchPath && mountFile(launchPath)) return true;

    blkInit();
    // Check the patched driver first. Some emulator setups expose an SD slot
    // without a working medium, even when the ROM is available via DLDI.
    if ((g_envExtraInfo->dldi_features & DLDI_FEATURE_CAN_READ) &&
        mountFromVolume<BlkDevice_Dldi>("fat", launchPath)) return true;
    return systemIsTwlMode() && mountFromVolume<BlkDevice_TwlSdCard>("sd", launchPath);
}
