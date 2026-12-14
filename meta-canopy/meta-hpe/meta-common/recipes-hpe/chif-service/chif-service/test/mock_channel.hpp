// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "channel.hpp"

#include <algorithm>
#include <deque>
#include <vector>

namespace chif::test
{

/** @brief In-memory channel for unit testing.
 *
 *  Packets are queued for reading, and written packets are captured for
 *  inspection.
 */
class MockChannel : public Channel
{
  public:
    void enqueue(std::span<const uint8_t> packet)
    {
        pending.emplace_back(packet.begin(), packet.end());
    }

    std::expected<size_t, std::error_code> read(std::span<uint8_t> buf) override
    {
        if (pending.empty())
        {
            return std::unexpected(std::make_error_code(
                std::errc::resource_unavailable_try_again));
        }
        const auto& pkt = pending.front();
        const auto n = std::min(buf.size(), pkt.size());
        std::ranges::copy(std::span(pkt).first(n), buf.begin());
        pending.pop_front();
        return n;
    }

    std::expected<void, std::error_code> write(
        std::span<const uint8_t> packet) override
    {
        written.emplace_back(packet.begin(), packet.end());
        return {};
    }

    std::vector<std::vector<uint8_t>> written;

  private:
    std::deque<std::vector<uint8_t>> pending;
};

} // namespace chif::test
