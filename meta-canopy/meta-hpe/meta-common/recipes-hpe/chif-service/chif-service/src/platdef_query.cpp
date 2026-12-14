// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"

#include "wire.hpp"

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace chif
{

namespace
{

constexpr size_t recordHeaderSize = 32;
constexpr uint8_t recordTypeEndOfTable = 0xff;
constexpr size_t entryHeaderSize = 4;
constexpr size_t dataRequestSize = 6;

struct Record
{
    uint8_t type;
    uint16_t id;
    std::span<const uint8_t> bytes;
};

struct DataRequest
{
    uint16_t recordId;
    uint16_t offset;
    uint16_t length;
};

std::optional<Record> recordAt(std::span<const uint8_t> platDef, size_t pos)
{
    if (pos > platDef.size() || platDef.size() - pos < recordHeaderSize)
    {
        return std::nullopt;
    }

    wire::ByteReader reader(platDef.subspan(pos));
    const uint8_t type(reader.u8());
    const size_t size = static_cast<size_t>(reader.u8()) * 16;
    const uint16_t id(reader.u16());

    if (type == recordTypeEndOfTable || size == 0 ||
        size > platDef.size() - pos)
    {
        return std::nullopt;
    }

    return Record{type, id, platDef.subspan(pos, size)};
}

template <typename Fn>
    requires std::predicate<Fn&, const Record&>
void forEachRecord(std::span<const uint8_t> platDef, Fn fn)
{
    size_t pos = 0;
    while (std::optional<Record> rec = recordAt(platDef, pos))
    {
        if (!fn(*rec))
        {
            return;
        }
        pos += rec->bytes.size();
    }
}

std::optional<Record> findRecord(std::span<const uint8_t> platDef, uint16_t id)
{
    std::optional<Record> found;
    forEachRecord(platDef, [&](const Record& rec) {
        if (rec.id == id)
        {
            found = rec;
            return false;
        }
        return true;
    });
    return found;
}

DataRequest requestAt(const PlatDefRequest& req, size_t i)
{
    wire::ByteReader reader(req.data);
    reader.skip(i * dataRequestSize);

    DataRequest dataReq{};
    dataReq.recordId = reader.u16();
    dataReq.offset = reader.u16();
    dataReq.length = reader.u16();
    return dataReq;
}

class EntryWriter
{
  public:
    explicit EntryWriter(std::span<uint8_t> data) : writer(data) {}

    bool fits(size_t len) const
    {
        return len <= writer.remaining();
    }

    /** @brief Appends {recordId, offset} and length bytes of the record at
     *         offset.
     *
     *  Bytes past the end of the record read as zero.
     */
    void append(const Record& rec, uint16_t offset, uint16_t length)
    {
        writer.u16(rec.id).u16(offset);
        const std::span<const unsigned char> bytes =
            offset < rec.bytes.size()
                ? rec.bytes.subspan(offset).first(
                      std::min<size_t>(length, rec.bytes.size() - offset))
                : std::span<const uint8_t>{};
        writer.bytes(bytes).zeros(length - bytes.size());
        count++;
    }

    PlatDefResult result() const
    {
        return {PlatDefRc::ok, static_cast<uint32_t>(writer.size()), count};
    }

  private:
    wire::ByteWriter writer;
    uint16_t count = 0;
};

PlatDefResult downloadSpecific(std::span<const uint8_t> platDef,
                               const PlatDefRequest& req,
                               std::span<uint8_t> data)
{
    if (req.count == 0 || req.count > platDefMaxRequests)
    {
        return {.rc = PlatDefRc::badRequest};
    }

    EntryWriter out(data);
    for (size_t i = 0; i < req.count; i++)
    {
        DataRequest dataReq(requestAt(req, i));
        std::optional<Record> rec(findRecord(platDef, dataReq.recordId));
        if (!rec)
        {
            continue;
        }

        if (!out.fits(entryHeaderSize + dataReq.length))
        {
            return {.rc = PlatDefRc::badRequest};
        }

        out.append(*rec, dataReq.offset, dataReq.length);
    }
    return out.result();
}

PlatDefResult downloadByType(std::span<const uint8_t> platDef,
                             const PlatDefRequest& req, std::span<uint8_t> data)
{
    if (req.count > platDefMaxRequests)
    {
        return {.rc = PlatDefRc::badRequest};
    }

    size_t perRecord = entryHeaderSize;
    if (req.count > 0)
    {
        perRecord = 0;
        for (size_t i = 0; i < req.count; i++)
        {
            perRecord += entryHeaderSize + requestAt(req, i).length;
        }
    }

    EntryWriter out(data);
    forEachRecord(platDef, [&](const Record& rec) {
        if (rec.type != req.recordId)
        {
            return true;
        }

        if (!out.fits(perRecord))
        {
            return false;
        }

        if (req.count == 0)
        {
            out.append(rec, 0, 0);
            return true;
        }

        for (size_t i = 0; i < req.count; i++)
        {
            DataRequest dataReq(requestAt(req, i));
            out.append(rec, dataReq.offset, dataReq.length);
        }

        return true;
    });
    return out.result();
}

} // namespace

PlatDefRequest PlatDefRequest::decode(std::span<const uint8_t> payload) noexcept
{
    wire::ByteReader reader(payload);
    PlatDefRequest req;

    reader.skip(sizeof(uint32_t)); // error code
    req.op = reader.u16();
    req.flags = reader.u16();
    reader.skip(sizeof(uint32_t)); // data size
    req.dataOffset = reader.u32();
    req.timestamp = reader.u32();
    req.recordId = reader.u16();
    req.count = reader.u16();

    if (reader.ok())
    {
        const std::span<const uint8_t> rest(reader.rest());
        req.data = rest.first(std::min(rest.size(), platDefDataSize));
    }

    return req;
}

PlatDefResult queryPlatDef(std::span<const uint8_t> platDef,
                           const PlatDefRequest& req, wire::ByteWriter& writer)
{
    const size_t base = writer.size();
    writer
        .u32(0) // error code, patched below
        .u16(req.op)
        .u16(req.flags)
        .u32(0) // data size, patched below
        .u32(req.dataOffset)
        .u32(req.timestamp)
        .u16(req.recordId)
        .u16(0); // count, patched below

    std::span<uint8_t> data(writer.reserve(platDefDataSize));
    if (!writer.ok())
    {
        return {.rc = PlatDefRc::badRequest};
    }

    PlatDefResult result{.rc = PlatDefRc::noMoreRecords};
    if (req.op == platDefOpDownloadSpecific ||
        req.op == platDefOpDownloadByType)
    {
        if (platDef.empty())
        {
            result.rc = PlatDefRc::busy;
        }
        else if (req.op == platDefOpDownloadSpecific)
        {
            result = downloadSpecific(platDef, req, data);
        }
        else
        {
            result = downloadByType(platDef, req, data);
        }
    }

    if (result.rc != PlatDefRc::ok)
    {
        result.dataSize = 0;
        result.count = 0;
    }
    std::ranges::fill(data.subspan(result.dataSize), uint8_t{0});

    writer.patch(base, static_cast<uint32_t>(result.rc))
        .patch(base + 8, result.dataSize)
        .patch(base + 22, result.count);
    return result;
}

} // namespace chif
