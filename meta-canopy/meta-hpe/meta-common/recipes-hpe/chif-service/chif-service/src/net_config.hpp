// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "dbus.hpp"

#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/Network/EthernetInterface/common.hpp>
#include <xyz/openbmc_project/Network/IP/common.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace chif
{

/** @brief Origin of an IP address.
 *
 *  Keep the order of the enumerators.
 */
enum class AddrOrigin : uint8_t
{
    linkLocal,
    slaac,
    dhcp,
    stat,
};

struct Ipv6Entry
{
    std::array<uint8_t, 16> addr{};
    uint8_t prefix = 0;
    AddrOrigin origin = AddrOrigin::stat;
};

struct NetworkConfig
{
    bool present = false;

    std::array<uint8_t, 6> mac{};
    std::string hostName;
    std::string domainName;

    bool haveV4 = false;
    bool v4Dhcp = false;
    uint32_t v4addr = 0;
    uint32_t v4mask = 0;
    uint32_t v4gateway = 0;
    std::vector<uint32_t> v4dns;

    bool v6Dhcp = false;
    bool v6AcceptRa = false;
    bool haveV6Gateway = false;
    std::array<uint8_t, 16> v6gateway{};
    std::vector<Ipv6Entry> v6addrs;
    std::vector<std::array<uint8_t, 16>> v6dns;
};

using EthernetProperties = sdbusplus::common::xyz::openbmc_project::network::
    EthernetInterface::properties_t;
using IpProperties =
    sdbusplus::common::xyz::openbmc_project::network::IP::properties_t;

/** @brief Builds the network configuration from D-Bus properties.
 *
 *  @param[in] eth - The properties of the Ethernet interface.
 *  @param[in] mac - The MAC address of the interface.
 *  @param[in] hostName - The host name of the BMC.
 *  @param[in] ips - The properties of the IP address objects of the
 *                   interface.
 *
 *  @return The configuration.
 */
NetworkConfig makeNetworkConfig(
    const EthernetProperties& eth, const std::string& mac,
    const std::string& hostName, const std::vector<IpProperties>& ips);

/** @brief Source of the BMC network configuration for the SMIF network
 *         commands.
 */
class NetworkProvider
{
  public:
    NetworkProvider() = default;
    NetworkProvider(const NetworkProvider&) = delete;
    NetworkProvider& operator=(const NetworkProvider&) = delete;
    NetworkProvider(NetworkProvider&&) = delete;
    NetworkProvider& operator=(NetworkProvider&&) = delete;
    virtual ~NetworkProvider() = default;

    /** @brief Returns the current network configuration. */
    virtual const NetworkConfig& network() const = 0;
};

/** @brief A fixed network configuration. */
class StaticNetwork final : public NetworkProvider
{
  public:
    explicit StaticNetwork(NetworkConfig config = {}) :
        config(std::move(config))
    {}

    const NetworkConfig& network() const override
    {
        return config;
    }

  private:
    NetworkConfig config;
};

/** @brief The configuration of one interface from phosphor-networkd.
 *
 *  D-Bus signals keep the configuration up to date. The host asks for it
 *  during every POST, so the requests are answered from this cache instead
 *  of a dozen D-Bus calls while the host waits.
 */
class NetworkCache final : public NetworkProvider
{
  public:
    /** @brief Constructs the cache.
     *
     *  @param[in] ctx - The async context.
     *  @param[in] name - The name of the network interface, e.g. "eth0".
     */
    NetworkCache(sdbusplus::async::context& ctx, std::string name);

    const NetworkConfig& network() const override
    {
        return config;
    }

    /** @brief Loads the configuration and follows changes until the context
     *         stops.
     */
    sdbusplus::async::task<> run();

  private:
    sdbusplus::async::task<> refresh();
    sdbusplus::async::task<std::vector<IpProperties>> queryAddresses(
        const std::string& service);

    sdbusplus::async::context& ctx;
    std::string interface;
    std::string path;
    NetworkConfig config;
    dbus::Debouncer refresher;
};

} // namespace chif
