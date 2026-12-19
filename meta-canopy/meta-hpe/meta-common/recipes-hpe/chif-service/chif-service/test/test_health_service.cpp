// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "health_service.hpp"
#include "protocol.hpp"
#include "wire_helpers.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

using namespace chif;

class HealthServiceTest : public ::testing::Test
{
  protected:
    /** @brief Builds a health request.
     *
     *  Health requests have header command 0 and the type in the first
     *  payload byte.
     */
    static std::vector<uint8_t> makeRequest(std::span<const uint8_t> payload,
                                            uint16_t seq = 7)
    {
        auto pkt = test::makePacket(healthServiceId, 0, payload, seq);
        pkt[7] = 0; // version
        return pkt;
    }

    int handle(std::span<const uint8_t> packet)
    {
        return test::handleInto(service, packet, resp);
    }

    HealthService service;
    std::array<uint8_t, maxPacketSize> resp{};
};

TEST_F(HealthServiceTest, LedSetEchoesTypeWithoutResponseBit)
{
    // Set health LED (2) to amber: type, version, LED, op, state, color
    const std::array<uint8_t, 7> req = {0x14, 0x01, 0x02, 0x02,
                                        0x01, 0x01, 0x00};
    auto pkt = makeRequest(req);

    int n = handle(pkt);
    ASSERT_EQ(n, 12);

    auto hdr = test::parseHeader(resp);
    EXPECT_EQ(hdr.size, 12);
    EXPECT_EQ(hdr.sequence, 7);
    EXPECT_EQ(hdr.command, 0x14);
    EXPECT_EQ(hdr.serviceId, healthServiceId);
    EXPECT_EQ(resp[8], 0x14);
    EXPECT_EQ(resp[9], 0x01);
    EXPECT_EQ(resp[10], 0x02);
    EXPECT_EQ(resp[11], 0x00);
}

TEST_F(HealthServiceTest, LedGetUnknownLedFails)
{
    const std::array<uint8_t, 5> req = {0x14, 0x01, 0x03, 0x01, 0x00};
    auto pkt = makeRequest(req);

    ASSERT_EQ(handle(pkt), 12);
    EXPECT_EQ(resp[11], 0x01);
}

TEST_F(HealthServiceTest, PostFlagsReply)
{
    const std::array<uint8_t, 1> req = {0x1D};
    auto pkt = makeRequest(req);

    ASSERT_EQ(handle(pkt), 10);
    EXPECT_EQ(test::parseHeader(resp).command, 0x1D);
    EXPECT_EQ(resp[8], 0x1D);
    EXPECT_EQ(resp[9], 0x00);
}

TEST_F(HealthServiceTest, UnsupportedTypeGetsHeaderOnlyReply)
{
    const std::array<uint8_t, 4> req = {0x15, 0x00, 0x00, 0x00};
    auto pkt = makeRequest(req);

    ASSERT_EQ(handle(pkt), 8);
    EXPECT_EQ(test::parseHeader(resp).command, 0x15);
}
