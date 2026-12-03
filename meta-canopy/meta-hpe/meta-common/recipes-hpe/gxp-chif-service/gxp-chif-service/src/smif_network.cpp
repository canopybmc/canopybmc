// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "net_config.hpp"
#include "net_packets.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"

#include <sdbusplus/bus.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace chif
{

namespace
{

// The packet structs are packed and trivially copyable, so their object
// representation is the wire layout.
template <typename T>
    requires std::is_trivially_copyable_v<T>
std::array<uint8_t, sizeof(T)> rawBytes(const T& value)
{
    return std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
}

NetworkConfig query(sdbusplus::bus_t* bus, const std::string& iface)
{
    return bus != nullptr ? queryNetworkConfig(*bus, iface) : NetworkConfig{};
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
        default:
            return v6SrcStatic;
    }
}

// Selects which BMC address(es) the host displays, based on which address
// families are enabled and whether an IPv4 address is assigned.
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

} // namespace

void SmifService::ipv4Config(const Request& /*req*/, Writer& writer)
{
    const NetworkConfig net = query(bus, netInterface);

    Pkt8006 msg{};
    IodCfg& cfg = msg.cfg;
    cfg.magic = netCfgMagic;
    cfg.version = netCfgVersion;

    IodIntf& intf = cfg.iface[0];
    intf.settings = netSetIpv4Enabled;
    if (!net.v6addrs.empty() || net.v6AcceptRa || net.v6Dhcp)
    {
        intf.settings |= netSetIpv6Enabled;
    }

    if (net.haveV4)
    {
        intf.ipaddr = std::byteswap(net.v4addr);
        intf.ipMask = std::byteswap(net.v4mask);
        intf.gatewayIp = std::byteswap(net.v4gateway);
        intf.status = netStatIpAddr | netStatGateway;

        for (size_t i = 0; i < net.v4dns.size() && i < intf.dnsIp.size(); ++i)
        {
            intf.dnsIp[i] = std::byteswap(net.v4dns[i]);
        }
        if (!net.v4dns.empty())
        {
            intf.status |= netStatDns;
        }

        if (net.v4Dhcp)
        {
            intf.dhcpOptions = netDhcpEnabled;
            intf.dhcpStatus = netDhcpStatIpAddr;
        }
    }

    // std::string::copy truncates to the field size.
    net.hostName.copy(intf.hostName.data(), intf.hostName.size() - 1);
    net.domainName.copy(intf.domainName.data(), intf.domainName.size() - 1);

    writer.bytes(rawBytes(msg));
}

void SmifService::nicConfig(const Request& /*req*/, Writer& writer)
{
    const NetworkConfig net = query(bus, netInterface);

    Pkt8063 msg{};
    msg.nicSettings = nicSettingsDefault;

    std::ranges::copy(net.mac, msg.nicMacAddr.begin());

    if (net.haveV4)
    {
        msg.nicIpaddr = std::byteswap(net.v4addr);
        msg.nicIpMask = std::byteswap(net.v4mask);
        msg.nicGatewayIp = std::byteswap(net.v4gateway);
        msg.nicStatus = netStatIpAddr | netStatGateway;

        for (size_t i = 0; i < net.v4dns.size() && i < std::size(msg.nicDnsIp);
             ++i)
        {
            msg.nicDnsIp[i] = std::byteswap(net.v4dns[i]);
        }

        if (net.v4Dhcp)
        {
            msg.dhcpOptions = netDhcpEnabled;
            msg.dhcpStatus = netDhcpStatIpAddr;
        }
    }

    net.hostName.copy(msg.nicName.data(), msg.nicName.size() - 1);
    net.domainName.copy(msg.nicDomainName.data(), msg.nicDomainName.size() - 1);

    writer.bytes(rawBytes(msg));
}

void SmifService::ipv6Config(const Request& /*req*/, Writer& writer)
{
    const NetworkConfig net = query(bus, netInterface);

    Pkt8120 msg{};

    if (net.haveV4)
    {
        msg.v6options |= v6OptIpv4Enabled;
    }
    if (!net.v6addrs.empty() || net.v6AcceptRa || net.v6Dhcp)
    {
        msg.v6options |= v6OptIpv6Enabled;
    }
    if (net.v6Dhcp)
    {
        msg.dhcpv6options |= dhcpv6Stateful;
    }
    if (net.v6AcceptRa)
    {
        msg.dhcpv6options |= dhcpv6Stateless;
    }

    // Only address[0] is shown, so put the link-local address first.
    std::vector<Ipv6Entry> addrs = net.v6addrs;
    std::ranges::stable_sort(addrs, {}, &Ipv6Entry::origin);

    for (size_t i = 0; i < addrs.size() && i < msg.address.size(); ++i)
    {
        const auto& e = addrs[i];
        std::ranges::copy(e.addr, msg.address[i].addr.begin());
        msg.address[i].prefix = e.prefix;
        msg.address[i].source = v6Source(e.origin);
        msg.address[i].state = v6StatePreferred;
    }

    for (size_t i = 0; i < net.v6dns.size() && i < msg.dns.size(); ++i)
    {
        std::ranges::copy(net.v6dns[i], msg.dns[i].addr.begin());
        msg.dns[i].prefix = v6HostPrefix;
        msg.dns[i].state = v6StateNone;
    }

    if (net.haveV6Gateway)
    {
        std::ranges::copy(net.v6gateway, msg.gateway.addr.begin());
        msg.gateway.prefix = v6HostPrefix;
        msg.gateway.state = v6StateNone;
    }

    msg.postDispCfg = postDisplayConfig(net);

    writer.bytes(rawBytes(msg));
}

} // namespace chif
