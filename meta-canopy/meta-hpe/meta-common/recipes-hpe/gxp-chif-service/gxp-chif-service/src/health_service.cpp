// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "health_service.hpp"

#include "packet.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>

namespace chif
{

namespace
{

uint8_t ledStatus(std::span<const uint8_t> req)
{
    const uint8_t led = req.size() > 2 ? req[2] : 0;
    const uint8_t op = req.size() > 3 ? req[3] : 0;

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

} // namespace

int HealthService::handle(std::span<const uint8_t> request,
                          std::span<uint8_t> response)
{
    if (request.size() < sizeof(ChifPktHeader))
    {
        return -1;
    }

    const auto hdr = parseHeader(request);
    const auto req = payload(request);
    const uint8_t type = req.empty() ? 0 : req[0];

    std::array<uint8_t, 8> out{};
    size_t len = 0;
    out[0] = type;

    switch (type)
    {
        case healthTypeQueryStatus:
            len = 7;
            break;
        case healthTypeNvramSecure:
            len = 1;
            break;
        case healthTypeResetStatus:
            // [1] reset status: 0, no BMC reset since the last query.
            len = 2;
            break;
        case healthTypeRomEventStatus:
            // The event status is acknowledged by echoing it back.
            len = 3;
            std::copy_n(req.begin(), std::min(req.size(), len), out.begin());
            break;
        case healthTypeLedControl:
            len = 4;
            std::copy_n(req.begin(), std::min<size_t>(req.size(), 3),
                        out.begin());
            out[3] = ledStatus(req);
            lg2::debug("CHIF health: LED {LED} op {OP} state {STATE} -> "
                       "status {STATUS}",
                       "LED", req.size() > 2 ? req[2] : 0, "OP",
                       req.size() > 3 ? req[3] : 0, "STATE",
                       req.size() > 4 ? req[4] : 0, "STATUS", out[3]);
            break;
        case healthTypePlatDefVersion:
            // [1..4] PlatDef version, 0 = not available.
            len = 5;
            break;
        case healthTypePostFlags:
            // [1] POST flags, 0 = none set.
            len = 2;
            break;
        default:
            len = 0;
            break;
    }

    const auto respSize = static_cast<uint16_t>(sizeof(ChifPktHeader) + len);
    if (response.size() < respSize)
    {
        return -1;
    }

    ChifPktHeader rsp{};
    rsp.pktSize = respSize;
    rsp.sequence = hdr.sequence;
    rsp.command = type;
    rsp.serviceId = hdr.serviceId;
    rsp.version = hdr.version;
    std::memcpy(response.data(), &rsp, sizeof(rsp));
    std::copy_n(out.begin(), len, response.begin() + sizeof(ChifPktHeader));

    return respSize;
}

} // namespace chif
