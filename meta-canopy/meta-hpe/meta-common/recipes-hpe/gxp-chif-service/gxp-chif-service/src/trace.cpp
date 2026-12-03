// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "trace.hpp"

#include "protocol.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <ranges>
#include <span>
#include <string>

namespace chif
{

std::string hexdump(std::span<const uint8_t> data, size_t maxBytes)
{
    constexpr size_t perLine = 16;
    const auto shown = data.first(std::min(data.size(), maxBytes));

    std::string out;
    auto it = std::back_inserter(out);

    for (auto [row, bytes] :
         shown | std::views::chunk(perLine) | std::views::enumerate)
    {
        if (row > 0)
        {
            out += '\n';
        }

        std::format_to(it, "{:04x}:", row * perLine);
        for (auto b : bytes)
        {
            std::format_to(it, " {:02x}", b);
        }
    }

    if (shown.size() < data.size())
    {
        if (!out.empty())
        {
            out += '\n';
        }

        std::format_to(it, "... {} more bytes", data.size() - shown.size());
    }
    return out;
}

void PacketStats::received(const Header& hdr, std::span<const uint8_t> packet)
{
    counters[key(hdr.serviceId, hdr.command)].received++;

    if (traceEnabled)
    {
        lg2::debug("Received a request for service {SVC} command {CMD}, "
                   "sequence {SEQ}, {SIZE} bytes:\n{DATA}",
                   "SVC", lg2::hex, hdr.serviceId, "CMD", lg2::hex, hdr.command,
                   "SEQ", hdr.sequence, "SIZE", packet.size(), "DATA",
                   hexdump(packet));
    }
}

void PacketStats::replied(const Header& req, std::span<const uint8_t> reply)
{
    counters[key(req.serviceId, req.command)].replied++;

    if (traceEnabled)
    {
        lg2::debug("Replied to service {SVC} command {CMD}, sequence {SEQ}, "
                   "{SIZE} bytes:\n{DATA}",
                   "SVC", lg2::hex, req.serviceId, "CMD", lg2::hex, req.command,
                   "SEQ", req.sequence, "SIZE", reply.size(), "DATA",
                   hexdump(reply));
    }
}

void PacketStats::dropped(const Header& req, Error reason)
{
    auto& c = counters[key(req.serviceId, req.command)];

    // Warn once per command, the host may repeat it on every boot.
    if (c.dropped++ == 0 || traceEnabled)
    {
        lg2::warning("Dropping a request for service {SVC} command {CMD}: "
                     "{ERR}",
                     "SVC", lg2::hex, req.serviceId, "CMD", lg2::hex,
                     req.command, "ERR", toString(reason));
    }
}

const PacketStats::Counters* PacketStats::find(uint8_t serviceId,
                                               uint16_t command) const
{
    auto it = counters.find(key(serviceId, command));
    return it == counters.end() ? nullptr : &it->second;
}

void PacketStats::dump() const
{
    lg2::info("CHIF statistics: {COUNT} commands seen, packet trace {TRACE}",
              "COUNT", counters.size(), "TRACE", traceEnabled ? "on" : "off");

    for (const auto& [k, c] : counters)
    {
        lg2::info("Service {SVC} command {CMD}: {RX} received, {TX} replied, "
                  "{DROP} dropped",
                  "SVC", lg2::hex, static_cast<uint8_t>(k >> 16), "CMD",
                  lg2::hex, static_cast<uint16_t>(k), "RX", c.received, "TX",
                  c.replied, "DROP", c.dropped);
    }
}

} // namespace chif
