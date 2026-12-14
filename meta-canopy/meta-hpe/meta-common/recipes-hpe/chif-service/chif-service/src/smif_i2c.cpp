// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "protocol.hpp"
#include "smif_service.hpp"
#include "unique_fd.hpp"
#include "wire.hpp"

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <system_error>

namespace chif
{

namespace
{

constexpr size_t maxTransfer = 32;

/** @name Error codes, provided by HPE
 *  @{
 */
constexpr uint32_t i2cSuccess = 0;
constexpr uint32_t i2cGeneralError = 101;
constexpr uint32_t i2cBusTimeout = 105;
constexpr uint32_t i2cSegmentNotFound = 108;
constexpr uint32_t i2cAddressNack = 116;
/** @} */

/** @brief I2C transaction request.
 *
 *  Layout: [12 reserved][u16 address][u8 segment][u8 write length]
 *  [u8 read length][write data].
 */
struct I2cRequest
{
    uint16_t address = 0; ///< 8-bit address, R/W bit clear.
    uint8_t segment = 0;
    std::span<const uint8_t> writeData;
    uint8_t readLen = 0;
};

/** @brief I2C transaction reply, pkt_8072, 49 bytes.
 *
 *  Layout: [u32 error][8 reserved][u16 address][u8 segment][u8 reserved]
 *  [u8 read length][32 read data].
 */
struct I2cReply
{
    static constexpr size_t wireSize = 49;

    uint32_t error = i2cSuccess;
    uint16_t address = 0;
    uint8_t segment = 0;
    uint8_t readLen = 0;
    std::array<uint8_t, maxTransfer> data{};

    void encode(wire::ByteWriter& w) const
    {
        w.u32(error).zeros(8).u16(address).u8(segment).u8(0).u8(readLen).bytes(
            data);
    }
};

static_assert(wire::Encodable<I2cReply>);

uint32_t errorFromErrno(int err)
{
    switch (err)
    {
        case ENXIO:
            return i2cAddressNack;
        case ETIMEDOUT:
            return i2cBusTimeout;
        default:
            return i2cGeneralError;
    }
}

/** @brief Runs the transfer on /dev/i2c-<bus>.
 *
 *  @return 0 or an errno value.
 */
int transfer(int bus, const I2cRequest& req, std::span<uint8_t> readBuf)
{
    const std::string path(std::format("/dev/i2c-{}", bus));
    auto fd = UniqueFd::open(path, O_RDWR);
    if (!fd)
    {
        lg2::warning("I2C proxy: failed to open {DEV}: {ERR}", "DEV", path,
                     "ERR", fd.error().message());
        return EIO;
    }

    // The kernel only reads from the write buffer, but i2c_msg has no
    // const variant.
    std::array<uint8_t, maxTransfer> writeBuf{};
    std::ranges::copy(req.writeData, writeBuf.begin());

    const uint16_t addr(static_cast<uint16_t>(req.address >> 1));
    std::array<i2c_msg, 2> msgs{};
    uint32_t count = 0;
    if (!req.writeData.empty())
    {
        msgs.at(count++) = {
            .addr = addr,
            .flags = 0,
            .len = static_cast<uint16_t>(req.writeData.size()),
            .buf = writeBuf.data(),
        };
    }

    if (req.readLen > 0)
    {
        msgs.at(count++) = {
            .addr = addr,
            .flags = I2C_M_RD,
            .len = req.readLen,
            .buf = readBuf.data(),
        };
    }

    i2c_rdwr_ioctl_data xfer{.msgs = msgs.data(), .nmsgs = count};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    if (::ioctl(fd->get(), I2C_RDWR, &xfer) < 0)
    {
        return errno;
    }
    return 0;
}

} // namespace

void SmifService::i2cTransaction(const Request& req, Writer& writer)
{
    I2cReply rsp;

    wire::ByteReader reader(req.payload);
    reader.skip(12);
    I2cRequest i2c;
    i2c.address = reader.u16();
    i2c.segment = reader.u8();

    const uint8_t writeLen(reader.u8());
    i2c.readLen = reader.u8();
    if (!reader.ok())
    {
        rsp.error = i2cGeneralError;
        writer << rsp;
        return;
    }

    rsp.address = i2c.address;
    rsp.segment = i2c.segment;

    if (writeLen == 0 && i2c.readLen == 0)
    {
        writer << rsp;
        return;
    }

    i2c.writeData = reader.bytes(writeLen);
    if (writeLen > maxTransfer || i2c.readLen > maxTransfer || !reader.ok())
    {
        rsp.error = i2cGeneralError;
        writer << rsp;
        return;
    }

    auto it = segmentToBus.find(i2c.segment);
    if (it == segmentToBus.end())
    {
        lg2::debug("I2C proxy: unknown segment {SEG}", "SEG", lg2::hex,
                   i2c.segment);
        rsp.error = i2cSegmentNotFound;
        writer << rsp;
        return;
    }

    lg2::debug("I2C proxy: segment {SEG} (i2c-{BUS}) address {ADDR}, "
               "writing {WR} and reading {RD} bytes",
               "SEG", lg2::hex, i2c.segment, "BUS", it->second, "ADDR",
               lg2::hex, i2c.address, "WR", writeLen, "RD", i2c.readLen);

    if (int err = transfer(it->second, i2c, rsp.data); err != 0)
    {
        lg2::warning("I2C proxy: transfer to address {ADDR} on segment {SEG} "
                     "(i2c-{BUS}) failed: {ERR}",
                     "SEG", lg2::hex, i2c.segment, "ADDR", lg2::hex,
                     i2c.address, "BUS", it->second, "ERR",
                     std::generic_category().message(err));
        rsp.error = errorFromErrno(err);
        rsp.data = {};
        writer << rsp;
        return;
    }

    rsp.readLen = i2c.readLen;
    writer << rsp;
}

} // namespace chif
