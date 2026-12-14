// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"
#include "wire.hpp"
#include "wire_helpers.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include <gtest/gtest.h>

namespace chif
{

namespace
{

constexpr uint8_t typeTableData = 0x01;
constexpr uint8_t typeSystemDevice = 0x15;

void addRecord(std::vector<uint8_t>& blob, uint8_t type, uint16_t id,
               size_t size, std::vector<uint8_t> dataAt0x40 = {})
{
    size_t pos = blob.size();
    blob.resize(pos + size);
    blob[pos] = type;
    blob[pos + 1] = static_cast<uint8_t>(size / 16);
    std::memcpy(&blob[pos + 2], &id, sizeof(id));
    std::ranges::copy(dataAt0x40, blob.begin() + pos + 0x40);
}

std::vector<uint8_t> makePlatDef()
{
    std::vector<uint8_t> blob;
    addRecord(blob, typeTableData, 0x0001, 0x70);
    addRecord(blob, typeSystemDevice, 0x0153, 0xa0, {0x01, 0x23, 0x05, 0x00});
    addRecord(blob, 0x0e, 0x0154, 0x50);
    addRecord(blob, typeSystemDevice, 0x0155, 0xa0, {0x04, 0x15, 0xc0, 0xa0});
    blob.resize(blob.size() + 32);
    blob[blob.size() - 32] = 0xff;
    return blob;
}

struct Query
{
    uint16_t op = 0;
    uint16_t recordId = 0;
    uint32_t timestamp = 0;
    uint16_t count = 0;
    /** @brief Entries as {record ID, offset, length}. */
    std::vector<std::array<uint16_t, 3>> entries;

    void add(uint16_t id, uint16_t off, uint16_t len)
    {
        entries.push_back({id, off, len});
        count = static_cast<uint16_t>(entries.size());
    }
};

/** @brief Reply payload accessors. */
struct Reply
{
    std::vector<uint8_t> b;

    uint32_t rc() const
    {
        return test::le32(b, 0);
    }
    uint16_t op() const
    {
        return test::le16(b, 4);
    }
    uint32_t dataSize() const
    {
        return test::le32(b, 8);
    }
    uint32_t timestamp() const
    {
        return test::le32(b, 16);
    }
    uint16_t count() const
    {
        return test::le16(b, 22);
    }
    uint8_t data(size_t i) const
    {
        return b.at(platDefHeaderSize + i);
    }
    uint16_t get16(size_t off) const
    {
        return test::le16(b, platDefHeaderSize + off);
    }
};

Reply run(std::span<const uint8_t> platDef, const Query& q)
{
    test::PacketBuilder p;
    p.u32(0).u16(q.op).u16(0).u32(0).u32(0).u32(q.timestamp);
    p.u16(q.recordId).u16(q.count);
    for (const auto& [id, off, len] : q.entries)
    {
        p.u16(id).u16(off).u16(len);
    }
    p.zeros(platDefPacketSize - p.get().size());

    // Pre-fill to catch bytes the query does not write.
    Reply rsp{std::vector<uint8_t>(platDefPacketSize, 0xee)};
    wire::ByteWriter writer(rsp.b);
    queryPlatDef(platDef, PlatDefRequest::decode(p.get()), writer);
    EXPECT_TRUE(writer.ok());
    EXPECT_EQ(writer.size(), platDefPacketSize);
    return rsp;
}

constexpr auto rc(PlatDefRc r)
{
    return static_cast<uint32_t>(r);
}

} // namespace

class PlatDefQueryTest : public ::testing::Test
{
  protected:
    std::vector<uint8_t> platDef = makePlatDef();
    Query q;
};

TEST_F(PlatDefQueryTest, ByTypeWithoutOffsetsListsRecordIds)
{
    q.op = platDefOpDownloadByType;
    q.recordId = typeSystemDevice;
    q.timestamp = 0x1234;

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), 0U);
    EXPECT_EQ(rsp.op(), platDefOpDownloadByType);
    EXPECT_EQ(rsp.timestamp(), 0x1234U);
    ASSERT_EQ(rsp.count(), 2);
    EXPECT_EQ(rsp.dataSize(), 8U);
    EXPECT_EQ(rsp.get16(0), 0x0153);
    EXPECT_EQ(rsp.get16(2), 0);
    EXPECT_EQ(rsp.get16(4), 0x0155);
    EXPECT_EQ(rsp.get16(6), 0);
}

TEST_F(PlatDefQueryTest, ByTypeWithOffsetsReturnsDataPerRecord)
{
    q.op = platDefOpDownloadByType;
    q.recordId = typeSystemDevice;
    q.add(0, 0x40, 4);

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), 0U);
    ASSERT_EQ(rsp.count(), 2);
    EXPECT_EQ(rsp.dataSize(), 16U);
    EXPECT_EQ(rsp.get16(8), 0x0155);
    EXPECT_EQ(rsp.get16(10), 0x40);
    EXPECT_EQ(rsp.data(12), 0x04);
    EXPECT_EQ(rsp.data(13), 0x15);
    EXPECT_EQ(rsp.data(14), 0xc0);
    EXPECT_EQ(rsp.data(15), 0xa0);
}

TEST_F(PlatDefQueryTest, SpecificReturnsRequestedBytes)
{
    q.op = platDefOpDownloadSpecific;
    q.add(0x0155, 0x40, 4);

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), 0U);
    ASSERT_EQ(rsp.count(), 1);
    EXPECT_EQ(rsp.dataSize(), 8U);
    EXPECT_EQ(rsp.get16(0), 0x0155);
    EXPECT_EQ(rsp.get16(2), 0x40);
    EXPECT_EQ(rsp.data(4), 0x04);
    EXPECT_EQ(rsp.data(5), 0x15);
    EXPECT_EQ(rsp.data(6), 0xc0);
    EXPECT_EQ(rsp.data(7), 0xa0);
}

TEST_F(PlatDefQueryTest, SpecificSkipsUnknownRecords)
{
    q.op = platDefOpDownloadSpecific;
    q.add(0x0999, 0x40, 4);
    q.add(0x0153, 0x40, 2);

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), 0U);
    ASSERT_EQ(rsp.count(), 1);
    EXPECT_EQ(rsp.dataSize(), 6U);
    EXPECT_EQ(rsp.get16(0), 0x0153);
    EXPECT_EQ(rsp.data(4), 0x01);
    EXPECT_EQ(rsp.data(5), 0x23);
}

TEST_F(PlatDefQueryTest, SpecificZeroFillsPastRecordEnd)
{
    q.op = platDefOpDownloadSpecific;
    q.add(0x0155, 0x9e, 4);

    auto rsp = run(platDef, q);

    ASSERT_EQ(rsp.count(), 1);
    EXPECT_EQ(rsp.dataSize(), 8U);
    EXPECT_EQ(rsp.data(6), 0);
    EXPECT_EQ(rsp.data(7), 0);
}

TEST_F(PlatDefQueryTest, SpecificRejectsBadCounts)
{
    q.op = platDefOpDownloadSpecific;
    EXPECT_EQ(run(platDef, q).rc(), rc(PlatDefRc::badRequest));

    q.count = platDefMaxRequests + 1;
    EXPECT_EQ(run(platDef, q).rc(), rc(PlatDefRc::badRequest));
}

TEST_F(PlatDefQueryTest, SpecificRejectsReplyOverflow)
{
    q.op = platDefOpDownloadSpecific;
    q.add(0x0155, 0, 2000);
    q.add(0x0155, 0, 2000);

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), rc(PlatDefRc::badRequest));
    EXPECT_EQ(rsp.count(), 0);
    EXPECT_EQ(rsp.dataSize(), 0U);
    // The entries written before the overflow are cleared again.
    for (size_t i = 0; i < platDefDataSize; ++i)
    {
        ASSERT_EQ(rsp.data(i), 0) << i;
    }
}

TEST_F(PlatDefQueryTest, NoPlatDefReportsBusy)
{
    q.op = platDefOpDownloadByType;
    q.recordId = typeSystemDevice;

    auto rsp = run({}, q);

    EXPECT_EQ(rsp.rc(), rc(PlatDefRc::busy));
    EXPECT_EQ(rsp.count(), 0);
}

TEST_F(PlatDefQueryTest, OtherOpsReportNoMoreRecords)
{
    q.op = 0x07;

    auto rsp = run(platDef, q);

    EXPECT_EQ(rsp.rc(), rc(PlatDefRc::noMoreRecords));
    EXPECT_EQ(rsp.op(), 0x07);
}

TEST_F(PlatDefQueryTest, EmptyRequestGetsFullReply)
{
    std::vector<uint8_t> buf(platDefPacketSize, 0xee);
    wire::ByteWriter writer(buf);
    auto result = queryPlatDef(platDef, PlatDefRequest::decode({}), writer);
    EXPECT_EQ(result.rc, PlatDefRc::noMoreRecords);
    EXPECT_EQ(writer.size(), platDefPacketSize);
    EXPECT_TRUE(std::ranges::none_of(buf, [](uint8_t b) { return b == 0xee; }));
}

} // namespace chif
