// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "rom_service.hpp"

#include "mdr_bridge.hpp"
#include "protocol.hpp"
#include "smbios_writer.hpp"

#include <phosphor-logging/lg2.hpp>

#include <cstdint>
#include <expected>
#include <span>

namespace chif
{

RomService::RomService(SmbiosWriter& writer, MdrBridge* mdrBridge) :
    writer(writer), mdrBridge(mdrBridge)
{}

HandlerResult RomService::handle(const Request& req, std::span<uint8_t> reply)
{
    switch (req.header.command)
    {
        case romCmdBegin:
            lg2::info("ROM: begin SMBIOS reception");
            writer.begin();
            break;
        case romCmdRecord:
        case romCmdBlob:
            if (req.payload.empty())
            {
                lg2::warning("ROM: empty record received");
                break;
            }
            lg2::debug("ROM: {BYTES} bytes of SMBIOS records", "BYTES",
                       req.payload.size());
            writer.addRecord(req.payload);
            break;
        case romCmdEnd:
            handleEnd();
            break;
        case romCmdPowerData:
            lg2::info("ROM: power data received (ack only)");
            break;
        case romCmdThermal:
            lg2::info("ROM: thermal data received (ack only)");
            break;
        default:
            return std::unexpected(Error::unknownCommand);
    }

    return Reply(reply).finish(req.header, req.header.command);
}

void RomService::handleEnd()
{
    lg2::info("ROM: end SMBIOS reception, {SIZE} bytes accumulated", "SIZE",
              writer.dataSize());

    if (!writer.finalize())
    {
        lg2::error("ROM: SMBIOS finalization failed");
        return;
    }

    if (mdrBridge != nullptr)
    {
        mdrBridge->synchronize();
    }
}

} // namespace chif
