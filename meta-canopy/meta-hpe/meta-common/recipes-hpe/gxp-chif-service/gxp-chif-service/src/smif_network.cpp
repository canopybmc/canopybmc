// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "net_config.hpp"
#include "net_packets.hpp"
#include "packet.hpp"
#include "smif_service.hpp"

#include <sdbusplus/bus.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <vector>

namespace chif
{

namespace
{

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

int SmifService::handleIPv4Config(const ChifPktHeader& hdr,
                                  std::span<uint8_t> response)
{
    const NetworkConfig net = query(bus_, netInterface_);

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
        intf.ip_mask = std::byteswap(net.v4mask);
        intf.gateway_ip = std::byteswap(net.v4gateway);
        intf.status = netStatIpAddr | netStatGateway;

        for (size_t i = 0; i < net.v4dns.size() && i < intf.dns_ip.size(); ++i)
        {
            intf.dns_ip[i] = std::byteswap(net.v4dns[i]);
        }
        if (!net.v4dns.empty())
        {
            intf.status |= netStatDns;
        }

        if (net.v4Dhcp)
        {
            intf.dhcp_options = netDhcpEnabled;
            intf.dhcp_status = netDhcpStatIpAddr;
        }
    }

    // std::string::copy truncates to the field size.
    net.hostName.copy(intf.host_name.data(), intf.host_name.size() - 1);
    net.domainName.copy(intf.domain_name.data(), intf.domain_name.size() - 1);

    return emitResponse(hdr, response, msg);
}

int SmifService::handleNicConfig(const ChifPktHeader& hdr,
                                 std::span<uint8_t> response)
{
    const NetworkConfig net = query(bus_, netInterface_);

    Pkt8063 msg{};
    msg.nic_settings = nicSettingsDefault;

    std::ranges::copy(net.mac, msg.nic_mac_addr.begin());

    if (net.haveV4)
    {
        msg.nic_ipaddr = std::byteswap(net.v4addr);
        msg.nic_ip_mask = std::byteswap(net.v4mask);
        msg.nic_gateway_ip = std::byteswap(net.v4gateway);
        msg.nic_status = netStatIpAddr | netStatGateway;

        for (size_t i = 0;
             i < net.v4dns.size() && i < std::size(msg.nic_dns_ip); ++i)
        {
            msg.nic_dns_ip[i] = std::byteswap(net.v4dns[i]);
        }

        if (net.v4Dhcp)
        {
            msg.dhcp_options = netDhcpEnabled;
            msg.dhcp_status = netDhcpStatIpAddr;
        }
    }

    net.hostName.copy(msg.nic_name.data(), msg.nic_name.size() - 1);
    net.domainName.copy(msg.nic_domain_name.data(),
                        msg.nic_domain_name.size() - 1);

    return emitResponse(hdr, response, msg);
}

int SmifService::handleIPv6Config(const ChifPktHeader& hdr,
                                  std::span<uint8_t> response)
{
    const NetworkConfig net = query(bus_, netInterface_);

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

    msg.post_disp_cfg = postDisplayConfig(net);

    return emitResponse(hdr, response, msg);
}

} // namespace chif
