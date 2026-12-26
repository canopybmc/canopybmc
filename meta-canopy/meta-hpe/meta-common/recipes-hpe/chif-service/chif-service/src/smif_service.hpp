// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "ev_storage.hpp"
#include "host_event.hpp"
#include "net_config.hpp"
#include "platform_info.hpp"
#include "protocol.hpp"

#include <sdbusplus/async.hpp>
#include <sdbusplus/message/native_types.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace chif
{

// SMIF command codes, service ID 0x00.

/** @name SMIF hardware info commands
 *  @{
 */
inline constexpr uint16_t smifCmdHwRevision = 0x0002;
inline constexpr uint16_t smifCmdFlashInfo = 0x0050;
inline constexpr uint16_t smifCmdDateTime = 0x0055;
/** @} */

/** @name SMIF network commands
 *  @{
 */
inline constexpr uint16_t smifCmdIPv4Config = 0x0006;
inline constexpr uint16_t smifCmdNicConfig = 0x0063;
inline constexpr uint16_t smifCmdIPv6Config = 0x0120;
/** @} */

/** @name SMIF BIOS readiness and lifecycle commands
 *  @{
 */
inline constexpr uint16_t smifCmdBiosReady = 0x0008;
inline constexpr uint16_t smifCmdBiosSync = 0x0136;
inline constexpr uint16_t smifCmdSecurityStateGet = 0x0139;
inline constexpr uint16_t smifCmdPostState = 0x0143;
inline constexpr uint16_t smifCmdSecurityStateSet = 0x0158;
inline constexpr uint16_t smifCmdBootProgress = 0x0209;
/** @} */

/** @name SMIF PCI and hardware commands
 *  @{
 */
inline constexpr uint16_t smifCmdPciDeviceInfo = 0x0035;
inline constexpr uint16_t smifCmdI2cTransaction = 0x0072;
inline constexpr uint16_t smifCmdGpioCpld = 0x0088;
inline constexpr uint16_t smifCmdLicenseKey = 0x006E;
inline constexpr uint16_t smifCmdFieldAccess = 0x0153;
inline constexpr uint16_t smifCmdPowerRegulator = 0x0176;
/** @} */

/** @name SMIF EV storage commands
 *  @{
 */
inline constexpr uint16_t smifCmdGetEvByIndex = 0x012B;
inline constexpr uint16_t smifCmdSetDeleteEv = 0x012C;
inline constexpr uint16_t smifCmdGetEvAuthStatus = 0x012D;
inline constexpr uint16_t smifCmdGetEvByName = 0x0130;
inline constexpr uint16_t smifCmdEvStats = 0x0132;
inline constexpr uint16_t smifCmdEvState = 0x0133;
/** @} */

/** @name EV operation flags for 0x012C SetDeleteEv
 *  @{
 */
inline constexpr uint8_t evFlagSet = (1U << 0);
inline constexpr uint8_t evFlagDelete = (1U << 1);
inline constexpr uint8_t evFlagDeleteAll = (1U << 2);
/** @} */

/** @brief Field access operation codes.
 *
 *  Keep the order of the enumerators.
 */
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

/** @brief Security state values.
 *
 *  Taken from the HPE pkt_8139 comment and the event descriptors.
 */
enum class SecurityState : uint8_t
{
    error,
    factory,
    wipe,
    production,
    highSecurity,
    fips,
    suiteB, ///< Also known as CNSA.
};

/** @name SMIF host event commands
 *  @{
 */
inline constexpr uint16_t smifCmdQuickAddEvent = 0x0146;
inline constexpr uint16_t smifCmdQuickModifyEvent = 0x0148;
/** @} */

/** @name SMIF PlatDef commands
 *  @{
 */
inline constexpr uint16_t smifCmdPlatDefUpload = 0x0200;
inline constexpr uint16_t smifCmdPlatDefDownload = 0x0202;
inline constexpr uint16_t smifCmdPlatDefV2Begin = 0x0203;
inline constexpr uint16_t smifCmdPlatDefV2Chunk = 0x0204;
inline constexpr uint16_t smifCmdPlatDefV2Query = 0x0205;
inline constexpr uint16_t smifCmdPlatDefV2Download = 0x0206;
inline constexpr uint16_t smifCmdPlatDefV2End = 0x0207;
/** @} */

class SmifService : public ServiceHandler
{
  public:
    /** @brief Constructs the SMIF service.
     *
     *  @param[in] evStorage - The EV store the EV commands work on.
     *  @param[in] platform - The platform identity reported to the host.
     *  @param[in] network - The source of the BMC network configuration.
     */
    SmifService(EvStorage& evStorage, const PlatformInfo& platform,
                const NetworkProvider& network);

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

    /** @brief Keeps the host events as phosphor-logging entries.
     *
     *  The ID of an entry is the event number the host gets. Without this,
     *  the host event commands fail.
     *
     *  @param[in] context - The context of the D-Bus calls.
     *  @param[in] sink - Sends the replies, which wait for the D-Bus calls.
     */
    void setHostEventLog(sdbusplus::async::context& context, ReplySink& sink);

  private:
    using Writer = wire::ByteWriter;

    /** @name EV storage
     *  Implemented in smif_ev.cpp.
     *  @{
     */
    void getEvByIndex(const Request& req, Writer& writer);
    void setDeleteEv(const Request& req, Writer& writer);
    void getEvByName(const Request& req, Writer& writer);
    void evStats(const Request& req, Writer& writer);
    static void evState(const Request& req, Writer& writer);
    static void evAuthStatus(const Request& req, Writer& writer);
    /** @} */

    /** @name Security state and field access
     *  Implemented in smif_service.cpp.
     *  @{
     */
    static void securityStateGet(const Request& req, Writer& writer);
    static void securityStateSet(const Request& req, Writer& writer);
    void fieldAccess(const Request& req, Writer& writer);
    /** @} */

    /** @name Host events
     *  Implemented in smif_event_log.cpp.
     *
     *  @return true if the reply is sent later through the reply sink.
     *  @{
     */
    bool quickAddEvent(const Request& req, Writer& writer);
    bool quickModifyEvent(const Request& req, Writer& writer);
    sdbusplus::async::task<> addEvent(Header req, HostEvent event);
    /** @brief Applies a change to the entry with the event number.
     *
     *  An event marked as repaired resolves the entry. Any other change
     *  becomes a new entry that refers to the event number.
     */
    sdbusplus::async::task<> modifyEvent(Header req, uint32_t number,
                                         HostEvent event);
    /** @brief Creates a log entry and returns its path, or std::nullopt. */
    sdbusplus::async::task<std::optional<sdbusplus::object_path>> createEntry(
        const std::string& message, uint8_t severity,
        const std::map<std::string, std::string>& data);
    sdbusplus::async::task<> setResolution(sdbusplus::object_path path,
                                           std::string resolution);
    /** @} */

    /** @name I2C proxy
     *  Implemented in smif_i2c.cpp.
     *  @{
     */
    void i2cTransaction(const Request& req, Writer& writer);
    /** @} */

    /** @name PlatDef v1 download
     *  Implemented in smif_platdef.cpp.
     *  @{
     */
    void platDefDownload(const Request& req, Writer& writer);
    /** @} */

    /** @name Network configuration
     *  Implemented in smif_network.cpp.
     *  @{
     */
    void ipv4Config(const Request& req, Writer& writer);
    void nicConfig(const Request& req, Writer& writer);
    void ipv6Config(const Request& req, Writer& writer);
    /** @} */

    EvStorage& evStorage;
    const NetworkProvider& network;
    sdbusplus::async::context* ctx = nullptr;
    ReplySink* replySink = nullptr;
    std::unordered_map<uint8_t, int> segmentToBus;
    std::vector<uint8_t> platDef;
    std::string boardSerial;
    std::string productId;
    /** @brief Commands without a handler that were warned about already. */
    std::set<uint16_t> unhandled;
};

} // namespace chif
