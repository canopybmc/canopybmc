// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "wire.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace chif
{

inline constexpr uint16_t platDefOpDownloadSpecific = 0x09;
inline constexpr uint16_t platDefOpDownloadByType = 0x0b;

enum class PlatDefRc : uint32_t
{
    ok = 0,
    busy = 1,
    badRequest = 3,
    noMoreRecords = 6,
};

inline constexpr size_t platDefDataSize = 4000;
inline constexpr uint16_t platDefMaxRequests = 500;

/** @brief Header size of the SMIF 0x0200 request and reply payload.
 *
 *  Layout: [u32 error][u16 op][u16 flags][u32 data size][u32 data offset]
 *  [u32 timestamp][u16 record ID][u16 count][4000 data].
 */
inline constexpr size_t platDefHeaderSize = 24;
inline constexpr size_t platDefPacketSize = platDefHeaderSize + platDefDataSize;

/** @brief A SMIF 0x0200 PlatDef request.
 *
 *  For a by-type request, recordId is the record type. The data holds count
 *  entries of [u16 record ID][u16 offset][u16 length], each requesting length
 *  bytes at offset of a record.
 */
struct PlatDefRequest
{
    uint16_t op = 0;
    uint16_t flags = 0;
    uint32_t dataOffset = 0;
    uint32_t timestamp = 0;
    uint16_t recordId = 0;
    uint16_t count = 0;
    std::span<const uint8_t> data;

    /** @brief Decodes a request payload.
     *
     *  Missing fields of a short request read as zero.
     */
    static PlatDefRequest decode(std::span<const uint8_t> payload) noexcept;
};

struct PlatDefResult
{
    PlatDefRc rc = PlatDefRc::ok;
    uint32_t dataSize = 0;
    uint16_t count = 0;
};

/** @brief Answers a SMIF 0x0200 request from the decompressed PlatDef
 *         records.
 *
 *  Each reply entry is {u16 recordId, u16 offset, data}. The offset is
 *  relative to the start of the record, including its header. For a by-type
 *  request with count 0 the entries are {recordId, 0} only. On an error, the
 *  data is all zero.
 *
 *  @param[in] platDef - The decompressed PlatDef records.
 *  @param[in] req - The request.
 *  @param[out] writer - Receives the platDefPacketSize-byte reply payload.
 */
PlatDefResult queryPlatDef(std::span<const uint8_t> platDef,
                           const PlatDefRequest& req, wire::ByteWriter& writer);

} // namespace chif
