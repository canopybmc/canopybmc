// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "smif_service.hpp"

#include "ev_storage.hpp"
#include "net_config.hpp"
#include "platform_info.hpp"
#include "protocol.hpp"
#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace chif
{

SmifService::SmifService(EvStorage& evStorage, const PlatformInfo& platform,
                         const NetworkProvider& network) :
    evStorage(evStorage), network(network), boardSerial(platform.serial),
    productId(platform.productId())
{}

void SmifService::setPlatDef(std::vector<uint8_t> table)
{
    platDef = std::move(table);
}

void SmifService::setSegmentBusMap(
    std::unordered_map<uint8_t, int> segmentBusMap)
{
    segmentToBus = std::move(segmentBusMap);
    lg2::info("I2C proxy: {CNT} segment mappings installed", "CNT",
              segmentToBus.size());
}

/** @brief Handles security state get, command 0x0139. */
void SmifService::securityStateGet(const Request& /*req*/, Writer& writer)
{
    // pkt_8139: [u32 error][u8 security state][3 reserved]
    writer.u32(0).u8(static_cast<uint8_t>(SecurityState::production)).zeros(3);
}

/** @brief Handles security state set, command 0x0158. */
void SmifService::securityStateSet(const Request& req, Writer& writer)
{
    // The BIOS sends its security state value. Accept and log it.
    wire::ByteReader reader(req.payload);
    const uint32_t state(reader.u32());
    lg2::info("SMIF: the BIOS set the security state to {STATE}", "STATE",
              state);
    writer.u32(0);
}

/** @brief Handles field access, command 0x0153.
 *
 *  Request and reply payload:
 *  @code
 *  [u32 rcode][u32 op][u32 size][u32 reserved][256 buffer]
 *  @endcode
 */
void SmifService::fieldAccess(const Request& req, Writer& writer)
{
    constexpr size_t fieldBufSize = 256;

    wire::ByteReader reader(req.payload);
    reader.skip(sizeof(uint32_t));
    const uint32_t op(reader.u32());

    std::string_view value;
    switch (op)
    {
        case std::to_underlying(FieldOp::readSN):
            value = boardSerial;
            lg2::info("SMIF: the BIOS read the serial number {SN}", "SN",
                      boardSerial);
            break;
        case std::to_underlying(FieldOp::readProdId):
            value = productId;
            lg2::info("SMIF: the BIOS read the product ID {PID}", "PID",
                      productId);
            break;
        default:
            lg2::debug("SMIF: unsupported field access operation {OP}", "OP",
                       op);
            break;
    }
    value = value.substr(0, fieldBufSize);

    writer.u32(0)
        .u32(op)
        .u32(static_cast<uint32_t>(value.size()))
        .u32(0)
        .paddedString(value, fieldBufSize);
}

/** @brief Dispatches a request to the handler of its command. */
HandlerResult SmifService::handle(const Request& req, std::span<uint8_t> reply)
{
    Reply out(reply);
    wire::ByteWriter& writer(out.payload());

    switch (req.header.command)
    {
        case smifCmdGetEvByIndex:
            getEvByIndex(req, writer);
            break;
        case smifCmdSetDeleteEv:
            setDeleteEv(req, writer);
            break;
        case smifCmdGetEvByName:
            getEvByName(req, writer);
            break;
        case smifCmdEvStats:
            evStats(req, writer);
            break;
        case smifCmdEvState:
            evState(req, writer);
            break;
        case smifCmdGetEvAuthStatus:
            evAuthStatus(req, writer);
            break;
        case smifCmdSecurityStateGet:
            securityStateGet(req, writer);
            break;
        case smifCmdSecurityStateSet:
            securityStateSet(req, writer);
            break;
        case smifCmdQuickAddEvent:
            if (quickAddEvent(req, writer))
            {
                return std::unexpected(Error::deferred);
            }
            break;
        case smifCmdQuickModifyEvent:
            if (quickModifyEvent(req, writer))
            {
                return std::unexpected(Error::deferred);
            }
            break;
        case smifCmdI2cTransaction:
            i2cTransaction(req, writer);
            break;
        case smifCmdPlatDefUpload:
            platDefDownload(req, writer);
            break;
        case smifCmdFieldAccess:
            fieldAccess(req, writer);
            break;
        case smifCmdIPv4Config:
            ipv4Config(req, writer);
            break;
        case smifCmdNicConfig:
            nicConfig(req, writer);
            break;
        case smifCmdIPv6Config:
            ipv6Config(req, writer);
            break;
        default:
            // Acknowledge with success, so the host neither retries nor
            // waits for a timeout.
            if (unhandled.insert(req.header.command).second)
            {
                lg2::warning("SMIF: command {CMD} is not implemented, "
                             "acknowledging it",
                             "CMD", lg2::hex, req.header.command);
            }
            writer.u32(0);
            break;
    }

    return out.finish(req.header);
}

} // namespace chif
