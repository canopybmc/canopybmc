// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platdef_query.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"

#include <phosphor-logging/lg2.hpp>

#include <cstdint>

namespace chif
{

void SmifService::platDefDownload(const Request& req, Writer& writer)
{
    const PlatDefRequest query(PlatDefRequest::decode(req.payload));
    const auto result = queryPlatDef(platDef, query, writer);

    if (result.rc == PlatDefRc::busy || result.rc == PlatDefRc::badRequest)
    {
        lg2::warning("PlatDef: op {OP} failed with {RC}", "OP", query.op, "RC",
                     static_cast<uint32_t>(result.rc));
        return;
    }

    lg2::debug("PlatDef: op {OP} record {ID} -> {RC}, {COUNT} entries, "
               "{BYTES} bytes",
               "OP", query.op, "ID", lg2::hex, query.recordId, "RC",
               static_cast<uint32_t>(result.rc), "COUNT", result.count, "BYTES",
               result.dataSize);
}

} // namespace chif
