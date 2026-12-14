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

/** @name Region table of the BMC SRAM ("nvram" MTD partition)
 *
 *  The partition starts with a table that hands out named regions
 *  (little-endian):
 *  @code
 *  [4B magic "CNPY"][1B version][1B count][2B reserved][4B CRC32]
 *  Repeated count times:
 *    [4B tag][4B offset][4B size]
 *  @endcode
 *  The CRC32 covers the header with the CRC field zeroed and all entries.
 *  The table owns the first sramTableSize bytes. Regions follow it.
 *
 *  A missing or invalid table is replaced by an empty one, which drops all
 *  regions. This happens on a fresh board, after the SRAM lost power, or
 *  after another firmware used the SRAM. Only the CHIF service updates the
 *  table, so it is not locked.
 *  @{
 */
inline constexpr std::string_view sramMtdName = "nvram";
inline constexpr uint32_t sramTableMagic = 0x59504e43; ///< "CNPY" LE
inline constexpr uint8_t sramTableVersion = 1;
inline constexpr size_t sramTableSize = 0x1000;
inline constexpr size_t sramRegionAlign = 0x1000;
/** @} */

struct SramRegion
{
    off_t offset;
    size_t size;
};

/** @brief Finds the MTD device for the SRAM partition.
 *
 *  @return The path of the device, or an empty path.
 */
std::filesystem::path findSramDevice();

/** @brief Returns the SRAM region with the given tag, adding it if needed.
 *
 *  @param[in] fd - The SRAM device, opened read-write.
 *  @param[in] size - The minimum size of the region.
 *
 *  @return The region, or std::nullopt if it cannot be added. An existing
 *          region smaller than size is not usable and also yields
 *          std::nullopt.
 */
std::optional<SramRegion> claimSramRegion(int fd, uint32_t tag, size_t size);

/** @name Whole-buffer pread() and pwrite()
 *
 *  Transfer the whole buffer, retrying short transfers and EINTR.
 *  @{
 */
bool preadAll(int fd, std::span<uint8_t> buf, off_t offset);
bool pwriteAll(int fd, std::span<const uint8_t> buf, off_t offset);
/** @} */

/** @brief Computes the CRC32 of buf, continuing from crc. */
uint32_t crc32Of(std::span<const uint8_t> buf, uint32_t crc = 0);

} // namespace chif
