// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "chif_daemon.hpp"

#include "channel.hpp"
#include "protocol.hpp"
#include "trace.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <system_error>
#include <utility>

namespace chif
{

ChifDaemon::ChifDaemon(std::unique_ptr<Channel> channel) :
    channel(std::move(channel))
{}

void ChifDaemon::registerHandler(std::unique_ptr<ServiceHandler> handler)
{
    std::erase_if(handlers, [&](const auto& h) {
        return h->serviceId() == handler->serviceId();
    });
    handlers.push_back(std::move(handler));
}

ServiceHandler* ChifDaemon::findHandler(uint8_t serviceId) const
{
    auto it = std::ranges::find(handlers, serviceId, [](const auto& h) {
        return h->serviceId();
    });
    return it == handlers.end() ? nullptr : it->get();
}

std::optional<std::span<const uint8_t>> ChifDaemon::process(
    std::span<const uint8_t> request)
{
    auto req = parseRequest(request);
    if (!req)
    {
        lg2::warning("CHIF: dropping short packet of {SIZE} bytes\n{DATA}",
                     "SIZE", request.size(), "DATA", hexdump(request));
        return std::nullopt;
    }
    const auto& hdr = req->header;
    packetStats.received(hdr, request);

    auto* handler = findHandler(hdr.serviceId);
    if (handler == nullptr)
    {
        packetStats.dropped(hdr, Error::noHandler);
        return std::nullopt;
    }

    auto size = handler->handle(*req, tx);
    if (!size && size.error() == Error::deferred)
    {
        return std::nullopt;
    }
    if (!size)
    {
        packetStats.dropped(hdr, size.error());
        return std::nullopt;
    }

    auto reply = std::span<const uint8_t>(tx).first(*size);
    packetStats.replied(hdr, reply);
    return reply;
}

void ChifDaemon::sendReply(const Header& req, std::span<const uint8_t> reply)
{
    packetStats.replied(req, reply);
    if (auto sent = channel->write(reply); !sent)
    {
        lg2::error("CHIF TX failed: {ERR}", "ERR", sent.error().message());
    }
}

bool ChifDaemon::pump()
{
    auto n = channel->read(rx);
    if (!n)
    {
        if (n.error() != std::errc::resource_unavailable_try_again)
        {
            lg2::error("CHIF read failed: {ERR}", "ERR", n.error().message());
        }
        return false;
    }
    if (*n == 0)
    {
        return false;
    }

    auto reply = process(std::span<const uint8_t>(rx).first(*n));
    if (!reply)
    {
        return true;
    }

    if (auto sent = channel->write(*reply); !sent)
    {
        lg2::error("CHIF TX failed: {ERR}", "ERR", sent.error().message());
    }
    return true;
}

} // namespace chif
