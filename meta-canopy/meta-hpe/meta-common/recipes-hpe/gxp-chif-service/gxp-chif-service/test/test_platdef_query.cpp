// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

using namespace chif;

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

uint16_t get16(const PlatDefPacket& p, size_t off)
{
    uint16_t v = 0;
    std::memcpy(&v, p.data.data() + off, sizeof(v));
    return v;
}

void putRequest(PlatDefPacket& p, size_t i, uint16_t id, uint16_t off,
                uint16_t len)
{
    PlatDefDataRequest r{id, off, len};
    std::memcpy(p.data.data() + i * sizeof(r), &r, sizeof(r));
}

} // namespace

class PlatDefQueryTest : public ::testing::Test
{
  protected:
    std::vector<uint8_t> platDef = makePlatDef();
    std::unique_ptr<PlatDefPacket> req = std::make_unique<PlatDefPacket>();
    std::unique_ptr<PlatDefPacket> rsp = std::make_unique<PlatDefPacket>();
};

TEST_F(PlatDefQueryTest, ByTypeWithoutOffsetsListsRecordIds)
{
    req->op = platDefOpDownloadByType;
    req->recordId = typeSystemDevice;
    req->timestamp = 0x1234;

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, 0U);
    EXPECT_EQ(rsp->op, platDefOpDownloadByType);
    EXPECT_EQ(rsp->timestamp, 0x1234U);
    ASSERT_EQ(rsp->count, 2);
    EXPECT_EQ(rsp->dataSize, 8U);
    EXPECT_EQ(get16(*rsp, 0), 0x0153);
    EXPECT_EQ(get16(*rsp, 2), 0);
    EXPECT_EQ(get16(*rsp, 4), 0x0155);
    EXPECT_EQ(get16(*rsp, 6), 0);
}

TEST_F(PlatDefQueryTest, ByTypeWithOffsetsReturnsDataPerRecord)
{
    req->op = platDefOpDownloadByType;
    req->recordId = typeSystemDevice;
    req->count = 1;
    putRequest(*req, 0, 0, 0x40, 4);

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, 0U);
    ASSERT_EQ(rsp->count, 2);
    EXPECT_EQ(rsp->dataSize, 16U);
    EXPECT_EQ(get16(*rsp, 8), 0x0155);
    EXPECT_EQ(get16(*rsp, 10), 0x40);
    EXPECT_EQ(rsp->data[12], 0x04);
    EXPECT_EQ(rsp->data[13], 0x15);
    EXPECT_EQ(rsp->data[14], 0xc0);
    EXPECT_EQ(rsp->data[15], 0xa0);
}

TEST_F(PlatDefQueryTest, SpecificReturnsRequestedBytes)
{
    req->op = platDefOpDownloadSpecific;
    req->count = 1;
    putRequest(*req, 0, 0x0155, 0x40, 4);

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, 0U);
    ASSERT_EQ(rsp->count, 1);
    EXPECT_EQ(rsp->dataSize, 8U);
    EXPECT_EQ(get16(*rsp, 0), 0x0155);
    EXPECT_EQ(get16(*rsp, 2), 0x40);
    EXPECT_EQ(rsp->data[4], 0x04);
    EXPECT_EQ(rsp->data[5], 0x15);
    EXPECT_EQ(rsp->data[6], 0xc0);
    EXPECT_EQ(rsp->data[7], 0xa0);
}

TEST_F(PlatDefQueryTest, SpecificSkipsUnknownRecords)
{
    req->op = platDefOpDownloadSpecific;
    req->count = 2;
    putRequest(*req, 0, 0x0999, 0x40, 4);
    putRequest(*req, 1, 0x0153, 0x40, 2);

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, 0U);
    ASSERT_EQ(rsp->count, 1);
    EXPECT_EQ(rsp->dataSize, 6U);
    EXPECT_EQ(get16(*rsp, 0), 0x0153);
    EXPECT_EQ(rsp->data[4], 0x01);
    EXPECT_EQ(rsp->data[5], 0x23);
}

TEST_F(PlatDefQueryTest, SpecificZeroFillsPastRecordEnd)
{
    req->op = platDefOpDownloadSpecific;
    req->count = 1;
    putRequest(*req, 0, 0x0155, 0x9e, 4);

    queryPlatDef(platDef, *req, *rsp);

    ASSERT_EQ(rsp->count, 1);
    EXPECT_EQ(rsp->dataSize, 8U);
    EXPECT_EQ(rsp->data[6], 0);
    EXPECT_EQ(rsp->data[7], 0);
}

TEST_F(PlatDefQueryTest, SpecificRejectsBadCounts)
{
    req->op = platDefOpDownloadSpecific;
    queryPlatDef(platDef, *req, *rsp);
    EXPECT_EQ(rsp->errorCode, static_cast<uint32_t>(PlatDefRc::badRequest));

    req->count = platDefMaxRequests + 1;
    queryPlatDef(platDef, *req, *rsp);
    EXPECT_EQ(rsp->errorCode, static_cast<uint32_t>(PlatDefRc::badRequest));
}

TEST_F(PlatDefQueryTest, SpecificRejectsReplyOverflow)
{
    req->op = platDefOpDownloadSpecific;
    req->count = 2;
    putRequest(*req, 0, 0x0155, 0, 2000);
    putRequest(*req, 1, 0x0155, 0, 2000);

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, static_cast<uint32_t>(PlatDefRc::badRequest));
    EXPECT_EQ(rsp->count, 0);
    EXPECT_EQ(rsp->dataSize, 0U);
}

TEST_F(PlatDefQueryTest, NoPlatDefReportsBusy)
{
    req->op = platDefOpDownloadByType;
    req->recordId = typeSystemDevice;

    queryPlatDef({}, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, static_cast<uint32_t>(PlatDefRc::busy));
    EXPECT_EQ(rsp->count, 0);
}

TEST_F(PlatDefQueryTest, OtherOpsReportNoMoreRecords)
{
    req->op = 0x07;

    queryPlatDef(platDef, *req, *rsp);

    EXPECT_EQ(rsp->errorCode, static_cast<uint32_t>(PlatDefRc::noMoreRecords));
    EXPECT_EQ(rsp->op, 0x07);
}
