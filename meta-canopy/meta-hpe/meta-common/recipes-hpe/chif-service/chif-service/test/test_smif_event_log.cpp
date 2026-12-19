// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "ev_storage.hpp"
#include "host_event.hpp"
#include "net_config.hpp"
#include "platform_info.hpp"
#include "protocol.hpp"
#include "smif_event_log.hpp"
#include "smif_service.hpp"
#include "wire_helpers.hpp"

#include <unistd.h>

#include <sdbusplus/message/native_types.hpp>
#include <xyz/openbmc_project/Logging/Entry/common.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

using namespace chif;
using Level = sdbusplus::common::xyz::openbmc_project::logging::Entry::Level;

namespace fs = std::filesystem;

namespace
{

test::PacketBuilder quickAdd(uint8_t log, uint16_t mask, uint16_t cls,
                             uint16_t code, uint8_t severity,
                             const std::vector<uint8_t>& data)
{
    test::PacketBuilder b;
    b.u8(log)
        .u16(mask)
        .u16(cls)
        .u16(code)
        .u8(severity)
        .u16(static_cast<uint16_t>(data.size()))
        .bytes(data);
    return b;
}

test::PacketBuilder quickModify(uint8_t log, uint16_t cls, uint16_t code,
                                uint8_t severity, uint32_t number,
                                const std::vector<uint8_t>& data)
{
    test::PacketBuilder b;
    b.u8(log)
        .u16(0x0187)
        .u16(cls)
        .u16(code)
        .u8(severity)
        .u32(number)
        .u16(static_cast<uint16_t>(data.size()))
        .bytes(data);
    return b;
}

HostEvent event(uint16_t cls, uint16_t code, uint8_t severity,
                std::vector<uint8_t> data = {}, uint8_t logType = hostLogIml)
{
    return {.logType = logType,
            .eventClass = cls,
            .code = code,
            .severity = severity,
            .data = std::move(data)};
}

} // namespace

TEST(ParseQuickAdd, Fields)
{
    // A DIMM uncorrectable error with three data bytes
    auto quick = parseQuickAdd(quickAdd(hostLogIml, 0x0187, 0x0a, 0x0284,
                                        hostSevCritical, {0x01, 0x02, 0x03})
                                   .get());
    ASSERT_TRUE(quick);
    EXPECT_EQ(quick->event.logType, hostLogIml);
    EXPECT_EQ(quick->matchMask, 0x0187);
    EXPECT_EQ(quick->event.eventClass, 0x0a);
    EXPECT_EQ(quick->event.code, 0x0284);
    EXPECT_EQ(quick->event.severity, hostSevCritical);
    EXPECT_EQ(quick->event.data, (std::vector<uint8_t>{0x01, 0x02, 0x03}));
}

TEST(ParseQuickAdd, ResolvesSeverity)
{
    auto severity = [](uint16_t cls, uint16_t code, uint8_t sev) {
        return parseQuickAdd(quickAdd(hostLogIml, 0, cls, code, sev, {}).get())
            ->event.severity;
    };
    EXPECT_EQ(severity(0x0a, 0x0284, 0x00), hostSevCritical);
    EXPECT_EQ(severity(0x0b, 0x0001, 0x00), hostSevInformational);
    EXPECT_EQ(severity(0x0a, 0x0284, 0x05), hostSevInformational);
}

TEST(ParseQuickAdd, KeepsOtherLogTypes)
{
    auto quick = parseQuickAdd(
        quickAdd(hostLogSecurity, 0, 0x0b, 0x0007, 0x09, {0xaa}).get());
    ASSERT_TRUE(quick);
    EXPECT_EQ(quick->event.logType, hostLogSecurity);
}

TEST(ParseQuickAdd, DataSize)
{
    auto withData = [](size_t size) {
        return parseQuickAdd(
            quickAdd(hostLogIml, 0, 0x0a, 0x0284, hostSevCritical,
                     std::vector<uint8_t>(size))
                .get());
    };
    ASSERT_TRUE(withData(0x200));
    EXPECT_EQ(withData(0x200)->event.data.size(), 0x200U);
    EXPECT_FALSE(withData(0x201));
}

TEST(ParseQuickAdd, RejectsTruncatedData)
{
    auto payload =
        quickAdd(hostLogIml, 0, 0x0a, 0x0284, hostSevCritical, {1, 2}).get();
    payload.pop_back();
    EXPECT_FALSE(parseQuickAdd(payload));
}

TEST(ParseQuickModify, Fields)
{
    auto quick = parseQuickModify(
        quickModify(hostLogIml, 0x0a, 0x0460, hostSevCaution, 17, {0x5a})
            .get());
    ASSERT_TRUE(quick);
    EXPECT_EQ(quick->number, 17U);
    EXPECT_EQ(quick->matchMask, 0x0187);
    EXPECT_EQ(quick->event.eventClass, 0x0a);
    EXPECT_EQ(quick->event.code, 0x0460);
    EXPECT_EQ(quick->event.severity, hostSevCaution);
    EXPECT_EQ(quick->event.data, (std::vector<uint8_t>{0x5a}));
}

TEST(ParseQuickModify, RejectsTooMuchData)
{
    EXPECT_FALSE(parseQuickModify(
        quickModify(hostLogIml, 0x0a, 0x0460, hostSevCaution, 3,
                    std::vector<uint8_t>(0x201))
            .get()));
}

TEST(HostEventEntry, Level)
{
    EXPECT_EQ(hostEventLevel(hostSevInformational), Level::Informational);
    EXPECT_EQ(hostEventLevel(hostSevRepaired), Level::Informational);
    EXPECT_EQ(hostEventLevel(hostSevCaution), Level::Warning);
    EXPECT_EQ(hostEventLevel(hostSevCritical), Level::Error);
}

TEST(HostEventEntry, AdditionalData)
{
    EXPECT_EQ(hostEventAdditionalData(
                  event(0x0a, 0x0284, hostSevCritical, {0x01, 0x02, 0x03})),
              (std::map<std::string, std::string>{
                  {"CLASS", "10"},
                  {"CODE", "644"},
                  {"LOG_TYPE", "IML"},
                  {"SEVERITY", "Critical"},
                  {"DATA", "01, 02, 03"},
              }));
}

TEST(HostEventEntry, OtherLogs)
{
    auto logType = [](uint8_t log) {
        return hostEventAdditionalData(event(1, 1, 2, {}, log)).at("LOG_TYPE");
    };
    EXPECT_EQ(logType(hostLogMc), "IEL");
    EXPECT_EQ(logType(hostLogSecurity), "SL");
    EXPECT_EQ(logType(0x08), "8");
}

TEST(HostEventEntry, ChangeRefersToEvent)
{
    EXPECT_EQ(hostEventAdditionalData(event(0x0a, 0x0463, hostSevCaution), 12)
                  .at("EVENT_NUMBER"),
              "12");
    EXPECT_EQ(hostEventAdditionalData(event(0x0a, 0x0463, hostSevCaution))
                  .count("EVENT_NUMBER"),
              0U);
}

TEST(LogEntryId, FromObjectPath)
{
    auto id = [](const char* path) {
        return logEntryId(sdbusplus::object_path(path));
    };
    EXPECT_EQ(id("/xyz/openbmc_project/logging/entry/42"), 42U);
    EXPECT_EQ(id("/xyz/openbmc_project/logging/entry/4294967295"), 4294967295U);
    EXPECT_EQ(id("/xyz/openbmc_project/logging/entry/"), std::nullopt);
    EXPECT_EQ(id("/xyz/openbmc_project/logging/entry/4294967296"),
              std::nullopt);
    EXPECT_EQ(id("/xyz/openbmc_project/logging/entry/12a"), std::nullopt);
    EXPECT_EQ(id("/xyz/openbmc_project/logging/42"), std::nullopt);
}

class SmifEventLogTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        fs::create_directories(dir);
    }

    void TearDown() override
    {
        fs::remove_all(dir);
    }

    /** @return The size of a direct reply, or -1 if it is deferred. */
    int send(uint16_t command, const test::PacketBuilder& payload)
    {
        auto pkt =
            test::makePacket(smifServiceId, command, payload.get(), 0x42);
        return test::handleInto(smif, pkt, resp);
    }

    fs::path dir = fs::temp_directory_path() /
                   ("smif_event_log_test_" + std::to_string(::getpid()));
    EvStorage evs{dir / "evs.dat"};
    StaticNetwork network;
    SmifService smif{evs, PlatformInfo{}, network};
    std::array<uint8_t, maxPacketSize> resp{};
};

TEST_F(SmifEventLogTest, QuickAddRejectsTooMuchData)
{
    ASSERT_EQ(send(0x0146,
                   quickAdd(hostLogIml, 0, 0x0a, 0x0284, hostSevCritical,
                            std::vector<uint8_t>(0x201))),
              0x0e);
    auto hdr = test::parseHeader(resp);
    EXPECT_EQ(hdr.command, 0x8146);
    EXPECT_EQ(hdr.sequence, 0x42);
    EXPECT_EQ(resp[8], 1);
    EXPECT_EQ(resp[9], hostLogIml);
    EXPECT_EQ(test::le32(resp, 10), 0U);
}

TEST_F(SmifEventLogTest, QuickAddWithoutEventLogFails)
{
    ASSERT_EQ(send(0x0146, quickAdd(hostLogSecurity, 0, 0x0a, 0x0284, 2, {})),
              0x0e);
    EXPECT_EQ(resp[8], 1);
    EXPECT_EQ(resp[9], hostLogSecurity);
}

TEST_F(SmifEventLogTest, QuickModifyRejectsTooMuchData)
{
    ASSERT_EQ(send(0x0148, quickModify(hostLogIml, 0x0a, 0x0460, hostSevCaution,
                                       3, std::vector<uint8_t>(0x201))),
              10);
    EXPECT_EQ(test::parseHeader(resp).command, 0x8148);
    EXPECT_EQ(resp[8], 1);
    EXPECT_EQ(resp[9], hostLogIml);
}

TEST_F(SmifEventLogTest, QuickModifyWithoutEventLogFails)
{
    ASSERT_EQ(send(0x0148, quickModify(hostLogIml, 0x0a, 0x0463,
                                       hostSevRepaired, 17, {})),
              10);
    EXPECT_EQ(resp[8], 1);
}

TEST_F(SmifEventLogTest, AddAndModifyRecordsAreNotHandled)
{
    // 0x0145 and 0x0147 get the generic acknowledgement.
    test::PacketBuilder b;
    b.u8(hostLogIml).zeros(0x1a);
    EXPECT_EQ(send(0x0145, b), 12);
    EXPECT_EQ(send(0x0147, b), 12);
}
