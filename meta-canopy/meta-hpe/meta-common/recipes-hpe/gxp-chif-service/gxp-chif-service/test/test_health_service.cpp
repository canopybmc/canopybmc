// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "health_service.hpp"
#include "packet.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include <gtest/gtest.h>

using namespace chif;

class HealthServiceTest : public ::testing::Test
{
  protected:
    // Health requests have header command 0 and the type in the first
    // payload byte.
    static std::vector<uint8_t> makeRequest(std::span<const uint8_t> payload,
                                            uint16_t seq = 7)
    {
        std::vector<uint8_t> pkt(sizeof(ChifPktHeader) + payload.size());
        ChifPktHeader hdr{};
        hdr.pktSize = static_cast<uint16_t>(pkt.size());
        hdr.sequence = seq;
        hdr.command = 0;
        hdr.serviceId = healthServiceId;
        std::memcpy(pkt.data(), &hdr, sizeof(hdr));
        std::memcpy(pkt.data() + sizeof(hdr), payload.data(), payload.size());
        return pkt;
    }

    HealthService service_;
    std::array<uint8_t, maxPacketSize> resp_{};
};

TEST_F(HealthServiceTest, LedSetEchoesTypeWithoutResponseBit)
{
    // Set health LED (2) to amber: type, version, LED, op, state, color
    const std::array<uint8_t, 7> req = {0x14, 0x01, 0x02, 0x02,
                                        0x01, 0x01, 0x00};
    auto pkt = makeRequest(req);

    int n = service_.handle(pkt, resp_);
    ASSERT_EQ(n, 12);

    auto hdr = parseHeader(resp_);
    EXPECT_EQ(hdr.pktSize, 12);
    EXPECT_EQ(hdr.sequence, 7);
    EXPECT_EQ(hdr.command, 0x14);
    EXPECT_EQ(hdr.serviceId, healthServiceId);
    EXPECT_EQ(resp_[8], 0x14);
    EXPECT_EQ(resp_[9], 0x01);
    EXPECT_EQ(resp_[10], 0x02);
    EXPECT_EQ(resp_[11], 0x00);
}

TEST_F(HealthServiceTest, LedGetUnknownLedFails)
{
    const std::array<uint8_t, 5> req = {0x14, 0x01, 0x03, 0x01, 0x00};
    auto pkt = makeRequest(req);

    ASSERT_EQ(service_.handle(pkt, resp_), 12);
    EXPECT_EQ(resp_[11], 0x01);
}

TEST_F(HealthServiceTest, PostFlagsReply)
{
    const std::array<uint8_t, 1> req = {0x1D};
    auto pkt = makeRequest(req);

    ASSERT_EQ(service_.handle(pkt, resp_), 10);
    EXPECT_EQ(parseHeader(resp_).command, 0x1D);
    EXPECT_EQ(resp_[8], 0x1D);
    EXPECT_EQ(resp_[9], 0x00);
}

TEST_F(HealthServiceTest, UnsupportedTypeGetsHeaderOnlyReply)
{
    const std::array<uint8_t, 4> req = {0x15, 0x00, 0x00, 0x00};
    auto pkt = makeRequest(req);

    ASSERT_EQ(service_.handle(pkt, resp_), 8);
    EXPECT_EQ(parseHeader(resp_).command, 0x15);
}
