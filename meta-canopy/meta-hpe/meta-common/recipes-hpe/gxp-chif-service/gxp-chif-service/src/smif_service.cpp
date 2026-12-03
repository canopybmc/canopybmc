// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "smif_service.hpp"

#include "ev_storage.hpp"
#include "protocol.hpp"
#include "wire.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace chif
{

// ---------------------------------------------------------------------------
// Platform identity helpers
// ---------------------------------------------------------------------------

std::string SmifService::readDtString(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
    {
        return {};
    }
    std::string s;
    std::getline(f, s, '\0');
    while (!s.empty() &&
           (s.back() == '\0' || s.back() == ' ' || s.back() == '\n'))
    {
        s.pop_back();
    }
    return s;
}

std::string SmifService::deriveShortProductId(const std::string& model)
{
    std::string s = model;

    constexpr std::string_view prefix = "HPE ProLiant ";
    if (s.starts_with(prefix))
    {
        s.erase(0, prefix.size());
    }

    // " Gen11" becomes "G11", " Gen12" becomes "G12".
    auto genPos = s.find(" Gen");
    if (genPos != std::string::npos)
    {
        s.replace(genPos, 4, "G");
    }

    std::erase(s, ' ');
    return s;
}

SmifService::SmifService(EvStorage& evStorage, sdbusplus::bus_t* bus,
                         std::unordered_map<uint8_t, int> segmentBusMap,
                         std::string netInterface) :
    evStorage(evStorage), bus(bus), segmentToBus(std::move(segmentBusMap)),
    netInterface(std::move(netInterface))
{
    boardSerial = readDtString("/proc/device-tree/serial-number");
    if (boardSerial.empty())
    {
        boardSerial = "UNKNOWN";
        lg2::warning("No serial number in device-tree, using fallback");
    }

    productId = deriveShortProductId(readDtString("/proc/device-tree/model"));
    if (productId.empty())
    {
        productId = "UNKNOWN";
        lg2::warning("No model in device-tree, using fallback");
    }

    lg2::info("Platform serial: {SN}, product ID: {PID}", "SN", boardSerial,
              "PID", productId);
}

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

// ---------------------------------------------------------------------------
// Security state (0x0139 get, 0x0158 set)
// ---------------------------------------------------------------------------

void SmifService::securityStateGet(const Request& /*req*/, Writer& writer)
{
    // pkt_8139: [u32 error][u8 security state][3 reserved]
    writer.u32(0).u8(static_cast<uint8_t>(SecurityState::production)).zeros(3);
}

void SmifService::securityStateSet(const Request& req, Writer& writer)
{
    // The BIOS sends its security state value. Accept and log it.
    wire::ByteReader reader(req.payload);
    const uint32_t state(reader.u32());
    lg2::info("SMIF 0x0158: BIOS set security state = {STATE}", "STATE", state);
    writer.u32(0);
}

// ---------------------------------------------------------------------------
// Field access (0x0153)
//
// Request and reply payload: [u32 rcode][u32 op][u32 size][u32 reserved]
// [256 buffer]
// ---------------------------------------------------------------------------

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
            lg2::info("SMIF 0x0153: read S/N = '{SN}'", "SN", boardSerial);
            break;
        case std::to_underlying(FieldOp::readProdId):
            value = productId;
            lg2::info("SMIF 0x0153: read ProdID = '{PID}'", "PID", productId);
            break;
        default:
            lg2::debug("SMIF 0x0153: unsupported field op {OP}", "OP", op);
            break;
    }
    value = value.substr(0, fieldBufSize);

    writer.u32(0)
        .u32(op)
        .u32(static_cast<uint32_t>(value.size()))
        .u32(0)
        .paddedString(value, fieldBufSize);
}

// ---------------------------------------------------------------------------
// Dispatch
// ---------------------------------------------------------------------------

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
            lg2::debug("SMIF: no handler for {CMD}, acknowledging", "CMD",
                       lg2::hex, req.header.command);
            writer.u32(0);
            break;
    }

    return out.finish(req.header);
}

} // namespace chif
