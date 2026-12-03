// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "flash.hpp"

#include "unique_fd.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace chif
{

namespace
{

bool inRange(uint64_t offset, size_t len, uint64_t size)
{
    return offset <= size && len <= size - offset;
}

} // namespace

bool SpanFlash::read(uint64_t offset, std::span<uint8_t> buf) const
{
    if (!inRange(offset, buf.size(), image.size()))
    {
        return false;
    }

    std::ranges::copy(image.subspan(offset, buf.size()), buf.begin());
    return true;
}

std::unique_ptr<FileFlash> FileFlash::open(const std::filesystem::path& path)
{
    auto fd = UniqueFd::open(path, O_RDONLY);
    if (!fd)
    {
        lg2::error("Failed to open {PATH}: {ERR}", "PATH", path.string(), "ERR",
                   fd.error().message());
        return nullptr;
    }

    const off_t end = ::lseek(fd->get(), 0, SEEK_END);
    if (end <= 0)
    {
        lg2::error("Failed to determine the size of {PATH}", "PATH",
                   path.string());
        return nullptr;
    }

    return std::make_unique<FileFlash>(Key{}, std::move(*fd),
                                       static_cast<uint64_t>(end));
}

bool FileFlash::read(uint64_t offset, std::span<uint8_t> buf) const
{
    if (!inRange(offset, buf.size(), fileSize) ||
        offset > static_cast<uint64_t>(std::numeric_limits<off_t>::max()))
    {
        return false;
    }

    return preadAll(fd, buf, static_cast<off_t>(offset)).has_value();
}

std::filesystem::path findMtdDevice(std::string_view name,
                                    const std::filesystem::path& procMtd)
{
    // mtd3: 00020000 00001000 "nvram"
    std::ifstream mtds(procMtd);
    std::string line;
    const std::string quoted = std::format("\"{}\"", name);

    while (std::getline(mtds, line))
    {
        if (!line.ends_with(quoted))
        {
            continue;
        }

        size_t colon(line.find(':'));
        if (colon != std::string::npos)
        {
            return std::filesystem::path("/dev") / line.substr(0, colon);
        }
    }
    return {};
}

} // namespace chif
