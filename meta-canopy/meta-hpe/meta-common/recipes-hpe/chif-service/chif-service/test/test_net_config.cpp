// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "net_config.hpp"

#include <xyz/openbmc_project/Network/EthernetInterface/common.hpp>
#include <xyz/openbmc_project/Network/IP/common.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace chif
{
namespace
{

using DHCPConf = sdbusplus::common::xyz::openbmc_project::network::
    EthernetInterface::DHCPConf;
using IP = sdbusplus::common::xyz::openbmc_project::network::IP;

/** @brief Builds the properties of an IP address object. */
IpProperties ip(std::string addr, uint8_t prefix, IP::AddressOrigin origin,
                IP::Protocol type)
{
    IpProperties p;
    p.address = std::move(addr);
    p.prefix_length = prefix;
    p.origin = origin;
    p.type = type;
    return p;
}

TEST(NetworkConfig, FromProperties)
{
    EthernetProperties eth;
    eth.dhcp_enabled = DHCPConf::both;
    eth.i_pv6_accept_ra = true;
    eth.domain_name = {"example.com", "other.example"};
    eth.default_gateway = "192.168.1.1";
    eth.default_gateway6 = "fe80::1";
    eth.nameservers = {"192.0.2.53", "2001:db8::53", "bogus"};

    auto cfg = makeNetworkConfig(
        eth, "02:00:00:00:00:01", "bmc",
        {ip("169.254.1.2", 16, IP::AddressOrigin::LinkLocal,
            IP::Protocol::IPv4),
         ip("192.168.1.2", 24, IP::AddressOrigin::DHCP, IP::Protocol::IPv4),
         ip("10.0.0.2", 8, IP::AddressOrigin::LinkLocal, IP::Protocol::IPv4),
         ip("fe80::2", 64, IP::AddressOrigin::LinkLocal, IP::Protocol::IPv6),
         ip("2001:db8::2", 64, IP::AddressOrigin::SLAAC, IP::Protocol::IPv6)});

    EXPECT_TRUE(cfg.present);
    EXPECT_TRUE(cfg.v4Dhcp);
    EXPECT_TRUE(cfg.v6Dhcp);
    EXPECT_TRUE(cfg.v6AcceptRa);
    EXPECT_EQ(cfg.mac, (std::array<uint8_t, 6>{2, 0, 0, 0, 0, 1}));
    EXPECT_EQ(cfg.hostName, "bmc");
    EXPECT_EQ(cfg.domainName, "example.com");

    // The routable address wins over link-local ones, before and after it.
    ASSERT_TRUE(cfg.haveV4);
    EXPECT_EQ(cfg.v4addr, 0xc0a80102U);
    EXPECT_EQ(cfg.v4mask, 0xffffff00U);
    EXPECT_EQ(cfg.v4gateway, 0xc0a80101U);
    EXPECT_EQ(cfg.v4dns, std::vector<uint32_t>{0xc0000235U});

    ASSERT_EQ(cfg.v6addrs.size(), 2U);
    EXPECT_EQ(cfg.v6addrs[0].origin, AddrOrigin::linkLocal);
    EXPECT_EQ(cfg.v6addrs[1].origin, AddrOrigin::slaac);
    EXPECT_TRUE(cfg.haveV6Gateway);
    EXPECT_EQ(cfg.v6dns.size(), 1U);
}

TEST(NetworkConfig, StaticConfigWithoutAddresses)
{
    EthernetProperties eth;
    eth.dhcp_enabled = DHCPConf::none;
    auto cfg = makeNetworkConfig(eth, "garbage", "", {});
    EXPECT_TRUE(cfg.present);
    EXPECT_FALSE(cfg.v4Dhcp);
    EXPECT_FALSE(cfg.v6Dhcp);
    EXPECT_FALSE(cfg.haveV4);
    EXPECT_FALSE(cfg.haveV6Gateway);
    EXPECT_EQ(cfg.mac, (std::array<uint8_t, 6>{}));
}

TEST(NetworkConfig, StaticNetworkProvider)
{
    NetworkConfig cfg;
    cfg.hostName = "x";
    StaticNetwork provider(cfg);
    EXPECT_EQ(provider.network().hostName, "x");
}

} // namespace
} // namespace chif
