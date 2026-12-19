// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "host_event_registry.hpp"

#include "host_event.hpp"
#include "wire.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace chif
{

namespace
{

/** @brief Decodes the data of an event.
 *
 *  @return The decoded data as a sentence, or std::nullopt if the data
 *          does not have the expected layout. The data is then shown as
 *          hex.
 */
using Decoder = std::optional<std::string> (*)(std::span<const uint8_t>);

/** @brief An event of the system event log with its own message. */
struct KnownEvent
{
    uint16_t eventClass;
    uint16_t code;
    uint8_t severity; ///< The default severity.
    std::string_view message;
    std::string_view resolution;
    Decoder decode;
};

/** @brief Decodes [u8 error kind][u8 processor or board label]
 *         [u8 DIMM label].
 *
 *  The labels are shown as raw values.
 */
std::optional<std::string> decodeDimm(std::span<const uint8_t> data)
{
    if (data.size() != 3)
    {
        return std::nullopt;
    }
    return std::format("Error kind 0x{:02x}, processor/board 0x{:02x}, "
                       "DIMM 0x{:02x}.",
                       data[0], data[1], data[2]);
}

/** @brief Decodes [socket][APIC ID][bank], then MCi_STATUS, MCi_ADDR and
 *         MCi_MISC, each as [u32 high][u32 low].
 *
 *  The width of the first three fields is not fixed. It is taken from the
 *  data length and must be 1, 2 or 4 bytes for all three.
 */
std::optional<std::string> decodeMachineCheck(std::span<const uint8_t> data)
{
    // Three registers of two halves each
    constexpr size_t regsSize = sizeof(uint32_t) * 6;
    if (data.size() <= regsSize || (data.size() - regsSize) % 3 != 0)
    {
        return std::nullopt;
    }
    const size_t width = (data.size() - regsSize) / 3;
    if (width != 1 && width != 2 && width != 4)
    {
        return std::nullopt;
    }

    wire::ByteReader r(data);
    std::array<uint32_t, 3> ids{};
    for (auto& id : ids)
    {
        for (size_t i = 0; i < width; i++)
        {
            id |= uint32_t{r.u8()} << (8 * i);
        }
    }
    std::array<uint64_t, 3> regs{};
    for (auto& reg : regs)
    {
        const uint64_t high = r.u32();
        reg = (high << 32) | r.u32();
    }
    return std::format("Socket {}, APIC ID 0x{:x}, bank {}, "
                       "MCi_STATUS 0x{:016x}, MCi_ADDR 0x{:016x}, "
                       "MCi_MISC 0x{:016x}.",
                       ids[0], ids[1], ids[2], regs[0], regs[1], regs[2]);
}

constexpr std::string_view checkMemory =
    "Check the DIMM population and the memory error details in the event "
    "data. Reseat or replace the affected DIMM if the error recurs.";
constexpr std::string_view checkPcie =
    "Check the PCIe device that reported the error. Reseat it, update its "
    "firmware, or replace it if the error recurs.";
constexpr std::string_view checkProcessor =
    "Review the machine check details. If the error recurs, check the "
    "processor and the components on the reported bus.";
constexpr std::string_view checkHost =
    "Check the operating system logs for the cause of the NMI.";

constexpr std::array knownEvents = {
    KnownEvent{0x03, 0x0001, hostSevCaution,
               "A correctable memory error was detected.", checkMemory,
               nullptr},
    KnownEvent{0x05, 0x0003, hostSevCritical,
               "The processor reported an uncorrectable machine check.",
               checkProcessor, decodeMachineCheck},
    KnownEvent{0x05, 0x0004, hostSevInformational,
               "Additional machine check registers were recorded for an "
               "earlier machine check.",
               "None. This event adds details to a previous machine check "
               "event.",
               nullptr},
    KnownEvent{0x06, 0x0003, hostSevCritical,
               "An uncorrectable error was detected on a processor "
               "interconnect (UPI) link.",
               checkProcessor, nullptr},
    KnownEvent{0x08, 0x0002, hostSevCritical,
               "A PCIe device reported an uncorrectable error.", checkPcie,
               nullptr},
    KnownEvent{0x08, 0x0003, hostSevCritical,
               "An NVMe drive reported an uncorrectable PCIe error.", checkPcie,
               nullptr},
    KnownEvent{0x0a, 0x0284, hostSevCritical,
               "An uncorrectable memory error was detected on a DIMM.",
               checkMemory, decodeDimm},
    KnownEvent{0x0a, 0x0460, hostSevCaution,
               "A DIMM exceeded its correctable memory error threshold.",
               checkMemory, nullptr},
    KnownEvent{0x0a, 0x0463, hostSevCaution,
               "Mirrored memory took over after an uncorrectable memory "
               "error.",
               checkMemory, nullptr},
    KnownEvent{0x0a, 0x0466, hostSevCaution,
               "A memory channel exceeded its correctable error threshold.",
               checkMemory, nullptr},
    KnownEvent{0x0a, 0x0467, hostSevCritical,
               "A processor reported an uncorrectable error.", checkProcessor,
               nullptr},
    KnownEvent{0x0a, 0x0469, hostSevCritical,
               "An uncorrectable error was found that occurred during the "
               "previous boot.",
               checkProcessor, nullptr},
    KnownEvent{0x0a, 0x0500, hostSevCritical,
               "The automatic server recovery timer expired and raised an "
               "NMI.",
               checkHost, nullptr},
    KnownEvent{0x0a, 0x0501, hostSevCritical,
               "The IPMI watchdog timer expired and raised an NMI.", checkHost,
               nullptr},
    KnownEvent{0x0a, 0x0502, hostSevCritical,
               "An application watchdog or software raised an NMI.", checkHost,
               nullptr},
    KnownEvent{0x0a, 0x31bd, hostSevCaution,
               "A PCIe device exceeded its correctable error threshold.",
               checkPcie, nullptr},
    KnownEvent{0x14, 0x0005, hostSevCritical,
               "An unrecoverable I/O error was detected.", checkPcie, nullptr},
};

const KnownEvent* findKnown(uint8_t logType, uint16_t eventClass,
                            uint16_t code) noexcept
{
    if (logType != hostLogIml)
    {
        return nullptr;
    }
    const auto* it = std::ranges::find_if(knownEvents, [&](const auto& k) {
        return k.eventClass == eventClass && k.code == code;
    });
    return it == knownEvents.end() ? nullptr : it;
}

std::string_view logName(uint8_t logType) noexcept
{
    switch (logType)
    {
        case hostLogIml:
            return "system event log";
        case hostLogMc:
            return "management controller log";
        case hostLogSecurity:
            return "security log";
        default:
            return "unknown log";
    }
}

} // namespace

std::string_view hostSeverityName(uint8_t severity) noexcept
{
    switch (severity)
    {
        case hostSevRepaired:
            return "Repaired";
        case hostSevCaution:
            return "Caution";
        case hostSevCritical:
            return "Critical";
        default:
            return "Informational";
    }
}

uint8_t hostEventSeverity(const HostEvent& event) noexcept
{
    switch (event.severity)
    {
        case hostSevInformational:
        case hostSevRepaired:
        case hostSevCaution:
        case hostSevCritical:
            return event.severity;
        case hostSevDefault:
        {
            const auto* known =
                findKnown(event.logType, event.eventClass, event.code);
            return known == nullptr ? hostSevInformational : known->severity;
        }
        default:
            return hostSevInformational;
    }
}

HostEventText describeHostEvent(const HostEvent& event)
{
    HostEventText text;
    const auto* known = findKnown(event.logType, event.eventClass, event.code);
    if (known == nullptr)
    {
        text.message = std::format(
            "Host {} event class 0x{:04x} code 0x{:04x} with severity {}.",
            logName(event.logType), event.eventClass, event.code,
            hostSeverityName(event.severity));
        text.resolution = "None.";
    }
    else
    {
        text.message = known->message;
        text.resolution = known->resolution;
        if (auto details = known->decode == nullptr ? std::nullopt
                                                    : known->decode(event.data))
        {
            text.message += ' ';
            text.message += *details;
            return text;
        }
    }

    if (!event.data.empty())
    {
        text.message += std::format(" Event data: {:n:02x}.", event.data);
    }
    return text;
}

} // namespace chif
