// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "flash.hpp"
#include "platdef_extract.hpp"
#include "uefi_fv.hpp"
#include "wire.hpp"
#include "wire_helpers.hpp"

#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

namespace chif::test
{
namespace
{

namespace fs = std::filesystem;

constexpr EfiGuid ffs2Guid = {0x8C8CE578,
                              0x8A3D,
                              0x4F1C,
                              {0x99, 0x35, 0x89, 0x61, 0x85, 0xC3, 0x2D, 0xD3}};
constexpr EfiGuid fvName = {
    0x11111111, 0x2222, 0x3333, {1, 2, 3, 4, 5, 6, 7, 8}};
constexpr EfiGuid fileName = {
    0x44444444, 0x5555, 0x6666, {8, 7, 6, 5, 4, 3, 2, 1}};
constexpr EfiGuid otherName = {
    0x77777777, 0x8888, 0x9999, {0, 0, 0, 0, 0, 0, 0, 1}};

constexpr size_t fvOffset = 0x10000;
constexpr size_t extOffset = 0x48;

void put(std::vector<uint8_t>& img, size_t off, const PacketBuilder& b)
{
    std::ranges::copy(b.get(), img.begin() + static_cast<ptrdiff_t>(off));
}

PacketBuilder guid(const EfiGuid& g)
{
    std::array<uint8_t, EfiGuid::wireSize> raw{};
    wire::ByteWriter w(raw);
    w << g;
    PacketBuilder b;
    b.bytes(raw);
    return b;
}

PacketBuilder ffsHeader(const EfiGuid& name, uint8_t type, uint32_t size)
{
    auto b = guid(name);
    b.u16(0).u8(type).u8(0);
    b.u8(static_cast<uint8_t>(size))
        .u8(static_cast<uint8_t>(size >> 8))
        .u8(static_cast<uint8_t>(size >> 16))
        .u8(0xf8);
    return b;
}

/** @brief Builds a 128 KiB flash image with one FFS2 volume at 64 KiB.
 *
 *  The volume holds an unrelated file and a FREEFORM file with a RAW
 *  section around the payload.
 */
std::vector<uint8_t> makeImage(std::span<const uint8_t> payload,
                               const EfiGuid& volume = fvName,
                               const EfiGuid& file = fileName)
{
    std::vector<uint8_t> img(0x20000, 0xff);

    PacketBuilder fv;
    fv.zeros(16).bytes(guid(ffs2Guid).get());
    fv.u64(0x10000).u32(0x4856465F).u32(0).u16(0x48).u16(0);
    fv.u16(extOffset).u8(0).u8(2);
    put(img, fvOffset, fv);

    auto ext = guid(volume);
    ext.u32(20);
    put(img, fvOffset + extOffset, ext);

    size_t pos = fvOffset + 0x60;
    auto other = ffsHeader(otherName, 0x02, 24 + 8);
    other.zeros(8);
    put(img, pos, other);

    pos += 32;
    auto target =
        ffsHeader(file, 0x02, static_cast<uint32_t>(24 + 4 + payload.size()));
    const auto sectionSize = static_cast<uint32_t>(4 + payload.size());
    target.u8(static_cast<uint8_t>(sectionSize))
        .u8(static_cast<uint8_t>(sectionSize >> 8))
        .u8(static_cast<uint8_t>(sectionSize >> 16))
        .u8(0x19)
        .bytes(payload);
    put(img, pos, target);
    return img;
}

TEST(UefiFv, ExtractsRawSectionPayload)
{
    const std::vector<uint8_t> payload = {'A', 'P', 'M', 'L', 1, 2, 3};
    auto img = makeImage(payload);
    SpanFlash rom(img);
    EXPECT_EQ(extractFfsFile(rom, fvName, fileName), payload);
}

TEST(UefiFv, OtherVolumeIsIgnored)
{
    const std::vector<uint8_t> payload = {1, 2, 3};
    auto img = makeImage(payload, otherName);
    SpanFlash rom(img);
    EXPECT_TRUE(extractFfsFile(rom, fvName, fileName).empty());
}

TEST(UefiFv, MissingFile)
{
    auto img = makeImage(std::vector<uint8_t>{1});
    SpanFlash rom(img);
    // A FREEFORM file without a known section header is returned whole.
    EXPECT_EQ(extractFfsFile(rom, fvName, otherName),
              std::vector<uint8_t>(8, 0));
    const EfiGuid absent = {1, 2, 3, {}};
    EXPECT_TRUE(extractFfsFile(rom, fvName, absent).empty());
}

TEST(UefiFv, TruncatedImageDoesNotOverrun)
{
    const std::vector<uint8_t> payload(64, 0xab);
    auto img = makeImage(payload);
    // Cut the image inside the target file.
    for (size_t cut : {fvOffset + 10, fvOffset + extOffset + 4,
                       fvOffset + 0x60 + 40, fvOffset + 0x80 + 30})
    {
        SpanFlash rom(std::span<const uint8_t>(img).first(cut));
        EXPECT_TRUE(extractFfsFile(rom, fvName, fileName).empty()) << cut;
    }
}

TEST(UefiFv, HugeVolumeLengthDoesNotOverflow)
{
    auto img = makeImage(std::vector<uint8_t>{1});
    PacketBuilder len;
    len.u64(0xffffffffffffff00ULL);
    put(img, fvOffset + 32, len);
    SpanFlash rom(img);
    EXPECT_EQ(extractFfsFile(rom, fvName, fileName), std::vector<uint8_t>{1});
}

/** @brief Builds a table data record of 112 bytes with the given flags and
 *         sizes.
 */
PacketBuilder tableData(uint16_t flags, uint32_t totalSize,
                        uint32_t compressedSize)
{
    PacketBuilder b;
    b.u8(0x01).u8(112 / 16).u16(0x0001).zeros(28);
    b.str("test table", 32).u16(flags).u8(1).u8(2).u32(0);
    b.u32(2).u32(totalSize).zeros(16).u32(compressedSize).zeros(12);
    return b;
}

/** @brief Builds a PlatDef record list.
 *
 *  The records are table data, an I2C engine with two segments, one of them
 *  behind a CPLD mux, an unrelated record and the end marker.
 */
std::vector<uint8_t> makeRecords()
{
    PacketBuilder b;
    b.bytes(tableData(0, 0, 0).get());

    // I2C engine: 32 header + 48 fixed + 2 x 32 segments = 144 bytes
    b.u8(14).u8(144 / 16).u16(0x0100).zeros(28);
    b.zeros(32).u32(0).u8(0).u8(5).u8(2).zeros(9);
    // segment 0x33: CPLD mux at register 0x86, channel 3
    b.u32(0).u8(0).u8(0x33).u8(0).u8(0).zeros(8);
    b.u8(1).u8(0x86).u8(0).u8(3).zeros(12);
    // segment 0x40: no mux
    b.u32(0).u8(0).u8(0x40).u8(0).u8(0).zeros(8).zeros(16);

    b.u8(0x15).u8(2).u16(0x0153).zeros(28);
    b.u8(0xff).u8(2).zeros(30);
    return b.get();
}

TEST(PlatDef, ParsesCpldSegments)
{
    auto records = makeRecords();
    auto segments = parseI2cSegments(records);
    ASSERT_EQ(segments.size(), 1U);
    EXPECT_EQ(segments.at(0x33), (I2cSegmentMapping{0x86, 3}));
}

TEST(PlatDef, ParseRejectsUnknownLayout)
{
    auto records = makeRecords();
    records[1] = 6; // table record of 96 bytes
    EXPECT_TRUE(parseI2cSegments(records).empty());
}

TEST(PlatDef, ParseStopsAtOverlongRecord)
{
    auto records = makeRecords();
    records[112 + 1] = 0xff;
    EXPECT_TRUE(parseI2cSegments(records).empty());
}

TEST(PlatDef, DecompressesZlibTable)
{
    const auto records = makeRecords();
    const auto body = std::span(records).subspan(112);

    std::vector<uint8_t> compressed(compressBound(body.size()));
    uLongf len = compressed.size();
    ASSERT_EQ(compress(compressed.data(), &len, body.data(), body.size()),
              Z_OK);
    compressed.resize(len);

    auto table = tableData(0x0010, static_cast<uint32_t>(body.size()),
                           static_cast<uint32_t>(112 + len));
    table.bytes(compressed);

    auto out = decompressPlatDef(table.get());
    ASSERT_EQ(out.size(), records.size());
    EXPECT_TRUE(std::ranges::equal(std::span(out).subspan(112), body));
}

TEST(PlatDef, DecompressRejectsBadSizes)
{
    auto table = tableData(0x0010, 100, 50);
    EXPECT_TRUE(decompressPlatDef(table.get()).empty());

    auto beyond = tableData(0x0010, 100, 4096);
    EXPECT_TRUE(decompressPlatDef(beyond.get()).empty());

    auto garbage = tableData(0x0010, 100, 112 + 4);
    garbage.u32(0xdeadbeef);
    EXPECT_TRUE(decompressPlatDef(garbage.get()).empty());

    EXPECT_TRUE(decompressPlatDef(std::vector<uint8_t>(16)).empty());
}

TEST(PlatDef, UncompressedTableIsReturnedAsIs)
{
    auto records = makeRecords();
    EXPECT_EQ(decompressPlatDef(records), records);
}

/** @brief Builds a PlatDef bundle.
 *
 *  Layout:
 *  @code
 *  [signature][u32 total][u16 flags][u8 header length / 16][u8 count][ids]
 *  @endcode
 *  padded to 32 bytes, followed by a 16-byte body.
 */
PacketBuilder bundle(std::initializer_list<uint16_t> ids, uint8_t fill)
{
    PacketBuilder b;
    b.str("$PlatdefBundle1$", 16).u32(48).u16(0).u8(2);
    b.u8(static_cast<uint8_t>(ids.size()));
    for (auto id : ids)
    {
        b.u16(id);
    }
    b.zeros(32 - b.get().size());
    b.bytes(std::vector<uint8_t>(16, fill));
    return b;
}

TEST(PlatDef, UnbundledBlobIsReturnedAsIs)
{
    const std::vector<uint8_t> raw(64, 0x11);
    auto sel = selectPlatDefBundle(raw, 0x249);
    EXPECT_EQ(sel.data(), raw.data());
    EXPECT_EQ(sel.size(), raw.size());
}

TEST(PlatDef, SelectsBundleByPlatformId)
{
    PacketBuilder raw;
    raw.bytes(bundle({0x235, 0x236}, 0xaa).get());
    raw.bytes(bundle({0x249}, 0xbb).get());
    raw.zeros(16); // end marker

    auto sel = selectPlatDefBundle(raw.get(), 0x249);
    ASSERT_EQ(sel.size(), 16U);
    EXPECT_EQ(sel[0], 0xbb);

    sel = selectPlatDefBundle(raw.get(), 0x236);
    ASSERT_EQ(sel.size(), 16U);
    EXPECT_EQ(sel[0], 0xaa);

    EXPECT_TRUE(selectPlatDefBundle(raw.get(), 0x999).empty());
    // Several bundles and no platform ID: no safe choice
    EXPECT_TRUE(selectPlatDefBundle(raw.get(), std::nullopt).empty());
}

TEST(PlatDef, SingleBundleWithoutPlatformId)
{
    auto raw = bundle({0x249}, 0xcc);
    auto sel = selectPlatDefBundle(raw.get(), std::nullopt);
    ASSERT_EQ(sel.size(), 16U);
    EXPECT_EQ(sel[0], 0xcc);
}

TEST(PlatDef, MalformedBundleIsRejected)
{
    auto raw = bundle({0x249}, 0xcc).get();
    raw[17] = 0xff; // total size beyond the blob
    EXPECT_TRUE(selectPlatDefBundle(raw, 0x249).empty());

    raw = bundle({0x249}, 0xcc).get();
    raw[22] = 1; // header shorter than the ID list
    EXPECT_TRUE(selectPlatDefBundle(raw, 0x249).empty());
}

TEST(PlatDef, ExtractFromImage)
{
    // The APML volume and file
    constexpr EfiGuid apmlFv = {
        0x7EBF5AB8,
        0x525E,
        0x417C,
        {0x9B, 0x6B, 0x5E, 0xF3, 0x67, 0x85, 0x69, 0x54}};
    constexpr EfiGuid apmlFile = {
        0xC5F6001C,
        0x39B4,
        0x43DD,
        {0x9B, 0x9B, 0x68, 0x32, 0xF1, 0xBB, 0x4B, 0xE9}};

    auto records = makeRecords();
    auto img = makeImage(records, apmlFv, apmlFile);
    SpanFlash rom(img);
    EXPECT_EQ(extractPlatDef(rom, 0x249), records);
}

class MuxTopologyTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        root = fs::temp_directory_path() /
               ("mux_test_" + std::to_string(::getpid()));
        fs::remove_all(root);
        auto mux = root / "ahb@80000000:i2cmux@2";
        fs::create_directories(mux);
        fs::create_directory_symlink("../i2c-17", mux / "channel-3");
        fs::create_directory_symlink("../i2c-18", mux / "channel-4");
        fs::create_directories(root / "ahb@80000000:i2cmux@x");
        masks = root / "mux-reg-masks";
        setMasks(std::string("\0\0\0\x84\0\0\0\xff", 8));
    }

    void TearDown() override
    {
        fs::remove_all(root);
    }

    void setMasks(const std::string& cells)
    {
        std::ofstream(masks, std::ios::binary) << cells;
    }

    fs::path root;
    fs::path masks;
};

TEST_F(MuxTopologyTest, ResolvesSegmentsToBuses)
{
    std::unordered_map<uint8_t, I2cSegmentMapping> segments = {
        {0x33, {0x86, 3}}, // mux 2, channel 3
        {0x34, {0x86, 5}}, // no such channel
        {0x35, {0x10, 3}}, // below the CPLD register base
    };
    auto map = buildSegmentBusMap(segments, root, masks);
    ASSERT_EQ(map.size(), 1U);
    EXPECT_EQ(map.at(0x33), 17);
}

TEST_F(MuxTopologyTest, BaseComesFromDeviceTree)
{
    setMasks(std::string("\0\0\0\x74", 4));
    std::unordered_map<uint8_t, I2cSegmentMapping> segments = {
        {0x33, {0x76, 3}}, // mux 2, channel 3
        {0x34, {0x86, 3}},
    };
    auto map = buildSegmentBusMap(segments, root, masks);
    ASSERT_EQ(map.size(), 1U);
    EXPECT_EQ(map.at(0x33), 17);
}

TEST_F(MuxTopologyTest, UnusableMasksGiveEmptyMap)
{
    std::unordered_map<uint8_t, I2cSegmentMapping> segments = {
        {0x33, {0x86, 3}}};
    setMasks(std::string("\0\0\x84", 3));
    EXPECT_TRUE(buildSegmentBusMap(segments, root, masks).empty());
    setMasks(std::string("\0\x01\0\x84", 4));
    EXPECT_TRUE(buildSegmentBusMap(segments, root, masks).empty());
    EXPECT_TRUE(buildSegmentBusMap(segments, root, root / "missing").empty());
}

TEST_F(MuxTopologyTest, MissingRootGivesEmptyMap)
{
    std::unordered_map<uint8_t, I2cSegmentMapping> segments = {
        {0x33, {0x86, 3}}};
    EXPECT_TRUE(buildSegmentBusMap(segments, root / "missing", masks).empty());
}

TEST(Mtd, FindsPartitionByName)
{
    auto path = fs::temp_directory_path() /
                ("proc_mtd_" + std::to_string(::getpid()));
    std::ofstream(path) << "dev:    size   erasesize  name\n"
                        << "mtd0: 00100000 00001000 \"u-boot\"\n"
                        << "mtd5: 02000000 00001000 \"host-prime\"\n";
    EXPECT_EQ(findMtdDevice("host-prime", path), "/dev/mtd5");
    EXPECT_TRUE(findMtdDevice("prime", path).empty());
    fs::remove(path);
}

} // namespace
} // namespace chif::test
