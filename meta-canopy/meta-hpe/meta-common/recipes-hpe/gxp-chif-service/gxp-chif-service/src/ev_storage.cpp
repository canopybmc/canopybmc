// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "ev_storage.hpp"

#include "sram_regions.hpp"

#include <endian.h>
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace chif
{

// Per-entry overhead on disk: 32 (name) + 2 (dataLen)
static constexpr size_t entryOverhead = maxEvNameLen + sizeof(uint16_t);
// Image header: 4 (magic) + 4 (count)
static constexpr size_t headerSize = sizeof(uint32_t) + sizeof(uint32_t);

namespace
{

// Slot header: [4B sequence][4B image length][4B CRC32]
constexpr size_t slotHeaderSize = 12;
constexpr size_t slotCrcOffset = 8;

uint32_t slotCrc(std::span<const uint8_t> hdr, std::span<const uint8_t> image)
{
    return crc32Of(image, crc32Of(hdr.first(slotCrcOffset)));
}

} // namespace

EvStorage::EvStorage(std::filesystem::path path,
                     std::filesystem::path sramPath) :
    path_(std::move(path)), sramPath_(std::move(sramPath))
{}

void EvStorage::addChangeCallback(ChangeCallback callback)
{
    changeCallbacks_.push_back(std::move(callback));
}

int EvStorage::load()
{
    entries_.clear();

    // Ensure parent directory exists (normally created by StateDirectory=)
    auto dir = path_.parent_path();
    if (!dir.empty())
    {
        std::filesystem::create_directories(dir);
    }

    auto file = readFile();
    std::optional<std::vector<EvEntry>> fileEntries;
    std::optional<uint32_t> fileCrc;
    if (file)
    {
        fileCrc = crc32Of(*file);
        fileEntries = parse(*file);
        if (!fileEntries)
        {
            lg2::error("EV storage: {PATH} is corrupt", "PATH", path_.string());
        }
    }

    auto [sram, olderCrc] = loadSram();

    // The file is written right after the SRAM slot, so it holds either the
    // newest slot or, after a reset in between, the one before it. Anything
    // else was written by something that does not know about the SRAM copy,
    // e.g. an older BMC image, and is newer.
    if (sram && fileEntries && fileCrc != sram->crc && fileCrc != olderCrc)
    {
        lg2::warning("EV storage: {PATH} changed outside of this service, "
                     "using it instead of SRAM",
                     "PATH", path_.string());
        sram.reset();
    }

    if (sram)
    {
        entries_ = std::move(sram->entries);
        lg2::info("EV storage: loaded {COUNT} entries from SRAM", "COUNT",
                  entries_.size());
        if (fileCrc != sram->crc)
        {
            saveFile(sram->image);
        }
        return 0;
    }

    if (!fileEntries)
    {
        if (file)
        {
            return -1;
        }
        lg2::info("EV storage: no copy in SRAM or {PATH}, starting fresh",
                  "PATH", path_.string());
        return 0;
    }

    entries_ = std::move(*fileEntries);
    lg2::info("EV storage: loaded {COUNT} entries from {PATH}", "COUNT",
              entries_.size(), "PATH", path_.string());
    if (sramBase_ && file && !saveSram(*file))
    {
        lg2::error("EV storage: failed to copy the store to SRAM");
    }
    return 0;
}

std::optional<std::vector<EvEntry>> EvStorage::parse(
    std::span<const uint8_t> image)
{
    if (image.size() < headerSize)
    {
        return std::nullopt;
    }

    uint32_t magic = 0;
    uint32_t count = 0;
    std::memcpy(&magic, image.data(), sizeof(magic));
    std::memcpy(&count, image.data() + sizeof(magic), sizeof(count));
    if (magic != evFileMagic || count > 10000)
    {
        return std::nullopt;
    }

    std::vector<EvEntry> entries;
    size_t pos = headerSize;
    for (uint32_t i = 0; i < count; i++)
    {
        if (pos + entryOverhead > image.size())
        {
            return std::nullopt;
        }

        auto nameField = image.subspan(pos, maxEvNameLen - 1);
        std::string name(nameField.begin(), std::ranges::find(nameField, 0));

        uint16_t dataLen = 0;
        std::memcpy(&dataLen, image.data() + pos + maxEvNameLen,
                    sizeof(dataLen));
        pos += entryOverhead;
        if (dataLen > maxEvDataSize || pos + dataLen > image.size())
        {
            return std::nullopt;
        }

        entries.push_back(
            {std::move(name),
             std::vector<uint8_t>(image.begin() + pos,
                                  image.begin() + pos + dataLen)});
        pos += dataLen;
    }
    return entries;
}

std::vector<uint8_t> EvStorage::serialize() const
{
    std::vector<uint8_t> image(serializedSize());
    uint8_t* out = image.data();

    uint32_t magic = evFileMagic;
    auto cnt = static_cast<uint32_t>(entries_.size());
    std::memcpy(out, &magic, sizeof(magic));
    std::memcpy(out + sizeof(magic), &cnt, sizeof(cnt));
    out += headerSize;

    for (const auto& entry : entries_)
    {
        std::copy_n(entry.name.begin(),
                    std::min(entry.name.size(), maxEvNameLen - 1), out);
        out += maxEvNameLen;
        auto dataLen = static_cast<uint16_t>(entry.data.size());
        std::memcpy(out, &dataLen, sizeof(dataLen));
        out += sizeof(dataLen);
        std::copy(entry.data.begin(), entry.data.end(), out);
        out += dataLen;
    }
    return image;
}

std::optional<EvStorage::SramSlot> EvStorage::readSramSlot(
    int fd, off_t regionBase, size_t slot)
{
    off_t base = regionBase + static_cast<off_t>(slot * evSramSlotSize);
    std::array<uint8_t, slotHeaderSize> hdr{};
    if (!preadAll(fd, hdr, base))
    {
        return std::nullopt;
    }
    uint32_t sequence = 0;
    uint32_t length = 0;
    uint32_t crc = 0;
    std::memcpy(&sequence, hdr.data(), sizeof(sequence));
    std::memcpy(&length, hdr.data() + 4, sizeof(length));
    std::memcpy(&crc, hdr.data() + slotCrcOffset, sizeof(crc));
    sequence = le32toh(sequence);
    length = le32toh(length);
    crc = le32toh(crc);
    static_assert(maxEvFileSize <= evSramSlotSize - slotHeaderSize);
    if (length > maxEvFileSize)
    {
        return std::nullopt;
    }

    std::vector<uint8_t> image(length);
    if (!preadAll(fd, image, base + static_cast<off_t>(hdr.size())) ||
        slotCrc(hdr, image) != crc)
    {
        return std::nullopt;
    }
    auto entries = parse(image);
    if (!entries)
    {
        return std::nullopt;
    }
    uint32_t imageCrc = crc32Of(image);
    return SramSlot{sequence, imageCrc, std::move(image), std::move(*entries)};
}

std::pair<std::optional<EvStorage::SramSlot>, std::optional<uint32_t>>
    EvStorage::loadSram()
{
    sramBase_.reset();
    sramSequence_ = 0;
    sramNextSlot_ = 0;
    if (sramPath_.empty())
    {
        return {};
    }

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int fd = open(sramPath_.c_str(), O_RDWR | O_CLOEXEC);
    if (fd < 0)
    {
        lg2::error("EV storage: failed to open {PATH}: {ERR}", "PATH",
                   sramPath_.string(), "ERR", strerror(errno));
        return {};
    }
    auto region = claimSramRegion(fd, evSramTag, 2 * evSramSlotSize);
    if (!region)
    {
        close(fd);
        return {};
    }
    sramBase_ = region->offset;
    auto a = readSramSlot(fd, region->offset, 0);
    auto b = readSramSlot(fd, region->offset, 1);
    close(fd);

    if (!a && !b)
    {
        lg2::info("EV storage: no valid copy in SRAM");
        return {};
    }

    bool aNewer = a && (!b || a->sequence - b->sequence < 0x80000000U);
    auto& newest = aNewer ? a : b;
    auto& older = aNewer ? b : a;
    if (!newest)
    {
        return {};
    }
    sramSequence_ = newest->sequence;
    sramNextSlot_ = aNewer ? 1 : 0;
    std::optional<uint32_t> olderCrc;
    if (older)
    {
        olderCrc = older->crc;
    }
    return {std::move(newest), olderCrc};
}

bool EvStorage::saveSram(std::span<const uint8_t> image)
{
    if (!sramBase_)
    {
        return false;
    }

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int fd = open(sramPath_.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0)
    {
        lg2::error("EV storage: failed to open {PATH}: {ERR}", "PATH",
                   sramPath_.string(), "ERR", strerror(errno));
        return false;
    }

    uint32_t sequence = sramSequence_ + 1;
    std::vector<uint8_t> buf(slotHeaderSize + image.size());
    uint32_t sequenceLe = htole32(sequence);
    uint32_t length = htole32(static_cast<uint32_t>(image.size()));
    std::memcpy(buf.data(), &sequenceLe, sizeof(sequenceLe));
    std::memcpy(buf.data() + 4, &length, sizeof(length));
    uint32_t crc = htole32(slotCrc(buf, image));
    std::memcpy(buf.data() + slotCrcOffset, &crc, sizeof(crc));
    std::ranges::copy(image, buf.begin() + slotHeaderSize);

    off_t base = *sramBase_ +
                 static_cast<off_t>(sramNextSlot_ * evSramSlotSize);
    bool ok = pwriteAll(fd, buf, base);
    close(fd);
    if (!ok)
    {
        lg2::error("EV storage: SRAM write failed");
        return false;
    }

    sramSequence_ = sequence;
    sramNextSlot_ = 1 - sramNextSlot_;
    return true;
}

std::optional<std::vector<uint8_t>> EvStorage::readFile() const
{
    std::ifstream file(path_, std::ios::binary);
    if (!file)
    {
        return std::nullopt;
    }
    std::vector<uint8_t> image((std::istreambuf_iterator<char>(file)), {});
    if (file.bad())
    {
        lg2::error("EV storage: failed to read {PATH}", "PATH", path_.string());
        return std::nullopt;
    }
    return image;
}

bool EvStorage::saveFile(std::span<const uint8_t> image)
{
    auto tmp = path_;
    tmp += ".tmp";

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        lg2::error("EV storage: failed to create {PATH}: {ERR}", "PATH",
                   tmp.string(), "ERR", strerror(errno));
        return false;
    }
    bool ok = pwriteAll(fd, image, 0) && fsync(fd) == 0;
    close(fd);

    std::error_code ec;
    if (ok)
    {
        std::filesystem::rename(tmp, path_, ec);
        ok = !ec;
    }
    if (!ok)
    {
        lg2::error("EV storage: failed to write {PATH}", "PATH",
                   path_.string());
        std::filesystem::remove(tmp, ec);
        // Once SRAM moves on by two slots, a stale file would look like a
        // change by an older BMC image on the next load, so drop it.
        if (sramBase_)
        {
            std::filesystem::remove(path_, ec);
        }
        return false;
    }

    auto dir = path_.parent_path();
    if (dir.empty())
    {
        dir = ".";
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
    int dirFd = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0)
    {
        fsync(dirFd);
        close(dirFd);
    }
    return true;
}

std::optional<EvEntry> EvStorage::getByIndex(uint32_t index) const
{
    if (index >= entries_.size())
    {
        return std::nullopt;
    }
    return entries_[index];
}

std::optional<EvEntry> EvStorage::getByName(const std::string& name) const
{
    auto it = std::find_if(entries_.begin(), entries_.end(),
                           [&](const EvEntry& e) { return e.name == name; });
    if (it == entries_.end())
    {
        return std::nullopt;
    }
    return *it;
}

bool EvStorage::set(const std::string& name, std::span<const uint8_t> data)
{
    if (name.empty() || name.size() >= maxEvNameLen)
    {
        return false;
    }
    if (data.size() > maxEvDataSize)
    {
        return false;
    }

    // An existing entry is updated in place.
    auto it = std::find_if(entries_.begin(), entries_.end(),
                           [&](const EvEntry& e) { return e.name == name; });
    if (it != entries_.end())
    {
        // Verify the size delta still fits within the file limit
        if (data.size() > it->data.size())
        {
            size_t delta = data.size() - it->data.size();
            if (serializedSize() + delta > maxEvFileSize)
            {
                lg2::warning(
                    "EV storage: update would exceed max size for {NAME}",
                    "NAME", name);
                return false;
            }
        }
        it->data.assign(data.begin(), data.end());
        return saveAndNotify(name);
    }

    // Check that a new entry fits the file limit.
    size_t needed = entryOverhead + data.size();
    if (serializedSize() + needed > maxEvFileSize)
    {
        lg2::warning("EV storage: no space for {NAME} ({NEEDED} bytes)", "NAME",
                     name, "NEEDED", needed);
        return false;
    }

    entries_.push_back({name, std::vector<uint8_t>(data.begin(), data.end())});
    return saveAndNotify(name);
}

bool EvStorage::del(const std::string& name)
{
    auto it = std::find_if(entries_.begin(), entries_.end(),
                           [&](const EvEntry& e) { return e.name == name; });
    if (it == entries_.end())
    {
        return false;
    }

    entries_.erase(it);
    return saveAndNotify(name);
}

bool EvStorage::deleteAll()
{
    entries_.clear();
    // Empty the older slot as well, so a corrupt newest slot cannot bring
    // the deleted store back.
    if (sramBase_ && !saveSram(serialize()))
    {
        return false;
    }
    return saveAndNotify({});
}

uint32_t EvStorage::count() const
{
    return static_cast<uint32_t>(entries_.size());
}

size_t EvStorage::remainingSize() const
{
    size_t used = serializedSize();
    return (used < maxEvFileSize) ? (maxEvFileSize - used) : 0;
}

size_t EvStorage::serializedSize() const
{
    size_t total = headerSize;
    for (const auto& entry : entries_)
    {
        total += entryOverhead + entry.data.size();
    }
    return total;
}

bool EvStorage::saveAndNotify(std::string_view name)
{
    if (!save())
    {
        return false;
    }
    for (const auto& cb : changeCallbacks_)
    {
        cb(name);
    }
    return true;
}

bool EvStorage::save()
{
    auto image = serialize();

    if (!sramBase_)
    {
        return saveFile(image);
    }

    if (!saveSram(image))
    {
        return false;
    }
    saveFile(image);
    return true;
}

} // namespace chif
