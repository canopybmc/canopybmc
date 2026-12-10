// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sys/types.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace chif
{

// Store limits
inline constexpr size_t maxEvFileSize = 65536;
inline constexpr size_t maxEvNameLen = 32;
inline constexpr size_t maxEvDataSize = 3966;
inline constexpr uint32_t evFileMagic = 0x31535645; // "EVS1" LE

inline constexpr uint32_t evSramTag = 0x54535645;   // "EVST" LE
inline constexpr size_t evSramSlotSize = 0x11000;

struct EvEntry
{
    std::string name;
    std::vector<uint8_t> data;
};

// ---------------------------------------------------------------------------
// EvStorage: persistent key-value store for BIOS environment variables.
//
// Image format (little-endian):
//   [4B magic "EVS1"][4B count]
//   Repeated count times:
//     [32B name (null-padded)][2B dataLen][dataLen bytes]
//
// The primary copy lives in the "EVST" region of the BMC SRAM, which keeps
// its content across BMC reboots and firmware updates as long as the board
// has power. The region holds two slots, each
//   [4B sequence][4B image length][4B CRC32][image]
// with the CRC32 over the sequence, the length and the image. Every change
// goes to the older slot, so an interrupted write leaves the other one
// intact. The image is also mirrored to a file, which is written after the
// slot and therefore holds the image of the newest or, after a reset in
// between, of the other slot. The file is used when the SRAM holds no
// valid copy, or when it matches neither slot, because then a BMC image
// without the SRAM copy changed it.
// ---------------------------------------------------------------------------
class EvStorage
{
  public:
    explicit EvStorage(std::filesystem::path path = "/var/lib/chif/evs.dat",
                       std::filesystem::path sramPath = {});

    using ChangeCallback = std::function<void(std::string_view name)>;
    void addChangeCallback(ChangeCallback callback);

    int load();

    std::optional<EvEntry> getByIndex(uint32_t index) const;
    std::optional<EvEntry> getByName(const std::string& name) const;

    bool set(const std::string& name, std::span<const uint8_t> data);
    bool del(const std::string& name);
    bool deleteAll();

    uint32_t count() const;
    size_t remainingSize() const;

    static constexpr size_t maxSize()
    {
        return maxEvFileSize;
    }

  private:
    struct SramSlot
    {
        uint32_t sequence;
        uint32_t crc; // of the image only
        std::vector<uint8_t> image;
        std::vector<EvEntry> entries;
    };

    std::vector<uint8_t> serialize() const;
    static std::optional<std::vector<EvEntry>> parse(
        std::span<const uint8_t> image);

    static std::optional<SramSlot> readSramSlot(int fd, off_t regionBase,
                                                size_t slot);
    // Newest valid slot and the image CRC of the other one, if valid
    std::pair<std::optional<SramSlot>, std::optional<uint32_t>> loadSram();
    bool saveSram(std::span<const uint8_t> image);
    std::optional<std::vector<uint8_t>> readFile() const;
    bool saveFile(std::span<const uint8_t> image);

    bool save();
    bool saveAndNotify(std::string_view name);
    size_t serializedSize() const;

    std::filesystem::path path_;
    std::filesystem::path sramPath_;
    std::optional<off_t> sramBase_;
    uint32_t sramSequence_ = 0;
    size_t sramNextSlot_ = 0;
    std::vector<EvEntry> entries_;
    std::vector<ChangeCallback> changeCallbacks_;
};

} // namespace chif
