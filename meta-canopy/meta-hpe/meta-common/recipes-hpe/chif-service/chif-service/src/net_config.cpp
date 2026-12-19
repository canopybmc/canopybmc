// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "net_config.hpp"

#include "dbus.hpp"
#include "utils.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/Network/EthernetInterface/client.hpp>
#include <xyz/openbmc_project/Network/IP/client.hpp>
#include <xyz/openbmc_project/Network/MACAddress/client.hpp>
#include <xyz/openbmc_project/Network/SystemConfiguration/client.hpp>
#include <xyz/openbmc_project/ObjectMapper/client.hpp>

#include <chrono>
#include <exception>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace chif
{

namespace
{

namespace network = sdbusplus::client::xyz::openbmc_project::network;
using EthernetInterface = network::EthernetInterface<>;
using MACAddress = network::MACAddress<>;
using IP = network::IP<>;
using SystemConfiguration = network::SystemConfiguration<>;
using ObjectMapper = sdbusplus::client::xyz::openbmc_project::ObjectMapper<>;
using DHCPConf = EthernetInterface::DHCPConf;

constexpr auto networkRoot = "/xyz/openbmc_project/network";
constexpr auto sysConfigPath = "/xyz/openbmc_project/network/config";

/** @brief Delay that coalesces the signals of one network change into one
 *         refresh.
 */
constexpr std::chrono::milliseconds refreshDelay{500};

AddrOrigin mapOrigin(IP::AddressOrigin o)
{
    switch (o)
    {
        case IP::AddressOrigin::DHCP:
            return AddrOrigin::dhcp;
        case IP::AddressOrigin::SLAAC:
            return AddrOrigin::slaac;
        case IP::AddressOrigin::LinkLocal:
            return AddrOrigin::linkLocal;
        default:
            return AddrOrigin::stat;
    }
}

void addAddress(NetworkConfig& cfg, const IpProperties& ip)
{
    const auto origin = mapOrigin(ip.origin);
    if (ip.type == IP::Protocol::IPv4)
    {
        auto v4 = parseV4(ip.address);
        // Prefer the first routable (non-link-local) address.
        if (v4 && (!cfg.haveV4 || origin != AddrOrigin::linkLocal))
        {
            cfg.haveV4 = true;
            cfg.v4addr = *v4;
            cfg.v4mask = prefixToMask4(ip.prefix_length);
            cfg.v4Dhcp = (origin == AddrOrigin::dhcp);
        }
    }
    else if (ip.type == IP::Protocol::IPv6)
    {
        if (auto v6 = parseV6(ip.address))
        {
            cfg.v6addrs.push_back({*v6, ip.prefix_length, origin});
        }
    }
}

} // namespace

NetworkConfig makeNetworkConfig(
    const EthernetProperties& eth, const std::string& mac,
    const std::string& hostName, const std::vector<IpProperties>& ips)
{
    NetworkConfig cfg;
    cfg.present = true;

    const auto conf = eth.dhcp_enabled;
    cfg.v4Dhcp = conf == DHCPConf::both || conf == DHCPConf::v4 ||
                 conf == DHCPConf::v4v6stateless;
    cfg.v6Dhcp = conf == DHCPConf::both || conf == DHCPConf::v6;
    cfg.v6AcceptRa = eth.i_pv6_accept_ra;

    if (auto parsed = parseMac(mac))
    {
        cfg.mac = *parsed;
    }
    cfg.hostName = hostName;
    if (!eth.domain_name.empty())
    {
        cfg.domainName = eth.domain_name.front();
    }

    if (auto v4 = parseV4(eth.default_gateway))
    {
        cfg.v4gateway = *v4;
    }
    if (auto v6 = parseV6(eth.default_gateway6))
    {
        cfg.v6gateway = *v6;
        cfg.haveV6Gateway = true;
    }

    for (const auto& s : eth.nameservers)
    {
        if (auto v4 = parseV4(s))
        {
            cfg.v4dns.push_back(*v4);
        }
        else if (auto v6 = parseV6(s))
        {
            cfg.v6dns.push_back(*v6);
        }
    }

    for (const auto& ip : ips)
    {
        addAddress(cfg, ip);
    }
    return cfg;
}

NetworkCache::NetworkCache(sdbusplus::async::context& ctx, std::string name) :
    ctx(ctx), interface(std::move(name)),
    path(std::format("{}/{}", networkRoot, interface)),
    refresher(ctx, refreshDelay, [this] { return refresh(); })
{}

sdbusplus::async::task<> NetworkCache::run()
{
    // Any signal below the network root: PropertiesChanged of the
    // interface or an address, InterfacesAdded or -Removed of an address.
    namespace rules = sdbusplus::bus::match::rules;
    sdbusplus::async::match changes(
        ctx, rules::type::signal() + rules::path_namespace(networkRoot));

    co_await refresh();
    while (!ctx.stop_requested())
    {
        co_await changes.next();
        refresher.trigger();
    }
}

sdbusplus::async::task<std::vector<IpProperties>> NetworkCache::queryAddresses(
    const std::string& service)
{
    std::vector<IpProperties> ips;
    auto mapper = ObjectMapper(ctx)
                      .service(ObjectMapper::default_service)
                      .path(ObjectMapper::instance_path);
    auto paths = co_await mapper.get_sub_tree_paths(path, 0, {IP::interface});
    for (const auto& ipPath : paths)
    {
        try
        {
            ips.push_back(
                co_await IP(ctx).service(service).path(ipPath).properties());
        }
        catch (const std::exception& e)
        {
            // The address may have gone away in the meantime.
            lg2::debug("Network: skipping {PATH}: {ERR}", "PATH", ipPath, "ERR",
                       e.what());
        }
    }
    co_return ips;
}

sdbusplus::async::task<> NetworkCache::refresh()
{
    auto service =
        co_await dbus::findService(ctx, path, EthernetInterface::interface);
    if (!service)
    {
        if (config.present)
        {
            lg2::warning("Network interface {IF} not found on D-Bus", "IF",
                         interface);
        }
        config = {};
        co_return;
    }

    try
    {
        auto eth = co_await EthernetInterface(ctx)
                       .service(*service)
                       .path(path)
                       .properties();
        auto mac =
            co_await MACAddress(ctx).service(*service).path(path).mac_address();
        auto host = co_await SystemConfiguration(ctx)
                        .service(*service)
                        .path(sysConfigPath)
                        .host_name();
        auto ips = co_await queryAddresses(*service);

        config = makeNetworkConfig(eth, mac, host, ips);
        lg2::debug("Network: {IF} refreshed with {V4} IPv4 and {V6} IPv6 "
                   "addresses",
                   "IF", interface, "V4", config.haveV4 ? 1 : 0, "V6",
                   config.v6addrs.size());
    }
    catch (const std::exception& e)
    {
        lg2::error("Network: failed to read {IF}: {ERR}", "IF", interface,
                   "ERR", e.what());
    }
}

} // namespace chif
