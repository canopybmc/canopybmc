// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "ev_storage.hpp"

#include "sram_regions.hpp"
#include "unique_fd.hpp"
#include "wire.hpp"

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace chif
{

namespace
{

constexpr size_t entryOverhead = maxEvNameLen + sizeof(uint16_t);
constexpr size_t headerSize = 2 * sizeof(uint32_t);
constexpr size_t maxEntries = (maxEvFileSize - headerSize) / entryOverhead;

struct SlotHeader
{
    static constexpr size_t wireSize = 3 * sizeof(uint32_t);
    // The CRC covers the header up to here, then the image.
    static constexpr size_t crcOffset = 2 * sizeof(uint32_t);

    uint32_t sequence = 0;
    uint32_t length = 0;
    uint32_t crc = 0;

    void encode(wire::ByteWriter& w) const
    {
        w.u32(sequence).u32(length).u32(crc);
    }

    static SlotHeader decode(wire::ByteReader& r)
    {
        SlotHeader h;
        h.sequence = r.u32();
        h.length = r.u32();
        h.crc = r.u32();
        return h;
    }
};

uint32_t slotCrc(std::span<const uint8_t> hdr, std::span<const uint8_t> image)
{
    return crc32Of(image, crc32Of(hdr.first(SlotHeader::crcOffset)));
}

} // namespace

EvStorage::EvStorage(std::filesystem::path path,
                     std::filesystem::path sramPath) :
    path(std::move(path)), sramPath(std::move(sramPath))
{}

void EvStorage::addChangeCallback(ChangeCallback callback)
{
    changeCallbacks.push_back(std::move(callback));
}

size_t EvStorage::imageSize(std::span<const EvEntry> entries) noexcept
{
    size_t total = headerSize;
    for (const auto& entry : entries)
    {
        total += entryOverhead + entry.data.size();
    }
    return total;
}

std::vector<uint8_t> EvStorage::serialize(std::span<const EvEntry> entries)
{
    std::vector<uint8_t> image(imageSize(entries));
    wire::ByteWriter writer(image);
    writer.u32(evFileMagic).u32(static_cast<uint32_t>(entries.size()));
    for (const auto& entry : entries)
    {
        writer.fixedString(entry.name, maxEvNameLen)
            .u16(static_cast<uint16_t>(entry.data.size()))
            .bytes(entry.data);
    }
    return image;
}

std::optional<std::vector<EvEntry>> EvStorage::parse(
    std::span<const uint8_t> image)
{
    wire::ByteReader reader(image);
    const auto magic = reader.u32();
    const auto count = reader.u32();
    if (!reader.ok() || magic != evFileMagic || count > maxEntries)
    {
        return std::nullopt;
    }

    std::vector<EvEntry> entries;
    entries.reserve(count);
    for (uint32_t i = 0; i < count; i++)
    {
        std::string_view name =
            reader.fixedString(maxEvNameLen).substr(0, maxEvNameLen - 1);

        const uint16_t dataLen(reader.u16());
        std::span<const uint8_t> data(reader.bytes(dataLen));

        if (!reader.ok() || dataLen > maxEvDataSize)
        {
            return std::nullopt;
        }
        entries.push_back({std::string(name),
                           std::vector<uint8_t>(data.begin(), data.end())});
    }
    return entries;
}

bool EvStorage::load()
{
    entryList.clear();

    // The parent directory normally comes from StateDirectory=.
    std::error_code ec;
    if (auto dir = path.parent_path(); !dir.empty())
    {
        std::filesystem::create_directories(dir, ec);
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
            lg2::error("EV storage: {PATH} is corrupt", "PATH", path.string());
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
                     "PATH", path.string());
        sram.reset();
    }

    if (sram)
    {
        entryList = std::move(sram->entries);
        lg2::info("EV storage: loaded {COUNT} entries from SRAM", "COUNT",
                  entryList.size());
        if (fileCrc != sram->crc)
        {
            saveFile(sram->image);
        }
        return true;
    }

    if (!fileEntries)
    {
        if (file)
        {
            return false;
        }
        lg2::info("EV storage: no copy in SRAM or {PATH}, starting fresh",
                  "PATH", path.string());
        return true;
    }

    entryList = std::move(*fileEntries);
    lg2::info("EV storage: loaded {COUNT} entries from {PATH}", "COUNT",
              entryList.size(), "PATH", path.string());
    if (sramBase && file && !saveSram(*file))
    {
        lg2::error("EV storage: failed to copy the store to SRAM");
    }
    return true;
}

std::optional<EvStorage::SramSlot> EvStorage::readSramSlot(
    const UniqueFd& fd, off_t regionBase, size_t slot)
{
    const off_t base = regionBase + static_cast<off_t>(slot * evSramSlotSize);
    std::array<uint8_t, SlotHeader::wireSize> raw{};
    if (!preadAll(fd, raw, base))
    {
        return std::nullopt;
    }
    wire::ByteReader r(raw);
    const auto hdr = SlotHeader::decode(r);
    static_assert(maxEvFileSize <= evSramSlotSize - SlotHeader::wireSize);
    if (hdr.length > maxEvFileSize)
    {
        return std::nullopt;
    }

    std::vector<uint8_t> image(hdr.length);
    if (!preadAll(fd, image, base + static_cast<off_t>(SlotHeader::wireSize)) ||
        slotCrc(raw, image) != hdr.crc)
    {
        return std::nullopt;
    }
    auto entries = parse(image);
    if (!entries)
    {
        return std::nullopt;
    }
    const uint32_t imageCrc = crc32Of(image);
    return SramSlot{hdr.sequence, imageCrc, std::move(image),
                    std::move(*entries)};
}

std::pair<std::optional<EvStorage::SramSlot>, std::optional<uint32_t>>
    EvStorage::loadSram()
{
    sramBase.reset();
    sramSequence = 0;
    sramNextSlot = 0;
    if (sramPath.empty())
    {
        return {};
    }

    auto fd = UniqueFd::open(sramPath, O_RDWR);
    if (!fd)
    {
        lg2::error("EV storage: failed to open {PATH}: {ERR}", "PATH",
                   sramPath.string(), "ERR", fd.error().message());
        return {};
    }
    auto region = claimSramRegion(fd->get(), evSramTag, 2 * evSramSlotSize);
    if (!region)
    {
        return {};
    }
    sramBase = region->offset;
    auto a = readSramSlot(*fd, region->offset, 0);
    auto b = readSramSlot(*fd, region->offset, 1);

    if (!a && !b)
    {
        lg2::info("EV storage: no valid copy in SRAM");
        return {};
    }

    const bool aNewer = a && (!b || a->sequence - b->sequence < 0x80000000U);
    auto& newest = aNewer ? a : b;
    auto& older = aNewer ? b : a;
    if (!newest)
    {
        return {};
    }
    sramSequence = newest->sequence;
    sramNextSlot = aNewer ? 1 : 0;
    lg2::debug("EV storage: SRAM slot {SLOT} is newest, sequence {SEQ}", "SLOT",
               1 - sramNextSlot, "SEQ", sramSequence);
    std::optional<uint32_t> olderCrc;
    if (older)
    {
        olderCrc = older->crc;
    }
    return {std::move(newest), olderCrc};
}

bool EvStorage::saveSram(std::span<const uint8_t> image)
{
    if (!sramBase)
    {
        return false;
    }

    auto fd = UniqueFd::open(sramPath, O_WRONLY);
    if (!fd)
    {
        lg2::error("EV storage: failed to open {PATH}: {ERR}", "PATH",
                   sramPath.string(), "ERR", fd.error().message());
        return false;
    }

    SlotHeader hdr{
        .sequence = sramSequence + 1,
        .length = static_cast<uint32_t>(image.size()),
    };
    std::array<uint8_t, SlotHeader::wireSize> raw{};
    wire::ByteWriter w(raw);
    w << hdr;
    hdr.crc = slotCrc(raw, image);
    w.patch(SlotHeader::crcOffset, hdr.crc);

    // writing the image before the header in case power is lost during write
    const off_t base =
        *sramBase + static_cast<off_t>(sramNextSlot * evSramSlotSize);
    if (auto r = pwriteAll(*fd, image,
                           base + static_cast<off_t>(SlotHeader::wireSize));
        !r)
    {
        lg2::error("EV storage: SRAM write failed: {ERR}", "ERR",
                   r.error().message());
        return false;
    }
    if (auto r = pwriteAll(*fd, raw, base); !r)
    {
        lg2::error("EV storage: SRAM write failed: {ERR}", "ERR",
                   r.error().message());
        return false;
    }

    lg2::debug("EV storage: wrote {BYTES} bytes to SRAM slot {SLOT}, "
               "sequence {SEQ}",
               "BYTES", image.size(), "SLOT", sramNextSlot, "SEQ",
               hdr.sequence);
    sramSequence = hdr.sequence;
    sramNextSlot = 1 - sramNextSlot;
    return true;
}

std::optional<std::vector<uint8_t>> EvStorage::readFile() const
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::nullopt;
    }

    std::vector<uint8_t> image((std::istreambuf_iterator<char>(file)), {});
    if (file.bad())
    {
        lg2::error("EV storage: failed to read {PATH}", "PATH", path.string());
        return std::nullopt;
    }
    return image;
}

bool EvStorage::saveFile(std::span<const uint8_t> image)
{
    auto tmp = path;
    tmp += ".tmp";

    bool ok = false;
    if (auto fd = UniqueFd::open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600))
    {
        ok = pwriteAll(*fd, image, 0) && ::fsync(fd->get()) == 0;
    }
    else
    {
        lg2::error("EV storage: failed to create {PATH}: {ERR}", "PATH",
                   tmp.string(), "ERR", fd.error().message());
    }

    std::error_code ec;
    if (ok)
    {
        std::filesystem::rename(tmp, path, ec);
        ok = !ec;
    }
    if (!ok)
    {
        lg2::error("EV storage: failed to write {PATH}", "PATH", path.string());
        std::filesystem::remove(tmp, ec);

        // Once SRAM moves on by two slots, a stale file would look like a
        // change by an older BMC image on the next load, so drop it.
        if (sramBase)
        {
            std::filesystem::remove(path, ec);
        }
        return false;
    }

    auto dir = path.parent_path();
    if (auto dirFd =
            UniqueFd::open(dir.empty() ? "." : dir, O_RDONLY | O_DIRECTORY))
    {
        ::fsync(dirFd->get());
    }
    return true;
}

bool EvStorage::save()
{
    const auto image = serialize(entryList);

    if (!sramBase)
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

std::expected<void, EvError> EvStorage::notify(std::string_view name)
{
    for (const auto& cb : changeCallbacks)
    {
        cb(name);
    }
    return {};
}

std::vector<EvEntry>::iterator EvStorage::findMutable(std::string_view name)
{
    return std::ranges::find(entryList, name, &EvEntry::name);
}

const EvEntry* EvStorage::find(std::string_view name) const noexcept
{
    auto it = std::ranges::find(entryList, name, &EvEntry::name);
    return it == entryList.end() ? nullptr : &*it;
}

std::expected<void, EvError> EvStorage::set(std::string_view name,
                                            std::span<const uint8_t> data)
{
    if (name.empty() || name.size() >= maxEvNameLen || name.contains('\0'))
    {
        return std::unexpected(EvError::nameTooLong);
    }
    if (data.size() > maxEvDataSize)
    {
        return std::unexpected(EvError::dataTooLarge);
    }

    const size_t used = imageSize(entryList);
    auto it = findMutable(name);
    const size_t oldSize =
        it == entryList.end() ? 0 : entryOverhead + it->data.size();
    if (used - oldSize + entryOverhead + data.size() > maxEvFileSize)
    {
        lg2::warning("EV storage: no space for {NAME} ({BYTES} bytes)", "NAME",
                     name, "BYTES", data.size());
        return std::unexpected(EvError::dataTooLarge);
    }

    if (it != entryList.end())
    {
        auto old = std::exchange(
            it->data, std::vector<uint8_t>(data.begin(), data.end()));

        if (!save())
        {
            it->data = std::move(old);
            return std::unexpected(EvError::deviceError);
        }
    }
    else
    {
        entryList.push_back({std::string(name),
                             std::vector<uint8_t>(data.begin(), data.end())});

        if (!save())
        {
            entryList.pop_back();
            return std::unexpected(EvError::deviceError);
        }
    }
    return notify(name);
}

std::expected<void, EvError> EvStorage::remove(std::string_view name)
{
    auto it = findMutable(name);
    if (it == entryList.end())
    {
        return std::unexpected(EvError::noSuchEv);
    }

    const auto pos = it - entryList.begin();
    EvEntry old = std::move(*it);
    entryList.erase(it);
    if (!save())
    {
        entryList.insert(entryList.begin() + pos, std::move(old));
        return std::unexpected(EvError::deviceError);
    }
    return notify(old.name);
}

std::expected<void, EvError> EvStorage::clear()
{
    auto old = std::exchange(entryList, {});
    if (!save())
    {
        entryList = std::move(old);
        return std::unexpected(EvError::deviceError);
    }
    // Empty the older slot as well, so a corrupt newest slot cannot bring
    // the deleted store back.
    if (sramBase && !saveSram(serialize(entryList)))
    {
        lg2::warning("EV storage: failed to empty the older SRAM slot");
    }
    return notify({});
}

size_t EvStorage::remainingSize() const noexcept
{
    const size_t used = imageSize(entryList);
    return used < maxEvFileSize ? maxEvFileSize - used : 0;
}

} // namespace chif
