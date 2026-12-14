// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "net_config.hpp"
#include "net_packets.hpp"
#include "utils.hpp"
#include "wire.hpp"
#include "wire_helpers.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace chif::test
{
namespace
{

using EncodeFn = void (*)(const NetworkConfig&, wire::ByteWriter&);

/** @brief Encodes into a buffer pre-filled with 0xee.
 *
 *  Bytes the encoder does not write stand out.
 */
std::vector<uint8_t> encode(EncodeFn fn, const NetworkConfig& net, size_t size)
{
    std::vector<uint8_t> buf(size, 0xee);
    wire::ByteWriter w(buf);
    fn(net, w);
    EXPECT_TRUE(w.ok());
    EXPECT_EQ(w.size(), size);
    return buf;
}

NetworkConfig sampleConfig()
{
    NetworkConfig net;
    net.present = true;
    net.mac = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    net.hostName = "bmc";
    net.domainName = "example.com";
    net.haveV4 = true;
    net.v4Dhcp = true;
    net.v4addr = *parseV4("192.168.1.2");
    net.v4mask = prefixToMask4(24);
    net.v4gateway = *parseV4("192.168.1.1");
    net.v4dns = {*parseV4("192.0.2.53")};
    return net;
}

TEST(NetPackets, ReplySizes)
{
    for (const auto& net : {NetworkConfig{}, sampleConfig()})
    {
        encode(net::encodeIpv4Config, net, net::ipv4ConfigSize);
        encode(net::encodeNicConfig, net, net::nicConfigSize);
        encode(net::encodeIpv6Config, net, net::ipv6ConfigSize);
    }
}

TEST(NetPackets, Ipv4ConfigInterface)
{
    auto b = encode(net::encodeIpv4Config, sampleConfig(), net::ipv4ConfigSize);
    EXPECT_EQ(le32(b, 4), net::cfgMagic);
    EXPECT_EQ(le32(b, 8), net::cfgVersion);

    constexpr size_t intf = 4 + 1024;
    EXPECT_EQ(le32(b, intf), net::setIpv4Enabled);
    EXPECT_EQ(le32(b, intf + 4),
              net::statIpAddr | net::statGateway | net::statDns);
    EXPECT_EQ(le32(b, intf + 8), net::dhcpEnabled);
    // IPv4 addresses are little-endian numbers.
    EXPECT_EQ(le32(b, intf + 16), 0xc0a80102U);
    EXPECT_EQ(b[intf + 16], 0x02);
    EXPECT_EQ(le32(b, intf + 20), 0xffffff00U);
    EXPECT_EQ(le32(b, intf + 24), 0xc0a80101U);
    EXPECT_EQ(le32(b, intf + 36), 0xc0000235U);
    EXPECT_EQ(stringAt(b, intf + 96), "bmc");
    EXPECT_EQ(stringAt(b, intf + 159), "example.com");
}

TEST(NetPackets, HostNameIsTruncatedAndTerminated)
{
    auto net = sampleConfig();
    net.hostName = std::string(100, 'h');
    auto b = encode(net::encodeIpv4Config, net, net::ipv4ConfigSize);
    constexpr size_t name = 4 + 1024 + 96;
    EXPECT_EQ(stringAt(b, name), std::string(62, 'h'));
}

TEST(NetPackets, NicConfig)
{
    auto b = encode(net::encodeNicConfig, sampleConfig(), net::nicConfigSize);
    EXPECT_EQ(le32(b, 4), net::nicSettingsDefault);
    // statDns is not reported here.
    EXPECT_EQ(le32(b, 8), net::statIpAddr | net::statGateway);
    EXPECT_EQ(le32(b, 12), 0xc0a80102U);
    EXPECT_EQ(b[20], 0x02);
    EXPECT_EQ(b[25], 0x01);
    EXPECT_EQ(le32(b, 26), 0xc0a80101U);
    EXPECT_EQ(stringAt(b, 98), "bmc");
}

TEST(NetPackets, Ipv6LinkLocalFirst)
{
    auto net = sampleConfig();
    net.v6AcceptRa = true;
    net.v6addrs = {
        {*parseV6("2001:db8::1"), 64, AddrOrigin::dhcp},
        {*parseV6("fe80::1"), 64, AddrOrigin::linkLocal},
    };
    auto b = encode(net::encodeIpv6Config, net, net::ipv6ConfigSize);
    EXPECT_EQ(le32(b, 4), net::v6OptIpv4Enabled | net::v6OptIpv6Enabled);
    EXPECT_EQ(le32(b, 8), net::dhcpv6Stateless);
    // address[0]: link-local, reported as SLAAC
    EXPECT_EQ(b[12], 0xfe);
    EXPECT_EQ(b[12 + 16], 64);
    EXPECT_EQ(b[12 + 17], net::v6SrcSlaac);
    // address[1]: DHCPv6
    EXPECT_EQ(b[32], 0x20);
    EXPECT_EQ(b[32 + 17], net::v6SrcDhcpv6);
    EXPECT_EQ(b[472], net::postDispBoth);
}

TEST(NetPackets, PostDisplayConfig)
{
    NetworkConfig none;
    EXPECT_EQ(encode(net::encodeIpv6Config, none, net::ipv6ConfigSize)[472],
              net::postDispDisabled);

    auto v4 = sampleConfig();
    EXPECT_EQ(encode(net::encodeIpv6Config, v4, net::ipv6ConfigSize)[472],
              net::postDispIpv4);

    auto v6 = sampleConfig();
    v6.haveV4 = false;
    v6.v6addrs = {{*parseV6("fe80::1"), 64, AddrOrigin::linkLocal}};
    EXPECT_EQ(encode(net::encodeIpv6Config, v6, net::ipv6ConfigSize)[472],
              net::postDispIpv6);

    auto hidden = sampleConfig();
    hidden.haveV4 = false;
    EXPECT_EQ(encode(net::encodeIpv6Config, hidden, net::ipv6ConfigSize)[472],
              net::postDispHidden);
}

TEST(NetPackets, ParseV4IsNumeric)
{
    EXPECT_EQ(parseV4("192.0.2.1"), 0xc0000201U);
    EXPECT_FALSE(parseV4("not an address"));
    EXPECT_EQ(prefixToMask4(0), 0U);
    EXPECT_EQ(prefixToMask4(32), 0xffffffffU);
    EXPECT_EQ(prefixToMask4(40), 0xffffffffU);
}

} // namespace
} // namespace chif::test
