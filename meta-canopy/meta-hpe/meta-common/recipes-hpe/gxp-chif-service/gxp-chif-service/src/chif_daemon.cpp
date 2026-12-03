// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "chif_daemon.hpp"

#include "channel.hpp"
#include "protocol.hpp"
#include "wire.hpp"

#include <systemd/sd-event.h>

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

ChifDaemon::~ChifDaemon()
{
    sd_event_source_disable_unref(ioSource);
}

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
        lg2::warning("CHIF: dropping short packet of {SIZE} bytes", "SIZE",
                     request.size());
        return std::nullopt;
    }
    const auto& hdr = req->header;

    lg2::debug("CHIF RX: svc={SVC} cmd={CMD} seq={SEQ} size={SZ}", "SVC",
               lg2::hex, hdr.serviceId, "CMD", lg2::hex, hdr.command, "SEQ",
               hdr.sequence, "SZ", request.size());

    auto* handler = findHandler(hdr.serviceId);
    if (handler == nullptr)
    {
        lg2::warning("CHIF: dropping svc={SVC} cmd={CMD}: {ERR}", "SVC",
                     lg2::hex, hdr.serviceId, "CMD", lg2::hex, hdr.command,
                     "ERR", toString(Error::noHandler));
        return std::nullopt;
    }

    auto size = handler->handle(*req, tx);
    if (!size)
    {
        lg2::warning("CHIF {SERVICE}: dropping cmd={CMD}: {ERR}", "SERVICE",
                     handler->name(), "CMD", lg2::hex, hdr.command, "ERR",
                     toString(size.error()));
        return std::nullopt;
    }

    auto reply = std::span<const uint8_t>(tx).first(*size);
    wire::ByteReader r(reply);
    const auto rsp = Header::decode(r);
    lg2::debug("CHIF TX: svc={SVC} cmd={CMD} seq={SEQ} size={SZ}", "SVC",
               lg2::hex, rsp.serviceId, "CMD", lg2::hex, rsp.command, "SEQ",
               rsp.sequence, "SZ", reply.size());
    return reply;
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

void ChifDaemon::run(sd_event* event)
{
    const int fd = channel->pollFd();
    if (fd < 0)
    {
        lg2::error("CHIF channel is not pollable! Cannot continue");
        return;
    }

    if (int r = sd_event_add_io(event, &ioSource, fd, EPOLLIN,
                                &ChifDaemon::onChannelIo, this);
        r < 0)
    {
        lg2::error("Failed to register CHIF io source: {ERR}", "ERR",
                   std::generic_category().message(-r));
        return;
    }

    lg2::info("CHIF daemon starting");
    sd_event_loop(event);
    lg2::info("CHIF daemon stopped");
}

int ChifDaemon::onChannelIo(sd_event_source* /*source*/, int /*fd*/,
                            uint32_t /*revents*/, void* userdata)
{
    static_cast<ChifDaemon*>(userdata)->pump();
    return 0;
}

} // namespace chif
