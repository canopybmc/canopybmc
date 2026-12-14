// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "channel.hpp"
#include "protocol.hpp"
#include "trace.hpp"

#include <systemd/sd-event.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace chif
{

class ChifDaemon
{
  public:
    explicit ChifDaemon(std::unique_ptr<Channel> channel);

    ChifDaemon(const ChifDaemon&) = delete;
    ChifDaemon& operator=(const ChifDaemon&) = delete;
    ChifDaemon(ChifDaemon&&) = delete;
    ChifDaemon& operator=(ChifDaemon&&) = delete;
    ~ChifDaemon();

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

    /** @brief Runs the packet loop on the given event loop until it exits. */
    void run(sd_event* event);

  private:
    static int onChannelIo(sd_event_source* source, int fd, uint32_t revents,
                           void* userdata);

    ServiceHandler* findHandler(uint8_t serviceId) const;

    std::unique_ptr<Channel> channel;
    std::vector<std::unique_ptr<ServiceHandler>> handlers;
    sd_event_source* ioSource = nullptr;
    PacketStats packetStats;

    std::array<uint8_t, maxPacketSize> rx{};
    std::array<uint8_t, maxPacketSize> tx{};
};

} // namespace chif
