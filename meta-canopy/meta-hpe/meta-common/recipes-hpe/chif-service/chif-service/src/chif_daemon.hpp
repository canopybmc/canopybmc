// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "channel.hpp"
#include "protocol.hpp"
#include "trace.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace chif
{

class ChifDaemon final : public ReplySink
{
  public:
    explicit ChifDaemon(std::unique_ptr<Channel> channel);

    ChifDaemon(const ChifDaemon&) = delete;
    ChifDaemon& operator=(const ChifDaemon&) = delete;
    ChifDaemon(ChifDaemon&&) = delete;
    ChifDaemon& operator=(ChifDaemon&&) = delete;
    ~ChifDaemon() override = default;

    /** @brief Registers a service handler.
     *
     *  Replaces any prior handler for the same service ID.
     */
    void registerHandler(std::unique_ptr<ServiceHandler> handler);

    /** @brief Handles one request packet.
     *
     *  @param[in] request - The request packet.
     *
     *  @return The reply to send, which stays valid until the next call, or
     *          std::nullopt if there is none.
     */
    std::optional<std::span<const uint8_t>> process(
        std::span<const uint8_t> request);

    /** @brief Sends a reply that a handler deferred. */
    void sendReply(const Header& req, std::span<const uint8_t> reply) override;

    /** @brief Reads one packet from the channel, handles it and sends the
     *         reply.
     *
     *  @return false if no packet was pending.
     */
    bool pump();

    PacketStats& stats() noexcept
    {
        return packetStats;
    }

  private:
    ServiceHandler* findHandler(uint8_t serviceId) const;

    std::unique_ptr<Channel> channel;
    std::vector<std::unique_ptr<ServiceHandler>> handlers;
    PacketStats packetStats;

    std::array<uint8_t, maxPacketSize> rx{};
    std::array<uint8_t, maxPacketSize> tx{};
};

} // namespace chif
