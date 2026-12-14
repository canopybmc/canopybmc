// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "mdr_bridge.hpp"
#include "protocol.hpp"
#include "smbios_writer.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace chif
{

// ROM command codes (within service_id 0x02)
inline constexpr uint16_t romCmdBegin = 0x0003;
inline constexpr uint16_t romCmdRecord = 0x0004;
inline constexpr uint16_t romCmdEnd = 0x0005;
inline constexpr uint16_t romCmdPowerData = 0x0006;
inline constexpr uint16_t romCmdThermal = 0x0007;
inline constexpr uint16_t romCmdMulti = 0x000C;

// ROM service handler: processes SMBIOS data from the BIOS.
//
// Protocol flow (matching HPE reference behavior):
//   1. Host sends cmd 0x03 (begin). We clear accumulated records.
//   2. Host sends cmd 0x04 with one SMBIOS record or cmd 0x0C with several,
//      see SmbiosWriter::addRecord() and addRecords(). We append them.
//   3. Host sends cmd 0x05 (end). We write the SMBIOS file and trigger
//      smbios-mdr.
//
// Every command gets a header-only reply whose command field is the
// request's, without the response bit.
class RomService : public ServiceHandler
{
  public:
    // mdrBridge may be nullptr (for testing without D-Bus).
    RomService(SmbiosWriter& writer, MdrBridge* mdrBridge);

    HandlerResult handle(const Request& req, std::span<uint8_t> reply) override;

    uint8_t serviceId() const noexcept override
    {
        return romServiceId;
    }

    std::string_view name() const noexcept override
    {
        return "ROM";
    }

  private:
    void handleEnd();

    SmbiosWriter& writer;
    MdrBridge* mdrBridge;
};

} // namespace chif
