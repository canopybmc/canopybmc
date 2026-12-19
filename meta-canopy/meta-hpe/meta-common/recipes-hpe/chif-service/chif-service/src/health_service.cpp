// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "health_service.hpp"

#include "protocol.hpp"
#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>

namespace chif
{

namespace
{

uint8_t ledStatus(uint8_t led, uint8_t op)
{
    if (op == healthLedOpGet && led != healthLedUid && led != healthLedHealth)
    {
        return 1;
    }
    if (op == healthLedOpSet && led > healthLedMaxType)
    {
        return 2;
    }
    return 0;
}

void echo(wire::ByteWriter& writer, std::span<const uint8_t> req, size_t n)
{
    const unsigned long copied(std::min(req.size(), n));

    writer.bytes(req.first(copied)).zeros(n - copied);
}

} // namespace

HandlerResult HealthService::handle(const Request& req,
                                    std::span<uint8_t> reply)
{
    const auto payload = req.payload;
    const uint8_t type = payload.empty() ? 0 : payload[0];
    auto at = [&](size_t i) -> uint8_t {
        return i < payload.size() ? payload[i] : 0;
    };

    // The reply carries the type in the header command field, without the
    // response bit, and echoes it as the first payload byte.
    Reply out(reply);
    wire::ByteWriter& writer(out.payload());
    switch (type)
    {
        case healthTypeQueryStatus:
            writer.u8(type).zeros(6);
            break;
        case healthTypeNvramSecure:
            writer.u8(type);
            break;
        case healthTypeResetStatus:
            // [1] reset status: 0, no BMC reset since the last query.
            writer.u8(type).u8(0);
            break;
        case healthTypeRomEventStatus:
            // The event status is acknowledged by echoing it back.
            echo(writer, payload, 3);
            break;
        case healthTypeLedControl:
        {
            const auto status = ledStatus(at(2), at(3));
            lg2::debug("CHIF health: LED {LED} op {OP} state {STATE} -> "
                       "status {STATUS}",
                       "LED", at(2), "OP", at(3), "STATE", at(4), "STATUS",
                       status);
            echo(writer, payload, 3);
            writer.u8(status);
            break;
        }
        case healthTypePlatDefVersion:
            // [1..4] PlatDef version, 0 = not available.
            writer.u8(type).u32(0);
            break;
        case healthTypePostFlags:
            // [1] POST flags, 0 = none set.
            writer.u8(type).u8(0);
            break;
        default:
            lg2::debug("CHIF health: unsupported type {TYPE}", "TYPE", lg2::hex,
                       type);
            break;
    }

    return out.finish(req.header, type);
}

} // namespace chif
