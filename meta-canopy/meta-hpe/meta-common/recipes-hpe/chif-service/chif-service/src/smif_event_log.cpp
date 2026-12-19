// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

/** @file
 *  @brief Host event commands.
 *
 *  @code
 *  0x0146 quick add:    [u8 log][u16 match mask][u16 class][u16 code]
 *                       [u8 severity][u16 data length][data]
 *  0x0148 quick modify: [u8 log][u16 match mask][u16 class][u16 code]
 *                       [u8 severity][u32 event number][u16 data length]
 *                       [data]
 *  @endcode
 *
 *  Quick add replies [u8 status][u8 log][u32 event number] with the status
 *  0 (success) or 1 (error). Quick modify replies [u8 status][u8 log] with
 *  the status 0 (success), 1 (error) or 2 (no such event).
 *
 *  The replies wait for phosphor-logging and are sent through the reply
 *  sink. Only malformed requests are answered right away.
 */

#include "smif_event_log.hpp"

#include "host_event.hpp"
#include "host_event_registry.hpp"
#include "protocol.hpp"
#include "smif_service.hpp"
#include "wire.hpp"

#include <org/freedesktop/DBus/Error/event.hpp>
#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <sdbusplus/exception.hpp>
#include <sdbusplus/message/native_types.hpp>
#include <xyz/openbmc_project/Logging/Create/client.hpp>
#include <xyz/openbmc_project/Logging/Entry/client.hpp>
#include <xyz/openbmc_project/Logging/Entry/common.hpp>

#include <array>
#include <charconv>
#include <cstdint>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace chif
{

namespace
{

using Create = sdbusplus::client::xyz::openbmc_project::logging::Create<>;
using Entry = sdbusplus::client::xyz::openbmc_project::logging::Entry<>;
using Level = sdbusplus::common::xyz::openbmc_project::logging::Entry::Level;
using UnknownObject =
    sdbusplus::error::org::freedesktop::d_bus::Error::UnknownObject;
using UnknownInterface =
    sdbusplus::error::org::freedesktop::d_bus::Error::UnknownInterface;

constexpr uint8_t statusSuccess = 0;
constexpr uint8_t statusError = 1;
constexpr uint8_t statusNotFound = 2;

sdbusplus::object_path entryRoot()
{
    return sdbusplus::object_path(Entry::namespace_path::value) /
           Entry::namespace_path::entry;
}

/** @brief The LOG_TYPE value of a log. */
std::string logTypeName(uint8_t logType)
{
    switch (logType)
    {
        case hostLogIml:
            return "IML";
        case hostLogMc:
            return "IEL";
        case hostLogSecurity:
            return "SL";
        default:
            return std::to_string(logType);
    }
}

/** @brief Tells whether a D-Bus error means that the entry does not exist.
 */
bool isMissingObject(const sdbusplus::exception_t& e)
{
    const std::string_view name = e.name();
    return name == UnknownObject::errName || name == UnknownInterface::errName;
}

/** @brief Builds a reply and sends it through the sink.
 *
 *  @param[in] sink - The reply sink.
 *  @param[in] req - The header of the request.
 *  @param[in] fill - Writes the reply payload.
 */
template <typename Fill>
void sendLater(ReplySink& sink, const Header& req, Fill&& fill)
{
    std::array<uint8_t, Header::wireSize + 8> buf{};
    Reply out(buf);
    std::forward<Fill>(fill)(out.payload());
    if (auto size = out.finish(req))
    {
        sink.sendReply(req, std::span(buf).first(*size));
    }
}

/** @brief Reads [u16 class][u16 code][u8 severity] into an event. */
void readEventHead(wire::ByteReader& reader, HostEvent& event)
{
    event.eventClass = reader.u16();
    event.code = reader.u16();
    event.severity = reader.u8();
}

/** @brief Reads [u16 data length][data] into an event.
 *
 *  @return false if the data is truncated or larger than maxHostEventData.
 */
bool readEventData(wire::ByteReader& reader, HostEvent& event)
{
    const uint16_t dataLen(reader.u16());
    const std::span<const uint8_t> data(reader.bytes(dataLen));
    if (!reader.ok() || dataLen > maxHostEventData)
    {
        return false;
    }
    event.data.assign(data.begin(), data.end());
    event.severity = hostEventSeverity(event);
    return true;
}

/** @brief The log of a request, for the replies to malformed ones. */
uint8_t requestLog(const Request& req)
{
    return req.payload.empty() ? 0 : req.payload[0];
}

} // namespace

std::optional<QuickEvent> parseQuickAdd(std::span<const uint8_t> payload)
{
    wire::ByteReader reader(payload);
    QuickEvent quick;
    quick.event.logType = reader.u8();
    quick.matchMask = reader.u16();
    readEventHead(reader, quick.event);
    if (!readEventData(reader, quick.event))
    {
        return std::nullopt;
    }
    return quick;
}

std::optional<QuickEvent> parseQuickModify(std::span<const uint8_t> payload)
{
    wire::ByteReader reader(payload);
    QuickEvent quick;
    quick.event.logType = reader.u8();
    quick.matchMask = reader.u16();
    readEventHead(reader, quick.event);
    quick.number = reader.u32();
    if (!readEventData(reader, quick.event))
    {
        return std::nullopt;
    }
    return quick;
}

Level hostEventLevel(uint8_t severity)
{
    // bmcweb shows Error as Critical, Warning as Warning and Informational
    // as OK.
    switch (severity)
    {
        case hostSevCritical:
            return Level::Error;
        case hostSevCaution:
            return Level::Warning;
        default:
            return Level::Informational;
    }
}

std::map<std::string, std::string> hostEventAdditionalData(
    const HostEvent& event, std::optional<uint32_t> changed)
{
    std::map<std::string, std::string> data{
        {"CLASS", std::to_string(event.eventClass)},
        {"CODE", std::to_string(event.code)},
        {"LOG_TYPE", logTypeName(event.logType)},
        {"SEVERITY", std::string(hostSeverityName(event.severity))},
        {"DATA", std::format("{:n:02x}", event.data)},
    };
    if (changed)
    {
        data.emplace("EVENT_NUMBER", std::to_string(*changed));
    }
    return data;
}

std::optional<uint32_t> logEntryId(const sdbusplus::object_path& path)
{
    if (path.parent_path() != entryRoot())
    {
        return std::nullopt;
    }
    const auto name = path.filename();

    uint32_t id = 0;
    const auto* end = name.data() + name.size();
    auto [ptr, ec] = std::from_chars(name.data(), end, id);
    if (ec != std::errc{} || ptr != end || name.empty())
    {
        return std::nullopt;
    }
    return id;
}

void SmifService::setHostEventLog(sdbusplus::async::context& context,
                                  ReplySink& sink)
{
    ctx = &context;
    replySink = &sink;
}

/** @brief Handles quick add event, command 0x0146.
 *
 *  The match mask asks to merge the event with an earlier one. Every event
 *  becomes its own log entry, so it is ignored.
 */
bool SmifService::quickAddEvent(const Request& req, Writer& writer)
{
    auto quick = parseQuickAdd(req.payload);
    if (!quick)
    {
        lg2::warning("SMIF: the host sent a malformed event for log {TYPE}",
                     "TYPE", requestLog(req));
        writer.u8(statusError).u8(requestLog(req)).u32(0);
        return false;
    }
    auto& event = quick->event;
    if (ctx == nullptr || replySink == nullptr)
    {
        writer.u8(statusError).u8(event.logType).u32(0);
        return false;
    }
    lg2::debug("SMIF: the host added event class {CLASS} code {CODE} to log "
               "{TYPE}, ignoring match mask {MASK}",
               "CLASS", lg2::hex, event.eventClass, "CODE", lg2::hex,
               event.code, "TYPE", event.logType, "MASK", lg2::hex,
               quick->matchMask);

    ctx->spawn(addEvent(req.header, std::move(event)));
    return true;
}

/** @brief Handles quick modify event, command 0x0148.
 *
 *  The event is selected by its number. The match mask is ignored.
 */
bool SmifService::quickModifyEvent(const Request& req, Writer& writer)
{
    auto quick = parseQuickModify(req.payload);
    if (!quick)
    {
        lg2::warning("SMIF: the host sent a malformed event change for log "
                     "{TYPE}",
                     "TYPE", requestLog(req));
        writer.u8(statusError).u8(requestLog(req));
        return false;
    }
    auto& event = quick->event;
    if (ctx == nullptr || replySink == nullptr)
    {
        writer.u8(statusError).u8(event.logType);
        return false;
    }
    lg2::debug("SMIF: the host changed event {NUM} in log {TYPE} to severity "
               "{SEV}, ignoring match mask {MASK}",
               "NUM", quick->number, "TYPE", event.logType, "SEV",
               event.severity, "MASK", lg2::hex, quick->matchMask);

    ctx->spawn(modifyEvent(req.header, quick->number, std::move(event)));
    return true;
}

sdbusplus::async::task<std::optional<sdbusplus::object_path>>
    SmifService::createEntry(const std::string& message, uint8_t severity,
                             const std::map<std::string, std::string>& data)
{
    try
    {
        co_return co_await Create(*ctx)
            .service(Create::default_service)
            .path(Create::instance_path)
            .create(message, hostEventLevel(severity), data);
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to create the log entry for a host event: {ERR}",
                   "ERR", e.what());
    }
    co_return std::nullopt;
}

sdbusplus::async::task<> SmifService::setResolution(sdbusplus::object_path path,
                                                    std::string resolution)
{
    // Logging.Create has no resolution argument.
    try
    {
        co_await Entry(*ctx)
            .service(Entry::default_service)
            .path(path.str)
            .resolution(resolution);
    }
    catch (const std::exception& e)
    {
        lg2::warning("Failed to set the resolution of log entry {PATH}: {ERR}",
                     "PATH", path, "ERR", e.what());
    }
}

sdbusplus::async::task<> SmifService::addEvent(Header req, HostEvent event)
{
    auto text = describeHostEvent(event);
    auto path = co_await createEntry(text.message, event.severity,
                                     hostEventAdditionalData(event));
    std::optional<uint32_t> number;
    if (path)
    {
        number = logEntryId(*path);
        if (!number)
        {
            lg2::error("The new log entry {PATH} has no ID in its path", "PATH",
                       *path);
        }
    }

    // The host waits for the event number, the resolution can come later.
    sendLater(*replySink, req, [&](Writer& w) {
        w.u8(number ? statusSuccess : statusError)
            .u8(event.logType)
            .u32(number.value_or(0));
    });
    if (path)
    {
        co_await setResolution(std::move(*path), std::move(text.resolution));
    }
}

sdbusplus::async::task<> SmifService::modifyEvent(Header req, uint32_t number,
                                                  HostEvent event)
{
    auto reply = [&](uint8_t status) {
        sendLater(*replySink, req,
                  [&](Writer& w) { w.u8(status).u8(event.logType); });
    };

    const auto path = entryRoot() / std::to_string(number);
    try
    {
        co_await Entry(*ctx)
            .service(Entry::default_service)
            .path(path.str)
            .id();
    }
    catch (const sdbusplus::exception_t& e)
    {
        if (isMissingObject(e))
        {
            lg2::info("The host changed event {NUM}, which does not exist",
                      "NUM", number);
            reply(statusNotFound);
        }
        else
        {
            lg2::error("Failed to look up log entry {PATH}: {ERR}", "PATH",
                       path, "ERR", e.what());
            reply(statusError);
        }
        co_return;
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to look up log entry {PATH}: {ERR}", "PATH", path,
                   "ERR", e.what());
        reply(statusError);
        co_return;
    }

    if (event.severity == hostSevRepaired)
    {
        try
        {
            co_await Entry(*ctx)
                .service(Entry::default_service)
                .path(path.str)
                .resolved(true);
            lg2::info("The host marked event {NUM} as repaired", "NUM", number);
            reply(statusSuccess);
        }
        catch (const std::exception& e)
        {
            lg2::error("Failed to resolve log entry {PATH}: {ERR}", "PATH",
                       path, "ERR", e.what());
            reply(statusError);
        }
        co_return;
    }

    auto text = describeHostEvent(event);
    auto newPath = co_await createEntry(
        std::format("The host changed event {}: {}", number, text.message),
        event.severity, hostEventAdditionalData(event, number));
    reply(newPath ? statusSuccess : statusError);
    if (newPath)
    {
        co_await setResolution(std::move(*newPath), std::move(text.resolution));
    }
}

} // namespace chif
