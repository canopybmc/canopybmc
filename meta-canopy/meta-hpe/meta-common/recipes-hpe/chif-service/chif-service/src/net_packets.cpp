// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "net_packets.hpp"

#include "net_config.hpp"
#include "wire.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace chif::net
{

namespace
{

constexpr size_t v4DnsSlots = 3;

/** @brief The IPv4 settings shared by the iod_intf and pkt_8063 layouts. */
struct V4Settings
{
    uint32_t status = 0;
    uint32_t dhcpOptions = 0;
    uint32_t dhcpStatus = 0;
    uint32_t addr = 0;
    uint32_t mask = 0;
    uint32_t gateway = 0;
    std::array<uint32_t, v4DnsSlots> dns{};
};

/** @brief Collects the IPv4 settings of a network configuration.
 *
 *  @param[in] net - The network configuration.
 *  @param[in] reportDns - Whether to set statDns. Only iod_intf reports
 *                         statDns.
 */
V4Settings v4Settings(const NetworkConfig& net, bool reportDns)
{
    V4Settings s;
    if (!net.haveV4)
    {
        return s;
    }
    s.addr = net.v4addr;
    s.mask = net.v4mask;
    s.gateway = net.v4gateway;
    s.status = statIpAddr | statGateway;
    std::ranges::copy(
        std::span(net.v4dns).first(std::min(net.v4dns.size(), v4DnsSlots)),
        s.dns.begin());
    if (reportDns && !net.v4dns.empty())
    {
        s.status |= statDns;
    }
    if (net.v4Dhcp)
    {
        s.dhcpOptions = dhcpEnabled;
        s.dhcpStatus = dhcpStatIpAddr;
    }
    return s;
}

bool ipv6Enabled(const NetworkConfig& net)
{
    return !net.v6addrs.empty() || net.v6AcceptRa || net.v6Dhcp;
}

void encodeInterface(const NetworkConfig& net, wire::ByteWriter& w)
{
    const V4Settings v4(v4Settings(net, true));
    uint32_t settings = setIpv4Enabled;

    if (ipv6Enabled(net))
    {
        settings |= setIpv6Enabled;
    }

    w.u32(settings)
        .u32(v4.status)
        .u32(v4.dhcpOptions)
        .u32(v4.dhcpStatus)
        .u32(v4.addr)
        .u32(v4.mask)
        .u32(v4.gateway)
        .zeros(2 * sizeof(uint32_t)); // WINS
                                      //
    for (unsigned int dns : v4.dns)
    {
        w.u32(dns);
    }

    w.zeros(2 * sizeof(uint32_t))          // NTP
        .zeros(3 * (3 * sizeof(uint32_t))) // routes: dest, gateway, mask
        .u16(0)                            // VLAN ID
        .u16(0)                            // QoS
        .fixedString(net.hostName, 63)
        .fixedString(net.domainName, 193)
        .zeros(64) // DHCP parameters
        .u8(0)     // DHCP client ID length
        .zeros(16) // DHCP client ID
        .zeros(75) // reserved
        .u32(0);   // kernel
}

uint8_t v6Source(AddrOrigin o)
{
    switch (o)
    {
        case AddrOrigin::linkLocal:
        case AddrOrigin::slaac:
            return v6SrcSlaac;
        case AddrOrigin::dhcp:
            return v6SrcDhcpv6;
        case AddrOrigin::stat:
            break;
    }
    return v6SrcStatic;
}

/** @brief Selects which BMC addresses the host displays.
 *
 *  The choice depends on which address families are enabled and whether an
 *  IPv4 address is assigned.
 */
uint8_t postDisplayConfig(const NetworkConfig& net)
{
    if (!net.present)
    {
        return postDispDisabled;
    }

    const bool v4 = net.haveV4 && net.v4addr != 0;
    if (net.v6addrs.empty())
    {
        return v4 ? postDispIpv4 : postDispHidden;
    }

    return v4 ? postDispBoth : postDispIpv6;
}

/** @brief Encodes one v6_addr entry.
 *
 *  Layout, 20 bytes: [16 address][u8 prefix][u8 source][u8 state][reserved].
 */
void encodeV6(wire::ByteWriter& w, std::span<const uint8_t, 16> addr,
              uint8_t prefix, uint8_t source, uint8_t state)
{
    w.bytes(addr).u8(prefix).u8(source).u8(state).u8(0);
}

void encodeV6Empty(wire::ByteWriter& w, size_t count = 1)
{
    w.zeros(20 * count);
}

} // namespace

void encodeIpv4Config(const NetworkConfig& net, wire::ByteWriter& w)
{
    // [u32 error] iod_cfg: [u32 magic][u32 version][u32 checksum]
    // [u32 sequence][u32 settings][u8 physel][u8 sideband][u8 channel]
    // [u8 package][u8 hidden port][999 reserved][2 x iod_intf]
    w.u32(0)
        .u32(cfgMagic)
        .u32(cfgVersion)
        .u32(0)
        .u32(0)
        .u32(0)
        .zeros(5)
        .zeros(999);
    encodeInterface(net, w);
    w.zeros(512); // second interface, unused
}

void encodeNicConfig(const NetworkConfig& net, wire::ByteWriter& w)
{
    const V4Settings v4(v4Settings(net, false));

    w.u32(0)
        .u32(nicSettingsDefault)
        .u32(v4.status)
        .u32(v4.addr)
        .u32(v4.mask)
        .bytes(net.mac)
        .u32(v4.gateway)
        .zeros(2 * sizeof(uint32_t)); // WINS

    for (unsigned int dns : v4.dns)
    {
        w.u32(dns);
    }

    w.u32(0) // DHCP server
        .u32(v4.dhcpOptions)
        .u32(v4.dhcpStatus)
        .u32(0)                            // front NIC address
        .u32(0)                            // front NIC mask
        .u32(0)                            // front NIC settings
        .zeros(3 * (2 * sizeof(uint32_t))) // routes: dest, gateway
        .fixedString(net.hostName, 50)
        .fixedString(net.domainName, 128);
}

void encodeIpv6Config(const NetworkConfig& net, wire::ByteWriter& w)
{
    constexpr size_t addrSlots = 12;
    constexpr size_t dnsSlots = 3;

    uint32_t options = 0;
    if (net.haveV4)
    {
        options |= v6OptIpv4Enabled;
    }

    if (ipv6Enabled(net))
    {
        options |= v6OptIpv6Enabled;
    }

    uint32_t dhcpOptions = 0;
    if (net.v6Dhcp)
    {
        dhcpOptions |= dhcpv6Stateful;
    }

    if (net.v6AcceptRa)
    {
        dhcpOptions |= dhcpv6Stateless;
    }

    w.u32(0).u32(options).u32(dhcpOptions);

    // Only address[0] is shown, so put the link-local address first.
    std::vector<Ipv6Entry> addrs = net.v6addrs;
    std::ranges::stable_sort(addrs, {}, &Ipv6Entry::origin);

    const auto shown = std::min(addrs.size(), addrSlots);
    for (const auto& e : std::span(addrs).first(shown))
    {
        encodeV6(w, e.addr, e.prefix, v6Source(e.origin), v6StatePreferred);
    }

    encodeV6Empty(w, addrSlots - shown);

    w.zeros(5 * sizeof(uint32_t)); // reserved

    const auto dns = std::min(net.v6dns.size(), dnsSlots);
    for (const auto& addr : std::span(net.v6dns).first(dns))
    {
        encodeV6(w, addr, v6HostPrefix, v6SrcStatic, v6StateNone);
    }

    encodeV6Empty(w, dnsSlots - dns);

    if (net.haveV6Gateway)
    {
        encodeV6(w, net.v6gateway, v6HostPrefix, v6SrcStatic, v6StateNone);
    }
    else
    {
        encodeV6Empty(w);
    }

    encodeV6Empty(w, 6); // routes: three destination and gateway pairs
    w.u8(postDisplayConfig(net)).zeros(31);
}

} // namespace chif::net
