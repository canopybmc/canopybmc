// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <system_error>
#include <utility>

namespace chif
{

class UniqueFd
{
  public:
    UniqueFd() noexcept = default;

    explicit UniqueFd(int fd) noexcept : fd(fd) {}

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    UniqueFd(UniqueFd&& other) noexcept : fd(other.release()) {}

    UniqueFd& operator=(UniqueFd&& other) noexcept
    {
        if (this != &other)
        {
            reset(other.release());
        }
        return *this;
    }

    ~UniqueFd()
    {
        reset();
    }

    static std::expected<UniqueFd, std::error_code> open(
        const std::filesystem::path& path, int flags, mode_t mode = 0) noexcept
    {
        int fd = -1;

        do
        {
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
            fd = ::open(path.c_str(), flags | O_CLOEXEC, mode);
        } while (fd < 0 && errno == EINTR);

        if (fd < 0)
        {
            return std::unexpected(
                std::error_code(errno, std::generic_category()));
        }

        return UniqueFd(fd);
    }

    int get() const noexcept
    {
        return fd;
    }

    explicit operator bool() const noexcept
    {
        return fd >= 0;
    }

    int release() noexcept
    {
        return std::exchange(fd, -1);
    }

    void reset(int newFd = -1) noexcept
    {
        if (fd >= 0)
        {
            ::close(fd);
        }

        fd = newFd;
    }

  private:
    int fd = -1;
};

inline std::expected<void, std::error_code> preadAll(
    const UniqueFd& fd, std::span<uint8_t> buf, off_t offset) noexcept
{
    while (!buf.empty())
    {
        ssize_t n = ::pread(fd.get(), buf.data(), buf.size(), offset);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }

        if (n < 0)
        {
            return std::unexpected(
                std::error_code(errno, std::generic_category()));
        }

        if (n == 0)
        {
            return std::unexpected(std::make_error_code(std::errc::io_error));
        }

        buf = buf.subspan(static_cast<size_t>(n));
        offset += n;
    }
    return {};
}

inline std::expected<void, std::error_code> pwriteAll(
    const UniqueFd& fd, std::span<const uint8_t> buf, off_t offset) noexcept
{
    while (!buf.empty())
    {
        ssize_t n = ::pwrite(fd.get(), buf.data(), buf.size(), offset);

        if (n < 0 && errno == EINTR)
        {
            continue;
        }

        if (n <= 0)
        {
            return std::unexpected(
                std::error_code(n < 0 ? errno : EIO, std::generic_category()));
        }

        buf = buf.subspan(static_cast<size_t>(n));
        offset += n;
    }
    return {};
}

} // namespace chif
