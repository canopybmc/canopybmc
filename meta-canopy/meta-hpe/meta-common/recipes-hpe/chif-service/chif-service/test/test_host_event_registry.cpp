// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "host_event.hpp"
#include "host_event_registry.hpp"

#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

using namespace chif;

namespace
{

HostEvent event(uint16_t cls, uint16_t code, std::vector<uint8_t> data,
                uint8_t severity = hostSevCritical,
                uint8_t logType = hostLogIml)
{
    return {.logType = logType,
            .eventClass = cls,
            .code = code,
            .severity = severity,
            .data = std::move(data)};
}

} // namespace

TEST(HostEventRegistry, DimmErrorShowsLabels)
{
    auto text = describeHostEvent(event(0x0a, 0x0284, {0x01, 0x02, 0x0c}));
    EXPECT_EQ(text.message,
              "An uncorrectable memory error was detected on a DIMM. "
              "Error kind 0x01, processor/board 0x02, DIMM 0x0c.");
    EXPECT_FALSE(text.resolution.empty());
}

TEST(HostEventRegistry, DimmErrorWithOtherLayoutShowsHex)
{
    auto text = describeHostEvent(event(0x0a, 0x0284, {0x01}));
    EXPECT_EQ(text.message,
              "An uncorrectable memory error was detected on a DIMM. "
              "Event data: 01.");
}

TEST(HostEventRegistry, MachineCheckIsDecoded)
{
    std::vector<uint8_t> data = {0x01, 0x20, 0x05};
    // MCi_STATUS, MCi_ADDR, MCi_MISC as [u32 high][u32 low]
    for (uint32_t word : {0xbe000000U, 0x00800090U, 0x00000001U, 0x23456780U,
                          0x00000000U, 0x00000086U})
    {
        for (int i = 0; i < 4; i++)
        {
            data.push_back(static_cast<uint8_t>(word >> (8 * i)));
        }
    }

    auto text = describeHostEvent(event(0x05, 0x0003, data));
    EXPECT_EQ(text.message,
              "The processor reported an uncorrectable machine check. "
              "Socket 1, APIC ID 0x20, bank 5, "
              "MCi_STATUS 0xbe00000000800090, MCi_ADDR 0x0000000123456780, "
              "MCi_MISC 0x0000000000000086.");
}

TEST(HostEventRegistry, MachineCheckWithWideIds)
{
    std::vector<uint8_t> data = {0x01, 0x00, 0x34, 0x12, 0x0a, 0x00};
    data.resize(data.size() + 24);
    auto text = describeHostEvent(event(0x05, 0x0003, data));
    EXPECT_NE(text.message.find("Socket 1, APIC ID 0x1234, bank 10,"),
              std::string::npos);
}

TEST(HostEventRegistry, UnknownEventIsGeneric)
{
    auto text =
        describeHostEvent(event(0x0b, 0x1234, {0xde, 0xad}, hostSevCaution));
    EXPECT_EQ(text.message,
              "Host system event log event class 0x000b code 0x1234 with "
              "severity Caution. Event data: de, ad.");
}

TEST(HostEventRegistry, OtherLogsAreGeneric)
{
    // Known class and code, but in the security log
    auto text = describeHostEvent(
        event(0x0a, 0x0284, {1, 2, 3}, hostSevCritical, hostLogSecurity));
    EXPECT_EQ(text.message.rfind("Host security log event class 0x000a", 0),
              0U);
}

TEST(HostEventRegistry, Severity)
{
    auto severity = [](uint16_t cls, uint16_t code, uint8_t sev,
                       uint8_t logType = hostLogIml) {
        return hostEventSeverity(event(cls, code, {}, sev, logType));
    };
    // Known severities are kept
    EXPECT_EQ(severity(0x0a, 0x0284, hostSevInformational),
              hostSevInformational);
    EXPECT_EQ(severity(0x0a, 0x0284, hostSevRepaired), hostSevRepaired);
    EXPECT_EQ(severity(0x0b, 0x0001, hostSevCaution), hostSevCaution);
    EXPECT_EQ(severity(0x0b, 0x0001, hostSevCritical), hostSevCritical);
    // Unknown values become informational
    EXPECT_EQ(severity(0x0a, 0x0284, 0x03), hostSevInformational);
    EXPECT_EQ(severity(0x0a, 0x0284, 0xff), hostSevInformational);
    // The default comes from the registry
    EXPECT_EQ(severity(0x0a, 0x0284, hostSevDefault), hostSevCritical);
    EXPECT_EQ(severity(0x0a, 0x0460, hostSevDefault), hostSevCaution);
    EXPECT_EQ(severity(0x0b, 0x0001, hostSevDefault), hostSevInformational);
    EXPECT_EQ(severity(0x0a, 0x0284, hostSevDefault, hostLogMc),
              hostSevInformational);
}
