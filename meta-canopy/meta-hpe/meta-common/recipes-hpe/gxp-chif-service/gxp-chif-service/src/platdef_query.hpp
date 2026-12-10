// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <array>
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

#pragma pack(push, 1)

struct PlatDefPacket
{
    uint32_t errorCode;
    uint16_t op;
    uint16_t flags;
    uint32_t dataSize;
    uint32_t dataOffset;
    uint32_t timestamp;
    uint16_t recordId;
    uint16_t count;
    std::array<uint8_t, platDefDataSize> data;
};

struct PlatDefDataRequest
{
    uint16_t recordId;
    uint16_t offset;
    uint16_t length;
};

#pragma pack(pop)

// Answer a request from the decompressed PlatDef records.
// Each reply entry is {u16 recordId, u16 offset, data}. The offset is
// relative to the start of the record, including its header. For a
// by-type request with count 0 the entries are {recordId, 0} only.
void queryPlatDef(std::span<const uint8_t> platDef, const PlatDefPacket& req,
                  PlatDefPacket& rsp);

} // namespace chif
