// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "chif_daemon.hpp"
#include "mock_channel.hpp"
#include "protocol.hpp"
#include "wire_helpers.hpp"

#include <array>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

namespace chif::test
{
namespace
{

TEST(Protocol, ParseRequestSplitsHeaderAndPayload)
{
    const std::array<uint8_t, 2> payload = {0xaa, 0xbb};
    auto pkt = makePacket(0x02, 0x0003, payload, 0x0102);
    auto req = parseRequest(pkt);
    ASSERT_TRUE(req);
    EXPECT_EQ(req->header.size, 10);
    EXPECT_EQ(req->header.sequence, 0x0102);
    EXPECT_EQ(req->header.command, 0x0003);
    EXPECT_EQ(req->header.serviceId, 0x02);
    EXPECT_EQ(req->header.version, 0x01);
    ASSERT_EQ(req->payload.size(), 2U);
    EXPECT_EQ(req->payload[1], 0xbb);
}

TEST(Protocol, ParseRequestRejectsShortPacket)
{
    const std::array<uint8_t, 7> pkt{};
    EXPECT_FALSE(parseRequest(pkt));
}

TEST(Protocol, HeaderOnlyRequestHasEmptyPayload)
{
    auto pkt = makePacket(0x00, 0x0001, {});
    auto req = parseRequest(pkt);
    ASSERT_TRUE(req);
    EXPECT_TRUE(req->payload.empty());
}

TEST(Protocol, ReplyEchoesRequest)
{
    const Header req{.size = 8,
                     .sequence = 0x1234,
                     .command = 0x0139,
                     .serviceId = 0x00,
                     .version = 0x02};
    std::array<uint8_t, 16> buf{};
    Reply reply(buf);
    reply.payload().u32(0xdeadbeef);
    auto size = reply.finish(req);
    ASSERT_TRUE(size);
    EXPECT_EQ(*size, 12U);

    auto hdr = parseHeader(buf);
    EXPECT_EQ(hdr.size, 12);
    EXPECT_EQ(hdr.sequence, 0x1234);
    EXPECT_EQ(hdr.command, 0x8139);
    EXPECT_EQ(hdr.serviceId, 0x00);
    EXPECT_EQ(hdr.version, 0x02);
    EXPECT_EQ(le32(buf, 8), 0xdeadbeefU);
}

TEST(Protocol, ReplyWithExplicitCommand)
{
    const Header req{.command = 0x0003, .serviceId = 0x02};
    std::array<uint8_t, 8> buf{};
    auto size = Reply(buf).finish(req, req.command);
    ASSERT_TRUE(size);
    EXPECT_EQ(parseHeader(buf).command, 0x0003);
}

TEST(Protocol, ReplyOverflowIsAnError)
{
    std::array<uint8_t, 10> buf{};
    Reply reply(buf);
    reply.payload().u32(1);
    auto size = reply.finish(Header{});
    ASSERT_FALSE(size);
    EXPECT_EQ(size.error(), Error::replyOverflow);
}

/** @brief Echoes the payload back with the standard reply header.
 *
 *  Drops command 0xdead.
 */
class EchoService : public ServiceHandler
{
  public:
    HandlerResult handle(const Request& req, std::span<uint8_t> reply) override
    {
        if (req.header.command == 0xdead)
        {
            return std::unexpected(Error::unknownCommand);
        }
        Reply out(reply);
        out.payload().bytes(req.payload);
        return out.finish(req.header);
    }

    uint8_t serviceId() const noexcept override
    {
        return 0x42;
    }

    std::string_view name() const noexcept override
    {
        return "echo";
    }
};

/** @brief Defers every reply and keeps the request header. */
class DeferringService : public ServiceHandler
{
  public:
    HandlerResult handle(const Request& req,
                         std::span<uint8_t> /*reply*/) override
    {
        pending = req.header;
        return std::unexpected(Error::deferred);
    }

    uint8_t serviceId() const noexcept override
    {
        return 0x44;
    }

    std::string_view name() const noexcept override
    {
        return "deferring";
    }

    std::optional<Header> pending;
};

class DaemonTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        auto ch = std::make_unique<MockChannel>();
        channel = ch.get();
        daemon = std::make_unique<ChifDaemon>(std::move(ch));
        daemon->registerHandler(std::make_unique<EchoService>());
    }

    MockChannel* channel = nullptr;
    std::unique_ptr<ChifDaemon> daemon;
};

TEST_F(DaemonTest, RoutesToHandlerAndSendsReply)
{
    const std::array<uint8_t, 3> payload = {1, 2, 3};
    channel->enqueue(makePacket(0x42, 0x0007, payload, 9));
    EXPECT_TRUE(daemon->pump());

    ASSERT_EQ(channel->written.size(), 1U);
    const auto& rsp = channel->written.front();
    ASSERT_EQ(rsp.size(), 11U);
    auto hdr = parseHeader(rsp);
    EXPECT_EQ(hdr.command, 0x8007);
    EXPECT_EQ(hdr.sequence, 9);
    EXPECT_EQ(rsp[10], 3);
}

TEST_F(DaemonTest, CountsPackets)
{
    channel->enqueue(makePacket(0x42, 0x0007, {}));
    channel->enqueue(makePacket(0x42, 0xdead, {}));
    channel->enqueue(makePacket(0x43, 0x0001, {}));
    while (daemon->pump())
    {}

    const auto& stats = daemon->stats();
    EXPECT_EQ(stats.find(0x42, 0x0007)->replied, 1U);
    EXPECT_EQ(stats.find(0x42, 0xdead)->dropped, 1U);
    EXPECT_EQ(stats.find(0x43, 0x0001)->dropped, 1U);
}

TEST_F(DaemonTest, NothingPending)
{
    EXPECT_FALSE(daemon->pump());
    EXPECT_TRUE(channel->written.empty());
}

TEST_F(DaemonTest, DropsUnknownService)
{
    channel->enqueue(makePacket(0x43, 0x0007, {}));
    EXPECT_TRUE(daemon->pump());
    EXPECT_TRUE(channel->written.empty());
}

TEST_F(DaemonTest, DropsWhenHandlerFails)
{
    channel->enqueue(makePacket(0x42, 0xdead, {}));
    EXPECT_TRUE(daemon->pump());
    EXPECT_TRUE(channel->written.empty());
}

TEST_F(DaemonTest, DropsShortPacket)
{
    const std::array<uint8_t, 4> pkt{};
    channel->enqueue(pkt);
    EXPECT_TRUE(daemon->pump());
    EXPECT_TRUE(channel->written.empty());
}

TEST_F(DaemonTest, SendsDeferredReplyLater)
{
    auto handler = std::make_unique<DeferringService>();
    auto* deferring = handler.get();
    daemon->registerHandler(std::move(handler));

    channel->enqueue(makePacket(0x44, 0x0146, {}, 5));
    EXPECT_TRUE(daemon->pump());
    EXPECT_TRUE(channel->written.empty());
    ASSERT_TRUE(deferring->pending);

    std::array<uint8_t, Header::wireSize + 1> buf{};
    Reply out(buf);
    out.payload().u8(0x00);
    auto size = out.finish(*deferring->pending);
    ASSERT_TRUE(size);
    daemon->sendReply(*deferring->pending, std::span(buf).first(*size));

    ASSERT_EQ(channel->written.size(), 1U);
    auto hdr = parseHeader(channel->written.front());
    EXPECT_EQ(hdr.command, 0x8146);
    EXPECT_EQ(hdr.sequence, 5);

    const auto* counters = daemon->stats().find(0x44, 0x0146);
    ASSERT_NE(counters, nullptr);
    EXPECT_EQ(counters->replied, 1U);
    EXPECT_EQ(counters->dropped, 0U);
}

TEST_F(DaemonTest, ReplacesHandlerForSameService)
{
    daemon->registerHandler(std::make_unique<EchoService>());
    channel->enqueue(makePacket(0x42, 0x0001, {}));
    daemon->pump();
    EXPECT_EQ(channel->written.size(), 1U);
}

} // namespace
} // namespace chif::test
