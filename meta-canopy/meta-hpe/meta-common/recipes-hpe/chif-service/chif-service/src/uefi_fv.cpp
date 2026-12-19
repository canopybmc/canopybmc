// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Minimal UEFI firmware volume parser.
 *
 *  Scans a flash image for FFS2 firmware volumes and extracts file payloads
 *  by GUID. Only handles the subset of UEFI PI structures needed for PlatDef
 *  extraction.
 */

#include "uefi_fv.hpp"

#include "flash.hpp"
#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace chif
{

namespace
{

constexpr uint64_t fvAlignment = 0x10000;
constexpr uint32_t fvhSignature = 0x4856465F; ///< '_FVH'
constexpr uint8_t fileTypeFreeform = 0x02;
constexpr uint8_t ffsAttribLargeFile = 0x01;
constexpr uint8_t sectionRaw = 0x19;
constexpr uint8_t sectionGuidDefined = 0x02;
/** @brief Size of the common section header and the section definition
 *         GUID.
 */
constexpr uint32_t guidSectionHeaderSize = 20;

constexpr EfiGuid ffs2Guid = {0x8C8CE578,
                              0x8A3D,
                              0x4F1C,
                              {0x99, 0x35, 0x89, 0x61, 0x85, 0xC3, 0x2D, 0xD3}};

constexpr EfiGuid allOnesGuid = {
    0xFFFFFFFF,
    0xFFFF,
    0xFFFF,
    {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}};

/** @brief EFI_FIRMWARE_VOLUME_HEADER without the block map. */
struct FvHeader
{
    static constexpr size_t wireSize = 56;

    EfiGuid fileSystemGuid;
    uint64_t fvLength = 0;
    uint32_t signature = 0;
    uint16_t extHeaderOffset = 0;

    static FvHeader decode(wire::ByteReader& reader)
    {
        FvHeader h;
        reader.skip(16); // zero vector
        h.fileSystemGuid = EfiGuid::decode(reader);
        h.fvLength = reader.u64();
        h.signature = reader.u32();
        reader.skip(4); // attributes
        reader.skip(2); // header length
        reader.skip(2); // checksum
        h.extHeaderOffset = reader.u16();
        reader.skip(2); // reserved, revision
        return h;
    }
};

/** @brief EFI_FIRMWARE_VOLUME_EXT_HEADER. */
struct FvExtHeader
{
    static constexpr size_t wireSize = 20;

    EfiGuid fvName;
    uint32_t extHeaderSize = 0;

    static FvExtHeader decode(wire::ByteReader& reader)
    {
        FvExtHeader extHeader;
        extHeader.fvName = EfiGuid::decode(reader);
        extHeader.extHeaderSize = reader.u32();
        return extHeader;
    }
};

/** @brief EFI_FFS_FILE_HEADER. */
struct FfsFileHeader
{
    static constexpr size_t wireSize = 24;

    EfiGuid name;
    uint8_t type = 0;
    uint8_t attributes = 0;
    uint32_t size = 0; ///< 24 bits on the wire.

    static FfsFileHeader decode(wire::ByteReader& reader)
    {
        FfsFileHeader fileHeader;
        fileHeader.name = EfiGuid::decode(reader);
        reader.skip(2); // integrity check
        fileHeader.type = reader.u8();
        fileHeader.attributes = reader.u8();
        fileHeader.size = reader.u16();
        fileHeader.size |= static_cast<uint32_t>(reader.u8()) << 16;
        reader.skip(1); // state
        return fileHeader;
    }
};

template <typename T>
    requires wire::Decodable<T>
std::optional<T> readAt(const FlashReader& rom, uint64_t offset)
{
    std::array<uint8_t, T::wireSize> raw{};
    if (!rom.read(offset, raw))
    {
        return std::nullopt;
    }

    wire::ByteReader reader(raw);
    return T::decode(reader);
}

uint64_t alignUp(uint64_t value, uint64_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

struct Payload
{
    uint64_t offset;
    uint64_t size;
};

std::optional<Payload> filePayload(const FlashReader& rom, uint64_t offset,
                                   const FfsFileHeader& file)
{
    Payload p{offset + FfsFileHeader::wireSize,
              file.size - FfsFileHeader::wireSize};

    if (file.type != fileTypeFreeform || p.size <= 4)
    {
        return p;
    }

    // [u24 size][u8 type]
    std::array<uint8_t, 4> section{};

    if (!rom.read(p.offset, section))
    {
        lg2::error("UEFI FV: section header read failed");
        return std::nullopt;
    }

    if (section[3] == sectionRaw)
    {
        p.offset += section.size();
        p.size -= section.size();
    }
    else if (section[3] == sectionGuidDefined)
    {
        if (p.size <= guidSectionHeaderSize)
        {
            return std::nullopt;
        }

        p.offset += guidSectionHeaderSize;
        p.size -= guidSectionHeaderSize;
    }

    return p;
}

/** @brief Walks the files of a firmware volume.
 *
 *  @param[in] fileOffset - Offset of the first file.
 *  @param[in] fvEnd - End offset of the firmware volume.
 *
 *  @return The payload of fileGuid, or std::nullopt if it is not found or
 *          cannot be read.
 */
std::optional<std::vector<uint8_t>> findFile(
    const FlashReader& rom, uint64_t fileOffset, uint64_t fvEnd,
    const EfiGuid& fileGuid)
{
    while (fileOffset + FfsFileHeader::wireSize < fvEnd)
    {
        fileOffset = alignUp(fileOffset, 8);
        auto file = readAt<FfsFileHeader>(rom, fileOffset);
        if (!file || file->name == allOnesGuid ||
            file->size < FfsFileHeader::wireSize)
        {
            return std::nullopt;
        }

        if (file->name == fileGuid &&
            (file->attributes & ffsAttribLargeFile) == 0)
        {
            auto payload = filePayload(rom, fileOffset, *file);
            if (!payload)
            {
                return std::nullopt;
            }

            if (payload->size > maxFfsPayload)
            {
                lg2::error("UEFI FV: file of {SZ} bytes exceeds the limit",
                           "SZ", payload->size);
                return std::nullopt;
            }

            std::vector<uint8_t> data(payload->size);
            if (!rom.read(payload->offset, data))
            {
                lg2::error("UEFI FV: read failed at offset {OFF}", "OFF",
                           lg2::hex, payload->offset);
                return std::nullopt;
            }

            lg2::info("UEFI FV: extracted {SZ} bytes", "SZ", data.size());
            return data;
        }

        fileOffset += file->size;
    }
    return std::nullopt;
}

} // namespace

std::vector<uint8_t> extractFfsFile(
    const FlashReader& rom, const EfiGuid& fvGuid, const EfiGuid& fileGuid)
{
    const uint64_t romSize = rom.size();
    uint64_t fvOffset = 0;
    while (fvOffset + FvHeader::wireSize < romSize)
    {
        auto fv = readAt<FvHeader>(rom, fvOffset);
        if (!fv)
        {
            break;
        }

        if (fv->signature != fvhSignature)
        {
            fvOffset += fvAlignment;
            continue;
        }

        // Volumes are 64 KiB aligned. Clamp the length first, so a corrupt
        // one cannot overflow the offset.
        const uint64_t fvLength = std::min(fv->fvLength, romSize - fvOffset);
        const uint64_t step =
            std::max(alignUp(fvLength, fvAlignment), fvAlignment);
        const uint64_t fvEnd = fvOffset + fvLength;

        if (fv->fileSystemGuid != ffs2Guid || fv->extHeaderOffset == 0)
        {
            fvOffset += step;
            continue;
        }

        auto ext = readAt<FvExtHeader>(rom, fvOffset + fv->extHeaderOffset);
        if (!ext || ext->fvName != fvGuid)
        {
            fvOffset += step;
            continue;
        }

        lg2::info("UEFI FV: found matching volume at offset {OFF}", "OFF",
                  lg2::hex, fvOffset);
        if (auto data = findFile(
                rom, fvOffset + fv->extHeaderOffset + ext->extHeaderSize, fvEnd,
                fileGuid))
        {
            return std::move(*data);
        }

        fvOffset += step;
    }

    return {};
}

} // namespace chif
