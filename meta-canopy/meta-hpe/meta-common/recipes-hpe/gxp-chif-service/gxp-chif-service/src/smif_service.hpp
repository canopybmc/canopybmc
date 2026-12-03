// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "ev_storage.hpp"
#include "protocol.hpp"

#include <sdbusplus/bus.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace chif
{

// ---------------------------------------------------------------------------
// SMIF command codes (service_id 0x00)
// ---------------------------------------------------------------------------

// Hardware info
inline constexpr uint16_t smifCmdHwRevision = 0x0002;
inline constexpr uint16_t smifCmdFlashInfo = 0x0050;
inline constexpr uint16_t smifCmdDateTime = 0x0055;

// Network
inline constexpr uint16_t smifCmdIPv4Config = 0x0006;
inline constexpr uint16_t smifCmdNicConfig = 0x0063;
inline constexpr uint16_t smifCmdIPv6Config = 0x0120;

// BIOS readiness / lifecycle
inline constexpr uint16_t smifCmdBiosReady = 0x0008;
inline constexpr uint16_t smifCmdBiosSync = 0x0136;
inline constexpr uint16_t smifCmdSecurityStateGet = 0x0139;
inline constexpr uint16_t smifCmdPostState = 0x0143;
inline constexpr uint16_t smifCmdSecurityStateSet = 0x0158;
inline constexpr uint16_t smifCmdBootProgress = 0x0209;

// PCI / hardware
inline constexpr uint16_t smifCmdPciDeviceInfo = 0x0035;
inline constexpr uint16_t smifCmdI2cTransaction = 0x0072;
inline constexpr uint16_t smifCmdGpioCpld = 0x0088;
inline constexpr uint16_t smifCmdLicenseKey = 0x006E;
inline constexpr uint16_t smifCmdFieldAccess = 0x0153;
inline constexpr uint16_t smifCmdPowerRegulator = 0x0176;

// EV storage
inline constexpr uint16_t smifCmdGetEvByIndex = 0x012B;
inline constexpr uint16_t smifCmdSetDeleteEv = 0x012C;
inline constexpr uint16_t smifCmdGetEvAuthStatus = 0x012D;
inline constexpr uint16_t smifCmdGetEvByName = 0x0130;
inline constexpr uint16_t smifCmdEvStats = 0x0132;
inline constexpr uint16_t smifCmdEvState = 0x0133;

// EV operation flags (for 0x012C SetDeleteEv)
inline constexpr uint8_t evFlagSet = (1U << 0);
inline constexpr uint8_t evFlagDelete = (1U << 1);
inline constexpr uint8_t evFlagDeleteAll = (1U << 2);

// Field access operation codes
// keep the order!
enum class FieldOp : uint32_t
{
    readSN = 1,
    writeSN,
    readProdId,
    writeProdId,
    readPcaNum,
    writePcaNum,
    readPcaPart,
    writePcaPart,
    readCrBrand,
    readCrProdId,
    writeCrProdId,
};

// Security state values (from HPE pkt_8139 comment / event descriptors)
enum class SecurityState : uint8_t
{
    error,
    factory,
    wipe,
    production,
    highSecurity,
    fips,
    suiteB, // aka CNSA
};

// Event logging
inline constexpr uint16_t smifCmdQuickEventLog = 0x0146;

// PlatDef
inline constexpr uint16_t smifCmdPlatDefUpload = 0x0200;
inline constexpr uint16_t smifCmdPlatDefDownload = 0x0202;
inline constexpr uint16_t smifCmdPlatDefV2Begin = 0x0203;
inline constexpr uint16_t smifCmdPlatDefV2Chunk = 0x0204;
inline constexpr uint16_t smifCmdPlatDefV2Query = 0x0205;
inline constexpr uint16_t smifCmdPlatDefV2Download = 0x0206;
inline constexpr uint16_t smifCmdPlatDefV2End = 0x0207;

class SmifService : public ServiceHandler
{
  public:
    explicit SmifService(EvStorage& evStorage, sdbusplus::bus_t* bus = nullptr,
                         std::unordered_map<uint8_t, int> segmentBusMap = {},
                         std::string netInterface = "eth0");

    HandlerResult handle(const Request& req, std::span<uint8_t> reply) override;

    uint8_t serviceId() const noexcept override
    {
        return smifServiceId;
    }

    std::string_view name() const noexcept override
    {
        return "SMIF";
    }

    void setSegmentBusMap(std::unordered_map<uint8_t, int> segmentBusMap);
    void setPlatDef(std::vector<uint8_t> table);

  private:
    using Writer = wire::ByteWriter;

    // EV storage (smif_ev.cpp)
    void getEvByIndex(const Request& req, Writer& writer);
    void setDeleteEv(const Request& req, Writer& writer);
    void getEvByName(const Request& req, Writer& writer);
    void evStats(const Request& req, Writer& writer);
    static void evState(const Request& req, Writer& writer);
    static void evAuthStatus(const Request& req, Writer& writer);

    // Security state, field access (smif_service.cpp)
    static void securityStateGet(const Request& req, Writer& writer);
    static void securityStateSet(const Request& req, Writer& writer);
    void fieldAccess(const Request& req, Writer& writer);

    // I2C proxy (smif_i2c.cpp)
    void i2cTransaction(const Request& req, Writer& writer);

    // PlatDef v1 download (smif_platdef.cpp)
    void platDefDownload(const Request& req, Writer& writer);

    // Network configuration (smif_network.cpp)
    void ipv4Config(const Request& req, Writer& writer);
    void nicConfig(const Request& req, Writer& writer);
    void ipv6Config(const Request& req, Writer& writer);

    static std::string readDtString(const char* path);
    // Maps "HPE ProLiant DL365 Gen11" to "DL365G11".
    static std::string deriveShortProductId(const std::string& model);

    EvStorage& evStorage;
    sdbusplus::bus_t* bus;
    std::unordered_map<uint8_t, int> segmentToBus;
    std::vector<uint8_t> platDef;
    std::string netInterface;
    std::string boardSerial;
    std::string productId;
};

} // namespace chif
