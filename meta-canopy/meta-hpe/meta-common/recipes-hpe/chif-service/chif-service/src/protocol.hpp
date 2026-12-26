// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "wire.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

namespace chif
{

/** @brief Maximum CHIF packet size, the limit of the kernel driver. */
inline constexpr size_t maxPacketSize = 4096;
inline constexpr uint16_t responseBit = (1U << 15);

/** @name Service IDs
 *  @{
 */
inline constexpr uint8_t smifServiceId = 0x00;
inline constexpr uint8_t romServiceId = 0x02;
inline constexpr uint8_t healthServiceId = 0x10;
/** @} */

/** @brief CHIF packet header.
 *
 *  Layout: [u16 size][u16 sequence][u16 command][u8 service ID][u8 version].
 *  The size covers the whole packet, header included.
 */
struct Header
{
    static constexpr size_t wireSize = 8;

    uint16_t size = 0;
    uint16_t sequence = 0;
    uint16_t command = 0;
    uint8_t serviceId = 0;
    uint8_t version = 0;

    void encode(wire::ByteWriter& w) const
    {
        w.u16(size).u16(sequence).u16(command).u8(serviceId).u8(version);
    }

    static Header decode(wire::ByteReader& r)
    {
        Header h;
        h.size = r.u16();
        h.sequence = r.u16();
        h.command = r.u16();
        h.serviceId = r.u8();
        h.version = r.u8();
        return h;
    }
};

static_assert(wire::Encodable<Header> && wire::Decodable<Header>);

inline constexpr size_t maxPayloadSize = maxPacketSize - Header::wireSize;

struct Request
{
    Header header;
    std::span<const uint8_t> payload;
};

/** @brief Splits a received packet into header and payload.
 *
 *  @param[in] packet - The received packet.
 *
 *  @return The request, or std::nullopt if the packet is shorter than a
 *          header.
 */
std::optional<Request> parseRequest(std::span<const uint8_t> packet) noexcept;

enum class Error
{
    malformedRequest,
    unknownCommand,
    noHandler,
    replyOverflow,
    /** @brief The handler sends the reply later through a ReplySink. */
    deferred,
};

std::string_view toString(Error e) noexcept;

using HandlerResult = std::expected<size_t, Error>;

class Reply
{
  public:
    explicit Reply(std::span<uint8_t> packet) noexcept :
        packet(packet),
        payloadWriter(packet.size() >= Header::wireSize
                          ? packet.subspan(Header::wireSize)
                          : std::span<uint8_t>{})
    {}

    wire::ByteWriter& payload() noexcept
    {
        return payloadWriter;
    }

    /** @brief Writes the header for a reply to a request.
     *
     *  Sequence, service ID and version are echoed from the request.
     *
     *  @param[in] req - The header of the request.
     *  @param[in] command - The command field of the reply.
     *
     *  @return The size of the reply packet, or Error::replyOverflow if the
     *          payload did not fit.
     */
    HandlerResult finish(const Header& req, uint16_t command) noexcept;

    /** @brief Writes the header for a standard reply to a request.
     *
     *  A standard reply has the command of the request with the response
     *  bit set.
     *
     *  @param[in] req - The header of the request.
     *
     *  @return The size of the reply packet, or Error::replyOverflow if the
     *          payload did not fit.
     */
    HandlerResult finish(const Header& req) noexcept
    {
        return finish(req, req.command | responseBit);
    }

  private:
    std::span<uint8_t> packet;
    wire::ByteWriter payloadWriter;
};

/** @brief Sends the replies that handlers deferred.
 *
 *  A handler that waits for something, for example a D-Bus call, returns
 *  Error::deferred and sends the reply through the sink once it is done.
 */
class ReplySink
{
  public:
    ReplySink() = default;
    ReplySink(const ReplySink&) = delete;
    ReplySink& operator=(const ReplySink&) = delete;
    ReplySink(ReplySink&&) = delete;
    ReplySink& operator=(ReplySink&&) = delete;
    virtual ~ReplySink() = default;

    /** @brief Sends a deferred reply.
     *
     *  @param[in] req - The header of the request.
     *  @param[in] reply - The reply packet.
     */
    virtual void sendReply(const Header& req,
                           std::span<const uint8_t> reply) = 0;
};

/** @brief Handles all requests of one service ID. */
class ServiceHandler
{
  public:
    ServiceHandler() = default;
    ServiceHandler(const ServiceHandler&) = delete;
    ServiceHandler& operator=(const ServiceHandler&) = delete;
    ServiceHandler(ServiceHandler&&) = delete;
    ServiceHandler& operator=(ServiceHandler&&) = delete;
    virtual ~ServiceHandler() = default;

    /** @brief Handles a request and writes the reply packet.
     *
     *  The handler must not keep references to either span.
     *
     *  @param[in] req - The request.
     *  @param[out] reply - The buffer for the reply packet.
     *
     *  @return The size of the reply packet, or the error. Error::deferred
     *          means that the reply is sent later through a ReplySink.
     */
    virtual HandlerResult handle(const Request& req,
                                 std::span<uint8_t> reply) = 0;

    virtual uint8_t serviceId() const noexcept = 0;
    virtual std::string_view name() const noexcept = 0;
};

} // namespace chif
