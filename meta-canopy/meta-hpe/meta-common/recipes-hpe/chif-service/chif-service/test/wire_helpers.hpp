// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace chif::test
{

class PacketBuilder
{
  public:
    PacketBuilder& u8(uint8_t v)
    {
        buffer.push_back(v);
        return *this;
    }

    PacketBuilder& u16(uint16_t v)
    {
        u8(static_cast<uint8_t>(v));
        return u8(static_cast<uint8_t>(v >> 8));
    }

    PacketBuilder& u32(uint32_t v)
    {
        u16(static_cast<uint16_t>(v));
        return u16(static_cast<uint16_t>(v >> 16));
    }

    PacketBuilder& u64(uint64_t v)
    {
        u32(static_cast<uint32_t>(v));
        return u32(static_cast<uint32_t>(v >> 32));
    }

    PacketBuilder& str(std::string_view s, size_t width)
    {
        for (size_t i = 0; i < width; ++i)
        {
            u8(i < s.size() ? static_cast<uint8_t>(s[i]) : 0);
        }
        return *this;
    }

    PacketBuilder& bytes(std::span<const uint8_t> b)
    {
        buffer.insert(buffer.end(), b.begin(), b.end());
        return *this;
    }

    PacketBuilder& zeros(size_t n)
    {
        buffer.insert(buffer.end(), n, 0);
        return *this;
    }

    const std::vector<uint8_t>& get() const
    {
        return buffer;
    }

  private:
    std::vector<uint8_t> buffer;
};

inline std::vector<uint8_t> makePacket(uint8_t serviceId, uint16_t command,
                                       std::span<const uint8_t> payload,
                                       uint16_t sequence = 0x1234)
{
    PacketBuilder b;
    b.u16(static_cast<uint16_t>(8 + payload.size()))
        .u16(sequence)
        .u16(command)
        .u8(serviceId)
        .u8(0x01)
        .bytes(payload);
    return b.get();
}

inline Header parseHeader(std::span<const uint8_t> b)
{
    wire::ByteReader r(b);
    return Header::decode(r);
}

inline uint16_t le16(std::span<const uint8_t> b, size_t off)
{
    return uint16_t(b[off]) | (uint16_t(b[off + 1]) << 8);
}

inline uint32_t le32(std::span<const uint8_t> b, size_t off)
{
    return uint32_t(b[off]) | (uint32_t(b[off + 1]) << 8) |
           (uint32_t(b[off + 2]) << 16) | (uint32_t(b[off + 3]) << 24);
}

inline std::string stringAt(std::span<const uint8_t> b, size_t off)
{
    std::string out;
    for (size_t i = off; i < b.size() && b[i] != 0; ++i)
    {
        out.push_back(static_cast<char>(b[i]));
    }
    return out;
}

/** @brief Runs one request packet through a handler.
 *
 *  @param[in] handler - The handler under test.
 *  @param[in] packet - The request packet.
 *  @param[out] reply - The buffer for the reply packet.
 *
 *  @return The reply size, or -1 if the handler sends no reply.
 */
inline int handleInto(ServiceHandler& handler, std::span<const uint8_t> packet,
                      std::span<uint8_t> reply)
{
    auto req = parseRequest(packet);
    if (!req)
    {
        return -1;
    }
    auto size = handler.handle(*req, reply);
    return size ? static_cast<int>(*size) : -1;
}

} // namespace chif::test
