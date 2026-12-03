// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "net_config.hpp"
#include "net_packets.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"

#include <sdbusplus/bus.hpp>

#include <string>

namespace chif
{

namespace
{

NetworkConfig query(sdbusplus::bus_t* bus, const std::string& iface)
{
    return bus != nullptr ? queryNetworkConfig(*bus, iface) : NetworkConfig{};
}

} // namespace

void SmifService::ipv4Config(const Request& /*req*/, Writer& writer)
{
    net::encodeIpv4Config(query(bus, netInterface), writer);
}

void SmifService::nicConfig(const Request& /*req*/, Writer& writer)
{
    net::encodeNicConfig(query(bus, netInterface), writer);
}

void SmifService::ipv6Config(const Request& /*req*/, Writer& writer)
{
    net::encodeIpv6Config(query(bus, netInterface), writer);
}

} // namespace chif
