// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

// Parse the HPE Platform Definition (PlatDef) blob and extract I2C
// segment-to-bus mappings for the CHIF I2C proxy. The raw blob is
// extracted from the host BIOS SPI flash via the UEFI FV parser
// (uefi_fv.hpp), then decompressed and walked for I2CEngine records.
//
// The layout is provided by HPE.

#include "platdef_extract.hpp"

#include "flash.hpp"
#include "uefi_fv.hpp"
#include "utils.hpp"
#include "wire.hpp"

#include <zlib.h>

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>
#include <xyz/openbmc_project/Inventory/Item/Board/Motherboard/common.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace chif
{

namespace
{

using Motherboard = sdbusplus::common::xyz::openbmc_project::inventory::item::
    board::Motherboard;

constexpr auto inventoryPath = "/xyz/openbmc_project/inventory";
constexpr auto productIdProperty = "ProductId";

constexpr std::string_view bundleSignature = "$PlatdefBundle1$";

// [16 signature][u32 total size][u16 flags][u8 header length / 16]
// [u8 count][count x u16 platform ID]
struct BundleHeader
{
    static constexpr size_t wireSize = 24;

    uint32_t totalSize = 0;
    uint8_t headerLength = 0;
    uint8_t count = 0;

    static BundleHeader decode(wire::ByteReader& reader)
    {
        BundleHeader header;

        reader.skip(bundleSignature.size());
        header.totalSize = reader.u32();
        reader.skip(2); // flags
        header.headerLength = reader.u8();
        header.count = reader.u8();
        return header;
    }
};

constexpr size_t recordHeaderSize = 32;
constexpr size_t recordUnit = 16;

// [u8 type][u8 size / 16][u16 record ID][28 more header bytes]
struct RecordHeader
{
    uint8_t type = 0;
    size_t size = 0;

    static RecordHeader decode(wire::ByteReader& r)
    {
        RecordHeader h;
        h.type = r.u8();
        h.size = static_cast<size_t>(r.u8()) * recordUnit;
        r.skip(recordHeaderSize - 2);
        return h;
    }
};

// PlatDefTableData, the first record of a table
struct TableData
{
    static constexpr size_t wireSize = 112;
    static constexpr uint16_t flagZlib = 0x0010;

    std::string_view description;
    uint16_t flags = 0;
    uint8_t majorVersion = 0;
    uint8_t minorVersion = 0;
    uint32_t recordCount = 0;
    uint32_t totalSize = 0;
    uint32_t compressedSize = 0;

    static TableData decode(wire::ByteReader& reader)
    {
        TableData tabData;
        reader.skip(recordHeaderSize);
        tabData.description = reader.fixedString(32);
        tabData.flags = reader.u16();
        tabData.majorVersion = reader.u8();
        tabData.minorVersion = reader.u8();
        reader.skip(4); // build timestamp
        tabData.recordCount = reader.u32();
        tabData.totalSize = reader.u32();
        reader.skip(16); // MD5
        tabData.compressedSize = reader.u32();
        reader.skip(12); // special and build version, reserved
        return tabData;
    }
};

constexpr uint8_t recordTypeI2CEngine = 14;
constexpr uint8_t recordTypeEndOfTable = 255;
constexpr uint8_t i2cMuxTypeCpld = 1;
// After the record header: [16 reset primitive][16 alert primitive]
// [u32 flags][u8 speed][u8 engine ID][u8 segment count][9 reserved]
constexpr size_t i2cEngineFixedSize = 48;
constexpr size_t i2cEngineIdOffset = 16 + 16 + 4 + 1;
constexpr size_t i2cSegmentSize = 32;

// CPLD register base address for mux index 0. Mux N maps to register
// base + N. Derived from the device tree mux-reg-masks property.
constexpr uint8_t cpldRegisterBase = 0x84;

// APML firmware volume GUID
constexpr EfiGuid apmlFvGuid = {
    0x7EBF5AB8,
    0x525E,
    0x417C,
    {0x9B, 0x6B, 0x5E, 0xF3, 0x67, 0x85, 0x69, 0x54}};

// APML file GUID
constexpr EfiGuid apmlFileGuid = {
    0xC5F6001C,
    0x39B4,
    0x43DD,
    {0x9B, 0x9B, 0x68, 0x32, 0xF1, 0xBB, 0x4B, 0xE9}};

bool isBundle(std::span<const uint8_t> blob)
{
    return blob.size() >= BundleHeader::wireSize &&
           std::ranges::equal(blob.first(bundleSignature.size()),
                              bundleSignature, {}, {},
                              [](char c) { return static_cast<uint8_t>(c); });
}

template <std::integral T>
std::optional<T> parseNumber(std::string_view s)
{
    T value{};
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size())
    {
        return std::nullopt;
    }
    return value;
}

uint16_t muxKey(uint8_t mux, uint8_t channel)
{
    return static_cast<uint16_t>((mux << 8) | channel);
}

// Scan sysfs for i2cmux channel to bus mappings. The mux devices are named
// ahb@...:i2cmux@N and have channel-M links to their i2c-B child buses.
std::unordered_map<uint16_t, int> scanMuxTopology(
    const std::filesystem::path& root)
{
    namespace fs = std::filesystem;
    std::unordered_map<uint16_t, int> result;

    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(root, ec))
    {
        const std::string name(entry.path().filename().string());
        const size_t muxPos(name.find("i2cmux@"));
        if (!name.starts_with("ahb@") || muxPos == std::string::npos)
        {
            continue;
        }

        std::optional<unsigned char> mux =
            parseNumber<uint8_t>(std::string_view(name).substr(muxPos + 7));
        if (!mux)
        {
            continue;
        }

        std::error_code chanEc;
        for (const auto& chan : fs::directory_iterator(entry.path(), chanEc))
        {
            const std::string chanName(chan.path().filename().string());
            if (!chanName.starts_with("channel-"))
            {
                continue;
            }

            std::optional<unsigned char> channel =
                parseNumber<uint8_t>(std::string_view(chanName).substr(8));
            std::error_code linkEc;

            const auto target = fs::read_symlink(chan.path(), linkEc);
            const auto targetName = target.filename().string();
            if (!channel || linkEc || !targetName.starts_with("i2c-"))
            {
                continue;
            }

            if (auto bus =
                    parseNumber<int>(std::string_view(targetName).substr(4)))
            {
                result[muxKey(*mux, *channel)] = *bus;
            }
        }
    }
    if (ec)
    {
        lg2::warning("I2C mux scan of {PATH} failed: {ERR}", "PATH",
                     root.string(), "ERR", ec.message());
    }
    return result;
}

void parseI2cEngine(std::span<const uint8_t> record,
                    std::unordered_map<uint8_t, I2cSegmentMapping>& result)
{
    wire::ByteReader r(record);
    r.skip(recordHeaderSize + i2cEngineIdOffset);
    const auto engineId = r.u8();
    const auto count = r.u8();
    r.skip(i2cEngineFixedSize - i2cEngineIdOffset - 2);

    for (uint8_t i = 0; i < count && r.remaining() >= i2cSegmentSize; i++)
    {
        // [u32 flags][u8 speed][u8 ID][u8 parent][u8 GPU riser]
        // [8 reserved][16 mux control]
        r.skip(5);
        const auto segment = r.u8();
        r.skip(10);
        const auto muxType = r.u8();
        const auto cpldByte = r.u8();
        r.skip(1); // init mask
        const auto selectMask = r.u8();
        r.skip(12);

        if (muxType == i2cMuxTypeCpld)
        {
            result[segment] = {cpldByte, selectMask};
            lg2::debug("PlatDef I2C: engine={ENG} seg={SEG} cpld={CPLD} "
                       "chan={CH}",
                       "ENG", engineId, "SEG", lg2::hex, segment, "CPLD",
                       lg2::hex, cpldByte, "CH", selectMask);
        }
    }
}

} // namespace

std::span<const uint8_t> selectPlatDefBundle(std::span<const uint8_t> raw,
                                             std::optional<uint16_t> platformId)
{
    if (!isBundle(raw))
    {
        return raw;
    }

    for (size_t offset = 0; isBundle(raw.subspan(offset));)
    {
        wire::ByteReader reader(raw.subspan(offset));
        const auto bundle = BundleHeader::decode(reader);

        const size_t headerBytes =
            static_cast<size_t>(bundle.headerLength) * recordUnit;
        const size_t totalSize = bundle.totalSize;
        const size_t idsEnd =
            BundleHeader::wireSize + bundle.count * sizeof(uint16_t);

        if (headerBytes < idsEnd || totalSize <= headerBytes ||
            totalSize > raw.size() - offset)
        {
            lg2::error("PlatDef: malformed bundle header at {OFF} "
                       "(headerLength={HLEN}, count={CNT}, totalSize={TSZ})",
                       "OFF", lg2::hex, offset, "HLEN", bundle.headerLength,
                       "CNT", bundle.count, "TSZ", totalSize);
            return {};
        }

        bool covers = false;
        uint16_t first = 0;

        for (uint8_t i = 0; i < bundle.count; i++)
        {
            const auto id = reader.u16();
            first = i == 0 ? id : first;
            covers = covers || (platformId && id == *platformId);
        }

        // Without a platform ID the only safe choice is a blob that holds
        // a single bundle, built for one platform.
        const bool match =
            platformId ? covers
                       : offset == 0 && !isBundle(raw.subspan(totalSize));

        if (match)
        {
            lg2::info("PlatDef: using bundle at {OFF}, first {PID}", "OFF",
                      lg2::hex, offset, "PID", lg2::hex, first);
            return raw.subspan(offset + headerBytes, totalSize - headerBytes);
        }

        offset += totalSize;
    }

    if (platformId)
    {
        lg2::error("PlatDef: no bundle covers platform {PID}", "PID", lg2::hex,
                   *platformId);
    }
    else
    {
        lg2::error("PlatDef: multi-platform bundle but no platform ID known");
    }

    return {};
}

std::vector<uint8_t> decompressPlatDef(std::span<const uint8_t> table)
{
    wire::ByteReader reader(table);
    const TableData hdr(TableData::decode(reader));

    if (!reader.ok())
    {
        lg2::error("PlatDef: blob too small for table data header");
        return {};
    }

    lg2::info("PlatDef: table \"{DESC}\" v{MAJ}.{MIN}, "
              "records={CNT}, compressedSize={CSZ}",
              "DESC", std::string(hdr.description), "MAJ", hdr.majorVersion,
              "MIN", hdr.minorVersion, "CNT", hdr.recordCount, "CSZ",
              hdr.compressedSize);

    if ((hdr.flags & TableData::flagZlib) == 0)
    {
        lg2::info("PlatDef: not compressed, returning raw records");
        return {table.begin(), table.end()};
    }

    // compressedSize includes the table data header.
    if (hdr.compressedSize < TableData::wireSize ||
        hdr.compressedSize > table.size())
    {
        lg2::error("PlatDef: invalid compressedSize {SZ}", "SZ",
                   hdr.compressedSize);
        return {};
    }

    const auto compressed = table.subspan(
        TableData::wireSize, hdr.compressedSize - TableData::wireSize);

    uLongf size = hdr.totalSize;
    if (size == 0 || size > maxPlatDefSize)
    {
        size = maxPlatDefSize;
    }
    std::vector<uint8_t> result(TableData::wireSize + size);
    std::ranges::copy(table.first(TableData::wireSize), result.begin());

    const int rc = ::uncompress(result.data() + TableData::wireSize, &size,
                                compressed.data(), compressed.size());
    if (rc != Z_OK)
    {
        lg2::error("PlatDef: zlib decompress failed, rc={RC}", "RC", rc);
        return {};
    }

    result.resize(TableData::wireSize + size);
    lg2::info("PlatDef: decompressed {SZ} bytes ({CNT} records)", "SZ", size,
              "CNT", hdr.recordCount);
    return result;
}

std::optional<uint16_t> readPlatformId(sdbusplus::bus_t& bus)
{
    auto subtree = getSubtree(bus, inventoryPath, 0, {Motherboard::interface});
    if (subtree.empty())
    {
        lg2::warning("PlatDef: no motherboard inventory object below {PATH}",
                     "PATH", inventoryPath);
        return std::nullopt;
    }

    for (const auto& [path, services] : subtree)
    {
        for (const auto& service : std::views::keys(services))
        {
            auto value = getProperty<uint64_t>(
                bus, service.c_str(), path.c_str(), Motherboard::interface,
                productIdProperty);
            if (!value)
            {
                continue;
            }

            if (*value > std::numeric_limits<uint16_t>::max())
            {
                lg2::warning("PlatDef: {PROP} {VAL} on {PATH} is not a "
                             "12-bit platform ID",
                             "PROP", productIdProperty, "VAL", *value, "PATH",
                             path);
                continue;
            }

            auto id = static_cast<uint16_t>(*value);
            lg2::info("PlatDef: platform ID {PID} from {PATH}", "PID", lg2::hex,
                      id, "PATH", path);
            return id;
        }
    }

    lg2::warning("PlatDef: {PROP} not readable on any motherboard object",
                 "PROP", productIdProperty);
    return std::nullopt;
}

std::vector<uint8_t> extractPlatDef(const FlashReader& rom,
                                    std::optional<uint16_t> platformId)
{
    auto raw = extractFfsFile(rom, apmlFvGuid, apmlFileGuid);
    if (raw.empty())
    {
        lg2::info("PlatDef: APML firmware volume not found in ROM");
        return {};
    }

    auto table = selectPlatDefBundle(raw, platformId);
    if (table.empty())
    {
        return {};
    }
    return decompressPlatDef(table);
}

std::vector<uint8_t> extractPlatDef(std::optional<uint16_t> platformId)
{
    const std::filesystem::path mtd(findMtdDevice(uefiPrimeMtdName));
    if (mtd.empty())
    {
        lg2::info("PlatDef: Primary MTD MTD partition not found");
        return {};
    }

    lg2::info("PlatDef: reading from {PATH}", "PATH", mtd.string());
    auto rom = FileFlash::open(mtd);
    if (!rom)
    {
        return {};
    }

    return extractPlatDef(*rom, platformId);
}

// Records are walked using the size field (in units of 16 bytes) as the
// stride. Only I2CEngine records are parsed; all others are skipped.
std::unordered_map<uint8_t, I2cSegmentMapping> parseI2cSegments(
    std::span<const uint8_t> platDef)
{
    std::unordered_map<uint8_t, I2cSegmentMapping> result;

    // The first record is the table data where the size is included.
    wire::ByteReader first(platDef);
    const auto table = RecordHeader::decode(first);
    if (!first.ok())
    {
        return result;
    }

    if (table.size != TableData::wireSize)
    {
        lg2::error("PlatDef: unexpected table record size {SZ} "
                   "(expected {EXP}), layout may not be Gen11",
                   "SZ", table.size, "EXP", TableData::wireSize);
        return result;
    }

    for (size_t pos = 0; platDef.size() - pos >= recordHeaderSize;)
    {
        wire::ByteReader reader(platDef.subspan(pos));
        const RecordHeader hdr(RecordHeader::decode(reader));
        if (hdr.type == recordTypeEndOfTable || hdr.size == 0)
        {
            break;
        }

        if (hdr.size > platDef.size() - pos)
        {
            lg2::warning("PlatDef: record at {OFF} claims {SZ} bytes, "
                         "only {REM} remain",
                         "OFF", lg2::hex, pos, "SZ", hdr.size, "REM",
                         platDef.size() - pos);
            break;
        }

        if (hdr.type == recordTypeI2CEngine)
        {
            parseI2cEngine(platDef.subspan(pos, hdr.size), result);
        }
        pos += hdr.size;
    }

    lg2::info("PlatDef: parsed {CNT} I2C segment mappings", "CNT",
              result.size());
    return result;
}

// PlatDef maps each segment to a CPLD register and channel value, sysfs
// maps a mux index and channel number to a kernel bus. The mux index is
// the CPLD register minus cpldRegisterBase.
std::unordered_map<uint8_t, int> buildSegmentBusMap(
    const std::unordered_map<uint8_t, I2cSegmentMapping>& segments,
    const std::filesystem::path& muxRoot)
{
    const auto muxTopology = scanMuxTopology(muxRoot);
    std::unordered_map<uint8_t, int> result;

    for (const auto& [segId, mapping] : segments)
    {
        if (mapping.cpldRegister < cpldRegisterBase)
        {
            continue;
        }

        const auto muxIndex =
            static_cast<uint8_t>(mapping.cpldRegister - cpldRegisterBase);
        auto it = muxTopology.find(muxKey(muxIndex, mapping.channelValue));
        if (it == muxTopology.end())
        {
            lg2::debug("I2C map: seg={SEG} unresolved (mux={MUX} chan={CH})",
                       "SEG", lg2::hex, segId, "MUX", muxIndex, "CH",
                       mapping.channelValue);
            continue;
        }
        result[segId] = it->second;
        lg2::debug("I2C map: seg={SEG} -> mux={MUX} chan={CH} -> i2c-{BUS}",
                   "SEG", lg2::hex, segId, "MUX", muxIndex, "CH",
                   mapping.channelValue, "BUS", it->second);
    }

    lg2::info("I2C map: resolved {CNT} of {TOTAL} segments to kernel buses",
              "CNT", result.size(), "TOTAL", segments.size());
    return result;
}

} // namespace chif
