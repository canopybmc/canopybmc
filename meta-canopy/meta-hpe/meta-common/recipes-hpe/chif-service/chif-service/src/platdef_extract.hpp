// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "flash.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace chif
{

/** @brief Largest decompressed PlatDef the service accepts. */
inline constexpr size_t maxPlatDefSize = size_t{512} * 1024;

/** @brief Extracts and decompresses the APML PlatDef blob from the host BIOS
 *         SPI flash.
 *
 *  @param[in] platformId - The platform ID that selects the PlatDef bundle.
 *
 *  @return The decompressed PlatDef, or an empty vector if not found.
 */
[[nodiscard]] std::vector<uint8_t> extractPlatDef(
    std::optional<uint16_t> platformId);

/** @brief Extracts and decompresses the APML PlatDef blob from a given flash
 *         image.
 *
 *  @param[in] rom - The flash image.
 *  @param[in] platformId - The platform ID that selects the PlatDef bundle.
 *
 *  @return The decompressed PlatDef, or an empty vector if not found.
 */
[[nodiscard]] std::vector<uint8_t> extractPlatDef(
    const FlashReader& rom, std::optional<uint16_t> platformId);

/** @brief Locates the still-compressed PlatDefTableData block inside a raw
 *         APML blob.
 *
 *  An unbundled blob is returned as-is. A bundled one is walked for the block
 *  covering platformId.
 *
 *  @param[in] raw - The raw APML blob.
 *  @param[in] platformId - The platform ID to look for.
 *
 *  @return The table data block, or an empty span if no block matches or a
 *          bundle header is malformed.
 */
[[nodiscard]] std::span<const uint8_t> selectPlatDefBundle(
    std::span<const uint8_t> raw, std::optional<uint16_t> platformId);

/** @brief Decompresses a zlib-compressed table data block.
 *
 *  A block without the zlib flag is returned as-is.
 *
 *  @param[in] table - The table data block.
 *
 *  @return [PlatDefTableData][records], or an empty vector on error.
 */
[[nodiscard]] std::vector<uint8_t> decompressPlatDef(
    std::span<const uint8_t> table);

/** @brief Maps a BIOS segment ID to a CPLD register and channel value.
 *
 *  Populated from RecordType_I2CEngine (type 14) records in the PlatDef blob.
 */
struct I2cSegmentMapping
{
    uint8_t cpldRegister; ///< Lower byte of CPLD.Byte, mux address 0x84-0x8B.
    uint8_t channelValue; ///< CPLD.SelectMask, the mux channel select value.

    bool operator==(const I2cSegmentMapping&) const = default;
};

/** @brief Parses decompressed PlatDef records into I2C segment to CPLD
 *         mappings.
 */
[[nodiscard]] std::unordered_map<uint8_t, I2cSegmentMapping> parseI2cSegments(
    std::span<const uint8_t> platDef);

/** @brief Directory where the GXP i2cmux devices appear in sysfs. */
inline constexpr auto ahbSysfsPath = "/sys/devices/platform/ahb@80000000";
inline constexpr std::string uefiPrimeMtdName("host-prime");

/** @brief Builds the final segment to kernel I2C bus mapping.
 *
 *  Combines PlatDef segment data with the sysfs i2cmux topology.
 *
 *  @param[in] segments - The segment mappings from the PlatDef.
 *  @param[in] muxRoot - The sysfs directory with the i2cmux devices.
 *
 *  @return A map from BIOS segment ID to kernel bus number, e.g. segment 0x33
 *          to i2c-39.
 */
[[nodiscard]] std::unordered_map<uint8_t, int> buildSegmentBusMap(
    const std::unordered_map<uint8_t, I2cSegmentMapping>& segments,
    const std::filesystem::path& muxRoot = ahbSysfsPath);

} // namespace chif
