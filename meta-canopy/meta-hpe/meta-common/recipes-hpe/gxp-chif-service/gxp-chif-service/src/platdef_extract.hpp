// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "flash.hpp"

#include <sdbusplus/bus.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace chif
{

// Read the platform (CPLD board) ID from the ProductId property of the
// motherboard inventory object. Returns nullopt if inventory is unavailable.
std::optional<uint16_t> readPlatformId(sdbusplus::bus_t& bus);

// Largest decompressed PlatDef the service accepts.
inline constexpr size_t maxPlatDefSize = size_t{512} * 1024;

// Extract and decompress the APML PlatDef blob from the host BIOS SPI flash.
// Returns an empty vector if not found.
[[nodiscard]] std::vector<uint8_t> extractPlatDef(
    std::optional<uint16_t> platformId);

// The same, from a given flash image.
[[nodiscard]] std::vector<uint8_t> extractPlatDef(
    const FlashReader& rom, std::optional<uint16_t> platformId);

// Locate the still-compressed PlatDefTableData block inside a raw APML blob.
// An unbundled blob is returned as-is; a bundled one is walked for the block
// covering platformId. Returns an empty span if no block matches or a bundle
// header is malformed.
[[nodiscard]] std::span<const uint8_t> selectPlatDefBundle(
    std::span<const uint8_t> raw, std::optional<uint16_t> platformId);

// Decompress a zlib-compressed table data block. Returns
// [PlatDefTableData][records], or an empty vector on error. A block without
// the zlib flag is returned as-is.
[[nodiscard]] std::vector<uint8_t> decompressPlatDef(
    std::span<const uint8_t> table);

// Maps a BIOS segment ID to a CPLD register and channel value.
// Populated from RecordType_I2CEngine (type 14) records in the PlatDef blob.
struct I2cSegmentMapping
{
    uint8_t cpldRegister; // lower byte of CPLD.Byte (mux address: 0x84-0x8B)
    uint8_t channelValue; // CPLD.SelectMask = mux channel select value

    bool operator==(const I2cSegmentMapping&) const = default;
};

// Parse decompressed PlatDef records into I2C segment to CPLD mappings.
[[nodiscard]] std::unordered_map<uint8_t, I2cSegmentMapping> parseI2cSegments(
    std::span<const uint8_t> platDef);

// Directory where the GXP i2cmux devices appear in sysfs.
inline constexpr auto ahbSysfsPath = "/sys/devices/platform/ahb@80000000";
inline constexpr std::string uefiPrimeMtdName("host-prime");

// Build the final segment to kernel I2C bus mapping by combining
// PlatDef segment data with the sysfs i2cmux topology. Returns a map
// from BIOS segment ID to kernel bus number (e.g., segment 0x33 to
// i2c-39).
[[nodiscard]] std::unordered_map<uint8_t, int> buildSegmentBusMap(
    const std::unordered_map<uint8_t, I2cSegmentMapping>& segments,
    const std::filesystem::path& muxRoot = ahbSysfsPath);

} // namespace chif
