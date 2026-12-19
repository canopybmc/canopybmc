// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "protocol.hpp"
#include "trace.hpp"

#include <array>
#include <cstdint>
#include <numeric>
#include <vector>

#include <gtest/gtest.h>

namespace chif
{
namespace
{

TEST(Hexdump, FormatsLines)
{
    std::vector<uint8_t> data(18);
    std::iota(data.begin(), data.end(), uint8_t{0});
    EXPECT_EQ(hexdump(data),
              "0000: 00 01 02 03 04 05 06 07 08 09 0a 0b 0c 0d 0e 0f\n"
              "0010: 10 11");
}

TEST(Hexdump, CutsOffLongData)
{
    std::vector<uint8_t> data(40, 0xab);
    EXPECT_EQ(hexdump(data, 4), "0000: ab ab ab ab\n... 36 more bytes");
}

TEST(Hexdump, Empty)
{
    EXPECT_EQ(hexdump({}), "");
}

TEST(PacketStats, CountsPerCommand)
{
    PacketStats stats;
    const Header a{.command = 0x0139, .serviceId = 0x00};
    const Header b{.command = 0x0003, .serviceId = 0x02};
    const std::array<uint8_t, 8> pkt{};

    stats.received(a, pkt);
    stats.replied(a, pkt);
    stats.received(a, pkt);
    stats.dropped(a, Error::replyOverflow);
    stats.received(b, pkt);

    const auto* ca = stats.find(0x00, 0x0139);
    ASSERT_NE(ca, nullptr);
    EXPECT_EQ(ca->received, 2U);
    EXPECT_EQ(ca->replied, 1U);
    EXPECT_EQ(ca->dropped, 1U);
    EXPECT_EQ(stats.find(0x02, 0x0003)->received, 1U);
    EXPECT_EQ(stats.find(0x02, 0x0004), nullptr);

    stats.setTrace(true);
    stats.received(b, pkt);
    stats.dump();
    EXPECT_EQ(stats.find(0x02, 0x0003)->received, 2U);
}

} // namespace
} // namespace chif
