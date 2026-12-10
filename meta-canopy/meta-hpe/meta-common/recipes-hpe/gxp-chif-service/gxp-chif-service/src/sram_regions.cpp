// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "sram_regions.hpp"

#include <endian.h>
#include <mtd/mtd-abi.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <zlib.h>

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace chif
{

namespace
{

// Table header: [4B magic][1B version][1B count][2B reserved][4B CRC32]
constexpr size_t headerSize = 12;
constexpr size_t crcOffset = 8;
// Table entry: [4B tag][4B offset][4B size]
constexpr size_t entrySize = 12;

constexpr size_t maxEntries =
    std::min<size_t>((sramTableSize - headerSize) / entrySize, UINT8_MAX);

struct TableEntry
{
    uint32_t tag;
    uint32_t offset;
    uint32_t size;
};

std::optional<size_t> partitionSize(int fd)
{
    mtd_info_user info{};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    if (ioctl(fd, MEMGETINFO, &info) == 0)
    {
        return info.size;
    }
    struct stat st{};
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode))
    {
        return static_cast<size_t>(st.st_size);
    }
    return std::nullopt;
}

// CRC32 over the whole table with the CRC field taken as zero
uint32_t tableCrc(std::span<const uint8_t> table)
{
    constexpr std::array<uint8_t, sizeof(uint32_t)> zero{};
    uint32_t crc = crc32Of(table.first(crcOffset));
    crc = crc32Of(zero, crc);
    return crc32Of(table.subspan(crcOffset + zero.size()), crc);
}

std::optional<std::vector<TableEntry>> readTable(int fd, size_t partSize)
{
    std::vector<uint8_t> table(headerSize);
    uint32_t magic = 0;
    if (!preadAll(fd, table, 0))
    {
        return std::nullopt;
    }
    std::memcpy(&magic, table.data(), sizeof(magic));
    if (le32toh(magic) != sramTableMagic || table[4] != sramTableVersion ||
        table[5] > maxEntries)
    {
        return std::nullopt;
    }

    size_t count = table[5];
    uint32_t crc = 0;
    std::memcpy(&crc, table.data() + crcOffset, sizeof(crc));
    table.resize(headerSize + count * entrySize);
    if (!preadAll(fd, std::span(table).subspan(headerSize), headerSize) ||
        tableCrc(table) != le32toh(crc))
    {
        return std::nullopt;
    }

    std::vector<TableEntry> entries;
    for (size_t i = 0; i < count; i++)
    {
        std::array<uint32_t, 3> raw{};
        std::memcpy(raw.data(), table.data() + headerSize + i * entrySize,
                    entrySize);
        TableEntry e{le32toh(raw[0]), le32toh(raw[1]), le32toh(raw[2])};
        if (e.offset < sramTableSize || e.size > partSize ||
            e.offset > partSize - e.size)
        {
            return std::nullopt;
        }
        entries.push_back(e);
    }
    return entries;
}

bool writeTable(int fd, std::span<const TableEntry> entries)
{
    std::vector<uint8_t> table(headerSize + entries.size() * entrySize);
    uint32_t magic = htole32(sramTableMagic);
    std::memcpy(table.data(), &magic, sizeof(magic));
    table[4] = sramTableVersion;
    table[5] = static_cast<uint8_t>(entries.size());
    for (size_t i = 0; i < entries.size(); i++)
    {
        std::array<uint32_t, 3> raw{htole32(entries[i].tag),
                                    htole32(entries[i].offset),
                                    htole32(entries[i].size)};
        std::memcpy(table.data() + headerSize + i * entrySize, raw.data(),
                    entrySize);
    }
    uint32_t crc = htole32(tableCrc(table));
    std::memcpy(table.data() + crcOffset, &crc, sizeof(crc));
    return pwriteAll(fd, table, 0);
}

std::string tagName(uint32_t tag)
{
    std::string name(sizeof(tag), '\0');
    tag = htole32(tag);
    std::memcpy(name.data(), &tag, sizeof(tag));
    return name;
}

} // namespace

bool preadAll(int fd, std::span<uint8_t> buf, off_t offset)
{
    while (!buf.empty())
    {
        ssize_t n = pread(fd, buf.data(), buf.size(), offset);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            return false;
        }
        buf = buf.subspan(static_cast<size_t>(n));
        offset += n;
    }
    return true;
}

bool pwriteAll(int fd, std::span<const uint8_t> buf, off_t offset)
{
    while (!buf.empty())
    {
        ssize_t n = pwrite(fd, buf.data(), buf.size(), offset);
        if (n < 0 && errno == EINTR)
        {
            continue;
        }
        if (n <= 0)
        {
            return false;
        }
        buf = buf.subspan(static_cast<size_t>(n));
        offset += n;
    }
    return true;
}

uint32_t crc32Of(std::span<const uint8_t> buf, uint32_t crc)
{
    return static_cast<uint32_t>(
        crc32(crc, buf.data(), static_cast<uInt>(buf.size())));
}

std::filesystem::path findSramDevice()
{
    std::ifstream mtds("/proc/mtd");
    std::string line;
    const std::string quoted = std::format("\"{}\"", sramMtdName);
    while (std::getline(mtds, line))
    {
        if (!line.ends_with(quoted))
        {
            continue;
        }
        auto colon = line.find(':');
        if (colon != std::string::npos)
        {
            return std::filesystem::path("/dev") / line.substr(0, colon);
        }
    }
    return {};
}

std::optional<SramRegion> claimSramRegion(int fd, uint32_t tag, size_t size)
{
    auto partSize = partitionSize(fd);
    if (!partSize || *partSize < sramTableSize)
    {
        lg2::error("SRAM: cannot determine the partition size");
        return std::nullopt;
    }

    auto entries = readTable(fd, *partSize);
    if (!entries)
    {
        lg2::warning("SRAM: no valid region table, creating a new one");
        entries.emplace();
    }

    size_t end = sramTableSize;
    for (const auto& e : *entries)
    {
        if (e.tag == tag)
        {
            if (e.size < size)
            {
                lg2::error("SRAM: region {TAG} is too small", "TAG",
                           tagName(tag));
                return std::nullopt;
            }
            return SramRegion{static_cast<off_t>(e.offset), e.size};
        }
        end = std::max<size_t>(end, size_t{e.offset} + e.size);
    }

    size_t offset = (end + sramRegionAlign - 1) & ~(sramRegionAlign - 1);
    if (entries->size() >= maxEntries || offset > *partSize ||
        size > *partSize - offset)
    {
        lg2::error("SRAM: no space for region {TAG}", "TAG", tagName(tag));
        return std::nullopt;
    }

    entries->push_back(
        {tag, static_cast<uint32_t>(offset), static_cast<uint32_t>(size)});
    if (!writeTable(fd, *entries))
    {
        lg2::error("SRAM: failed to write the region table");
        return std::nullopt;
    }
    lg2::info("SRAM: added region {TAG} at {OFFSET}", "TAG", tagName(tag),
              "OFFSET", lg2::hex, offset);
    return SramRegion{static_cast<off_t>(offset), size};
}

} // namespace chif
