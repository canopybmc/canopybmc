// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace chif
{

// ---------------------------------------------------------------------------
// Region table of the BMC SRAM ("nvram" MTD partition).
//
// The partition starts with a table that hands out named regions
// (little-endian):
//   [4B magic "CNPY"][1B version][1B count][2B reserved][4B CRC32]
//   Repeated count times:
//     [4B tag][4B offset][4B size]
// The CRC32 covers the header with the CRC field zeroed and all entries.
// The table owns the first sramTableSize bytes; regions follow it.
//
// A missing or invalid table (fresh board, SRAM lost power, or another
// firmware used the SRAM) is replaced by an empty one, which drops all
// regions. Only the CHIF service updates the table, so it is not locked.
// ---------------------------------------------------------------------------
inline constexpr std::string_view sramMtdName = "nvram";
inline constexpr uint32_t sramTableMagic = 0x59504e43; // "CNPY" LE
inline constexpr uint8_t sramTableVersion = 1;
inline constexpr size_t sramTableSize = 0x1000;
inline constexpr size_t sramRegionAlign = 0x1000;

struct SramRegion
{
    off_t offset;
    size_t size;
};

// Path of the MTD device for the SRAM partition, or empty.
std::filesystem::path findSramDevice();

// Return the region with the given tag in the SRAM behind fd (opened
// read-write), and add it if it does not exist yet. An existing region
// smaller than size is not usable and yields nullopt.
std::optional<SramRegion> claimSramRegion(int fd, uint32_t tag, size_t size);

// pread()/pwrite() the whole buffer, retrying short transfers and EINTR.
bool preadAll(int fd, std::span<uint8_t> buf, off_t offset);
bool pwriteAll(int fd, std::span<const uint8_t> buf, off_t offset);

// CRC32 of buf, continuing from crc.
uint32_t crc32Of(std::span<const uint8_t> buf, uint32_t crc = 0);

} // namespace chif
