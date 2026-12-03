// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <expected>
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

class UniqueFd;

// Store limits
inline constexpr size_t maxEvFileSize = 65536;
inline constexpr size_t maxEvNameLen = 32;
inline constexpr size_t maxEvDataSize = 3966;
inline constexpr uint32_t evFileMagic = 0x31535645; // "EVS1" LE

inline constexpr uint32_t evSramTag = 0x54535645;   // "EVST" LE
inline constexpr size_t evSramSlotSize = 0x11000;

// Result codes of the EV commands, as sent to the host.
// keep in order!
enum class EvError : uint32_t
{
    success = 0,
    deviceError,
    noSuchEv,
    nameTooLong,
    dataTooLarge,
    unsupported,
};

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
//
// A change that cannot be persisted is rolled back, so the in-memory
// store always matches what the host would read back after a restart.
// ---------------------------------------------------------------------------
class EvStorage
{
  public:
    explicit EvStorage(std::filesystem::path path = "/var/lib/chif/evs.dat",
                       std::filesystem::path sramPath = {});

    // Called after every successful change with the name of the changed EV,
    // or an empty name when all EVs were deleted.
    using ChangeCallback = std::function<void(std::string_view name)>;
    void addChangeCallback(ChangeCallback callback);

    // Loads the store. Returns false if the only copy is corrupt; the store
    // is empty then.
    [[nodiscard]] bool load();

    const EvEntry* find(std::string_view name) const noexcept;

    std::span<const EvEntry> entries() const noexcept
    {
        return entryList;
    }

    // Adds or replaces an EV.
    //   nameTooLong:  the name is empty or does not fit with its NUL
    //   dataTooLarge: the data exceeds maxEvDataSize or the store is full
    //   deviceError:  the change could not be persisted
    std::expected<void, EvError> set(std::string_view name,
                                     std::span<const uint8_t> data);

    //   noSuchEv:    no EV with that name
    //   deviceError: the change could not be persisted
    std::expected<void, EvError> remove(std::string_view name);

    //   deviceError: the change could not be persisted
    std::expected<void, EvError> clear();

    size_t count() const noexcept
    {
        return entryList.size();
    }

    size_t remainingSize() const noexcept;

    static constexpr size_t maxSize() noexcept
    {
        return maxEvFileSize;
    }

    // Serialized image size of the given entries.
    static size_t imageSize(std::span<const EvEntry> entries) noexcept;

    // Encodes and decodes the EVS1 image. parse() returns nullopt for a
    // malformed image.
    static std::vector<uint8_t> serialize(std::span<const EvEntry> entries);
    static std::optional<std::vector<EvEntry>> parse(
        std::span<const uint8_t> image);

  private:
    struct SramSlot
    {
        uint32_t sequence;
        uint32_t crc; // of the image only
        std::vector<uint8_t> image;
        std::vector<EvEntry> entries;
    };

    static std::optional<SramSlot> readSramSlot(const UniqueFd& fd,
                                                off_t regionBase, size_t slot);
    // Newest valid slot and the image CRC of the other one, if valid
    std::pair<std::optional<SramSlot>, std::optional<uint32_t>> loadSram();
    bool saveSram(std::span<const uint8_t> image);
    std::optional<std::vector<uint8_t>> readFile() const;
    bool saveFile(std::span<const uint8_t> image);

    // Persists the current entries. On failure, the caller rolls back.
    bool save();
    std::expected<void, EvError> notify(std::string_view name);

    std::vector<EvEntry>::iterator findMutable(std::string_view name);

    std::filesystem::path path;
    std::filesystem::path sramPath;
    std::optional<off_t> sramBase;
    uint32_t sramSequence = 0;
    size_t sramNextSlot = 0;
    std::vector<EvEntry> entryList;
    std::vector<ChangeCallback> changeCallbacks;
};

} // namespace chif
