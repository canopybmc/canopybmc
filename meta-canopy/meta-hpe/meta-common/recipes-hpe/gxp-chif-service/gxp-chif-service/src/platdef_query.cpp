// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace chif
{

namespace
{

constexpr size_t recordHeaderSize = 32;
constexpr uint8_t recordTypeEndOfTable = 0xff;

struct Record
{
    uint8_t type;
    uint16_t id;
    std::span<const uint8_t> bytes;
};

std::optional<Record> recordAt(std::span<const uint8_t> platDef, size_t pos)
{
    if (pos + recordHeaderSize > platDef.size())
    {
        return std::nullopt;
    }

    uint8_t type = platDef[pos];
    size_t size = static_cast<size_t>(platDef[pos + 1]) * 16;
    if (type == recordTypeEndOfTable || size == 0 ||
        pos + size > platDef.size())
    {
        return std::nullopt;
    }

    uint16_t id = 0;
    std::memcpy(&id, platDef.data() + pos + 2, sizeof(id));
    return Record{type, id, platDef.subspan(pos, size)};
}

template <typename Fn>
void forEachRecord(std::span<const uint8_t> platDef, Fn fn)
{
    size_t pos = 0;
    while (auto rec = recordAt(platDef, pos))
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

class ReplyWriter
{
  public:
    explicit ReplyWriter(PlatDefPacket& rsp) : rsp_(rsp) {}

    bool fits(size_t len) const
    {
        return pos_ + len <= platDefDataSize;
    }

    // Append {recordId, offset} and length bytes of the record at offset.
    // Bytes past the end of the record read as zero.
    void append(const Record& rec, uint16_t offset, uint16_t length)
    {
        put16(rec.id);
        put16(offset);
        if (offset < rec.bytes.size())
        {
            size_t n = std::min<size_t>(length, rec.bytes.size() - offset);
            std::memcpy(rsp_.data.data() + pos_, rec.bytes.data() + offset, n);
        }
        pos_ += length;
        count_++;
    }

    void finish()
    {
        rsp_.dataSize = static_cast<uint32_t>(pos_);
        rsp_.count = count_;
    }

  private:
    void put16(uint16_t v)
    {
        std::memcpy(rsp_.data.data() + pos_, &v, sizeof(v));
        pos_ += sizeof(v);
    }

    PlatDefPacket& rsp_;
    size_t pos_ = 0;
    uint16_t count_ = 0;
};

constexpr size_t entryHeaderSize = 4;

PlatDefDataRequest requestAt(const PlatDefPacket& req, size_t i)
{
    PlatDefDataRequest r{};
    std::memcpy(&r, req.data.data() + i * sizeof(r), sizeof(r));
    return r;
}

PlatDefRc downloadSpecific(std::span<const uint8_t> platDef,
                           const PlatDefPacket& req, PlatDefPacket& rsp)
{
    if (req.count == 0 || req.count > platDefMaxRequests)
    {
        return PlatDefRc::badRequest;
    }

    ReplyWriter out(rsp);
    for (size_t i = 0; i < req.count; i++)
    {
        auto r = requestAt(req, i);
        auto rec = findRecord(platDef, r.recordId);
        if (!rec)
        {
            continue;
        }
        if (!out.fits(entryHeaderSize + r.length))
        {
            return PlatDefRc::badRequest;
        }
        out.append(*rec, r.offset, r.length);
    }
    out.finish();
    return PlatDefRc::ok;
}

PlatDefRc downloadByType(std::span<const uint8_t> platDef,
                         const PlatDefPacket& req, PlatDefPacket& rsp)
{
    if (req.count > platDefMaxRequests)
    {
        return PlatDefRc::badRequest;
    }

    size_t perRecord = 0;
    for (size_t i = 0; i < req.count; i++)
    {
        perRecord += entryHeaderSize + requestAt(req, i).length;
    }
    if (req.count == 0)
    {
        perRecord = entryHeaderSize;
    }

    ReplyWriter out(rsp);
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
            auto r = requestAt(req, i);
            out.append(rec, r.offset, r.length);
        }
        return true;
    });
    out.finish();
    return PlatDefRc::ok;
}

} // namespace

void queryPlatDef(std::span<const uint8_t> platDef, const PlatDefPacket& req,
                  PlatDefPacket& rsp)
{
    std::memset(&rsp, 0, sizeof(rsp));
    rsp.op = req.op;
    rsp.flags = req.flags;
    rsp.dataOffset = req.dataOffset;
    rsp.timestamp = req.timestamp;
    rsp.recordId = req.recordId;

    PlatDefRc rc = PlatDefRc::noMoreRecords;
    if (req.op == platDefOpDownloadSpecific ||
        req.op == platDefOpDownloadByType)
    {
        if (platDef.empty())
        {
            rc = PlatDefRc::busy;
        }
        else if (req.op == platDefOpDownloadSpecific)
        {
            rc = downloadSpecific(platDef, req, rsp);
        }
        else
        {
            rc = downloadByType(platDef, req, rsp);
        }
    }

    if (rc != PlatDefRc::ok)
    {
        rsp.data.fill(0);
        rsp.dataSize = 0;
        rsp.count = 0;
    }
    rsp.errorCode = static_cast<uint32_t>(rc);
}

} // namespace chif
