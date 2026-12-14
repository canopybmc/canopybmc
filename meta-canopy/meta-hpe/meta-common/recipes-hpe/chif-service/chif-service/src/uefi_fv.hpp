// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "flash.hpp"
#include "wire.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace chif
{

struct EfiGuid
{
    static constexpr size_t wireSize = 16;

    uint32_t data1 = 0;
    uint16_t data2 = 0;
    uint16_t data3 = 0;
    std::array<uint8_t, 8> data4{};

    bool operator==(const EfiGuid&) const = default;

    void encode(wire::ByteWriter& writer) const
    {
        writer.u32(data1).u16(data2).u16(data3).bytes(data4);
    }

    static EfiGuid decode(wire::ByteReader& reader)
    {
        EfiGuid guid;
        guid.data1 = reader.u32();
        guid.data2 = reader.u16();
        guid.data3 = reader.u16();
        std::span<const uint8_t> data(reader.bytes(guid.data4.size()));
        std::ranges::copy(data, guid.data4.begin());
        return guid;
    }
};

static_assert(wire::Encodable<EfiGuid> && wire::Decodable<EfiGuid>);

/** @brief Largest FFS file payload extractFfsFile() returns.
 *
 *  The size comes from the flash, so it is capped to keep a corrupt image
 *  from exhausting BMC memory.
 */
inline constexpr size_t maxFfsPayload = size_t{2} * 1024 * 1024;

/** @brief Extracts the payload of an FFS file from a UEFI firmware image.
 *
 *  Scans for an FFS2 firmware volume whose extended header names it fvGuid,
 *  then walks its files for fileGuid. A RAW or GUID-defined section header at
 *  the start of a FREEFORM file is skipped.
 *
 *  @param[in] rom - The firmware image.
 *  @param[in] fvGuid - The name of the firmware volume.
 *  @param[in] fileGuid - The name of the file.
 *
 *  @return The file payload, or an empty vector if the file is not found or
 *          the image is malformed.
 */
[[nodiscard]] std::vector<uint8_t> extractFfsFile(
    const FlashReader& rom, const EfiGuid& fvGuid, const EfiGuid& fileGuid);

} // namespace chif
