// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "protocol.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>

namespace chif
{

/** @brief Formats up to maxBytes of data as hex, 16 bytes per line with
 *         offsets.
 *
 *  Longer data is cut off with a note of how much was left out.
 */
std::string hexdump(std::span<const uint8_t> data, size_t maxBytes = 128);

/** @brief Per-command packet statistics and an optional packet trace.
 *
 *  The trace logs every request and reply with a hexdump at info level, so
 *  it reaches the journal without a debug setup. It is off by default,
 *  since the host sends many packets.
 */
class PacketStats
{
  public:
    struct Counters
    {
        uint64_t received = 0;
        uint64_t replied = 0;
        uint64_t dropped = 0;
    };

    void setTrace(bool enabled) noexcept
    {
        traceEnabled = enabled;
    }

    bool trace() const noexcept
    {
        return traceEnabled;
    }

    void received(const Header& hdr, std::span<const uint8_t> packet);
    void replied(const Header& req, std::span<const uint8_t> reply);
    void dropped(const Header& req, Error reason);

    /** @brief Logs the counters of every command seen so far. */
    void dump() const;

    const Counters* find(uint8_t serviceId, uint16_t command) const;

  private:
    static uint32_t key(uint8_t serviceId, uint16_t command) noexcept
    {
        return static_cast<uint32_t>(serviceId) << 16 | command;
    }

    bool traceEnabled = false;
    /** @brief Ordered, so dump() lists the commands sorted by service and
     *         command.
     */
    std::map<uint32_t, Counters> counters;
};

} // namespace chif
