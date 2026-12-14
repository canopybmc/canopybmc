// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "net_config.hpp"
#include "net_packets.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"

namespace chif
{

void SmifService::ipv4Config(const Request& /*req*/, Writer& writer)
{
    net::encodeIpv4Config(network.network(), writer);
}

void SmifService::nicConfig(const Request& /*req*/, Writer& writer)
{
    net::encodeNicConfig(network.network(), writer);
}

void SmifService::ipv6Config(const Request& /*req*/, Writer& writer)
{
    net::encodeIpv6Config(network.network(), writer);
}

} // namespace chif
