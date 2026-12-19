// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "unique_fd.hpp"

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

/** @brief Packet channel to the host.
 *
 *  Each read returns one whole packet, each write sends one.
 */
class Channel
{
  public:
    Channel() = default;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    Channel(Channel&&) = delete;
    Channel& operator=(Channel&&) = delete;
    virtual ~Channel() = default;

    /** @brief Reads one packet.
     *
     *  @return The packet size, or the error.
     *          std::errc::resource_unavailable_try_again means no packet is
     *          pending.
     */
    virtual std::expected<size_t, std::error_code> read(
        std::span<uint8_t> buf) = 0;
    virtual std::expected<void, std::error_code> write(
        std::span<const uint8_t> packet) = 0;

    virtual int pollFd() const noexcept
    {
        return -1;
    }
};

/** @brief A /dev/chifNN device. */
class DeviceChannel final : public Channel
{
    struct Key
    {
        explicit Key() = default;
    };

  public:
    DeviceChannel(Key /*key*/, UniqueFd fd) noexcept : fd(std::move(fd)) {}

    static std::expected<std::unique_ptr<DeviceChannel>, std::error_code> open(
        const std::filesystem::path& path);

    std::expected<size_t, std::error_code> read(
        std::span<uint8_t> buf) override;
    std::expected<void, std::error_code> write(
        std::span<const uint8_t> packet) override;

    int pollFd() const noexcept override
    {
        return fd.get();
    }

  private:
    UniqueFd fd;
};

} // namespace chif
