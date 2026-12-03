// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "channel.hpp"

#include "unique_fd.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <system_error>
#include <utility>

namespace chif
{

std::expected<std::unique_ptr<DeviceChannel>, std::error_code>
    DeviceChannel::open(const std::filesystem::path& path)
{
    auto fd = UniqueFd::open(path, O_RDWR | O_NONBLOCK);
    if (!fd)
    {
        return std::unexpected(fd.error());
    }
    return std::make_unique<DeviceChannel>(Key{}, std::move(*fd));
}

std::expected<size_t, std::error_code> DeviceChannel::read(
    std::span<uint8_t> buf)
{
    ssize_t n = 0;
    do
    {
        n = ::read(fd.get(), buf.data(), buf.size());
    } while (n < 0 && errno == EINTR);

    if (n < 0)
    {
        return std::unexpected(std::error_code{errno, std::system_category()});
    }
    return static_cast<size_t>(n);
}

std::expected<void, std::error_code> DeviceChannel::write(
    std::span<const uint8_t> packet)
{
    ssize_t n = 0;
    do
    {
        n = ::write(fd.get(), packet.data(), packet.size());
    } while (n < 0 && errno == EINTR);

    if (n < 0)
    {
        return std::unexpected(std::error_code{errno, std::system_category()});
    }

    // The driver takes a packet as a whole or not at all.
    if (static_cast<size_t>(n) != packet.size())
    {
        return std::unexpected(std::make_error_code(std::errc::io_error));
    }
    return {};
}

} // namespace chif
