// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "protocol.hpp"

#include "wire.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

namespace chif
{

std::optional<Request> parseRequest(std::span<const uint8_t> packet) noexcept
{
    wire::ByteReader r(packet);
    auto header = Header::decode(r);
    if (!r.ok())
    {
        return std::nullopt;
    }
    return Request{header, r.rest()};
}

std::string_view toString(Error e) noexcept
{
    switch (e)
    {
        case Error::malformedRequest:
            return "malformed request";
        case Error::unknownCommand:
            return "unknown command";
        case Error::noHandler:
            return "no handler for service";
        case Error::replyOverflow:
            return "reply does not fit";
        case Error::deferred:
            return "reply deferred";
    }
    return "unknown error";
}

HandlerResult Reply::finish(const Header& req, uint16_t command) noexcept
{
    if (!payloadWriter.ok() || packet.size() < Header::wireSize ||
        Header::wireSize + payloadWriter.size() > maxPacketSize)
    {
        return std::unexpected(Error::replyOverflow);
    }

    const size_t size = Header::wireSize + payloadWriter.size();
    wire::ByteWriter writer(packet);
    writer << Header{
        .size = static_cast<uint16_t>(size),
        .sequence = req.sequence,
        .command = command,
        .serviceId = req.serviceId,
        .version = req.version,
    };

    return size;
}

} // namespace chif
