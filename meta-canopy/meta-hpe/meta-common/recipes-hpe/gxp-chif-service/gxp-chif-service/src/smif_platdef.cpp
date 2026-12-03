// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <memory>

namespace chif
{

void SmifService::platDefDownload(const Request& req, Writer& writer)
{
    auto query = std::make_unique<PlatDefPacket>();
    if (!req.payload.empty())
    {
        std::memcpy(query.get(), req.payload.data(),
                    std::min(req.payload.size(), sizeof(PlatDefPacket)));
    }

    auto rsp = std::make_unique<PlatDefPacket>();
    queryPlatDef(platDef, *query, *rsp);

    PlatDefRc rc(static_cast<PlatDefRc>(rsp->errorCode));
    if (rc == PlatDefRc::busy || rc == PlatDefRc::badRequest)
    {
        lg2::warning("PlatDef: op {OP} failed with {RC}", "OP", query->op, "RC",
                     rsp->errorCode);
    }

    writer.bytes(
        std::bit_cast<std::array<uint8_t, sizeof(PlatDefPacket)>>(*rsp));
}

} // namespace chif
