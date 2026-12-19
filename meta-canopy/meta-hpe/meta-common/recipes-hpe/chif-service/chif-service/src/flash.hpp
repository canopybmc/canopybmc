// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "unique_fd.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace chif
{

/** @brief Random read access to a flash image, without reading all of it. */
class FlashReader
{
  public:
    FlashReader() = default;
    FlashReader(const FlashReader&) = delete;
    FlashReader& operator=(const FlashReader&) = delete;
    FlashReader(FlashReader&&) = delete;
    FlashReader& operator=(FlashReader&&) = delete;
    virtual ~FlashReader() = default;

    virtual uint64_t size() const noexcept = 0;

    /** @brief Fills buf from offset in the image.
     *
     *  @return false if the range is not fully inside the image or the read
     *          fails.
     */
    virtual bool read(uint64_t offset, std::span<uint8_t> buf) const = 0;
};

/** @brief An image in memory. */
class SpanFlash final : public FlashReader
{
  public:
    explicit SpanFlash(std::span<const uint8_t> image) noexcept : image(image)
    {}

    uint64_t size() const noexcept override
    {
        return image.size();
    }

    bool read(uint64_t offset, std::span<uint8_t> buf) const override;

  private:
    std::span<const uint8_t> image;
};

/** @brief A file or MTD character device. */
class FileFlash final : public FlashReader
{
    struct Key
    {
        explicit Key() = default;
    };

  public:
    FileFlash(Key /*key*/, UniqueFd fd, uint64_t size) noexcept :
        fd(std::move(fd)), fileSize(size)
    {}

    static std::unique_ptr<FileFlash> open(const std::filesystem::path& path);

    uint64_t size() const noexcept override
    {
        return fileSize;
    }

    bool read(uint64_t offset, std::span<uint8_t> buf) const override;

  private:
    UniqueFd fd;
    uint64_t fileSize;
};

/** @brief Finds the device node of the MTD partition with the given name.
 *
 *  @param[in] procMtd - The partition list to search.
 *
 *  @return The device node, or an empty path.
 */
std::filesystem::path findMtdDevice(
    std::string_view name, const std::filesystem::path& procMtd = "/proc/mtd");

} // namespace chif
