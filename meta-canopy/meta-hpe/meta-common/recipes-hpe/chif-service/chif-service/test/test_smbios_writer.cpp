// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "smbios_writer.hpp"
#include "wire.hpp"
#include "wire_helpers.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iterator>
#include <memory>
#include <numeric>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace chif::test
{
namespace
{

constexpr size_t headersSize =
    MdrHeader::wireSize + Smbios3EntryPoint::wireSize;

/** @brief Builds a minimal SMBIOS Type 1 record (System Information).
 *
 *  The record has a formatted area of 27 bytes and one string.
 */
std::vector<uint8_t> makeType1Record()
{
    std::vector<uint8_t> rec = {0x01, 0x1B, 0x01, 0x00};
    rec.resize(0x1B, 0x00);
    rec.insert(rec.end(), {'T', 'e', 's', 't', 0x00, 0x00});
    return rec;
}

/** @brief Builds a minimal SMBIOS Type 17 record (Memory Device) with the
 *         SMBIOS 3.3 length.
 */
std::vector<uint8_t> makeType17Record()
{
    std::vector<uint8_t> rec = {0x11, 0x54, 0x11, 0x00};
    rec.resize(0x54, 0x00);
    rec.insert(rec.end(), {'D', 'I', 'M', 'M', 0x00, 0x00});
    return rec;
}

/** @brief Wraps SMBIOS records in an HPE ROM blob.
 *
 *  Layout: [u32 count] count x ([u16 size][record]).
 */
std::vector<uint8_t> wrapInBlob(
    const std::vector<std::vector<uint8_t>>& records)
{
    PacketBuilder b;
    b.u32(static_cast<uint32_t>(records.size()));
    for (const auto& rec : records)
    {
        b.u16(static_cast<uint16_t>(rec.size())).bytes(rec);
    }
    return b.get();
}

class SmbiosWriterTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        testDir = std::filesystem::temp_directory_path() /
                  ("chif_test_smbios_" + std::to_string(::getpid()));
        std::filesystem::remove_all(testDir);
        writer = std::make_unique<SmbiosWriter>(testDir);
    }

    void TearDown() override
    {
        std::filesystem::remove_all(testDir);
    }

    void writeRecords(const std::vector<std::vector<uint8_t>>& records)
    {
        writer->begin();
        writer->addRecords(wrapInBlob(records));
        ASSERT_TRUE(writer->finalize());
    }

    std::vector<uint8_t> output() const
    {
        std::ifstream in(writer->outputPath(), std::ios::binary);
        return {std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>()};
    }

    MdrHeader mdr() const
    {
        auto data = output();
        wire::ByteReader r(data);
        return MdrHeader::decode(r);
    }

    std::vector<uint8_t> entryPointBytes() const
    {
        auto data = output();
        return {data.begin() + MdrHeader::wireSize, data.begin() + headersSize};
    }

    Smbios3EntryPoint entryPoint() const
    {
        auto raw = entryPointBytes();
        wire::ByteReader r(raw);
        return Smbios3EntryPoint::decode(r);
    }

    std::filesystem::path testDir;
    std::unique_ptr<SmbiosWriter> writer;
};

TEST_F(SmbiosWriterTest, EmptyFinalize)
{
    writer->begin();
    EXPECT_FALSE(writer->finalize());
}

TEST_F(SmbiosWriterTest, SingleRecord)
{
    auto rec = makeType1Record();
    writer->begin();
    writer->addRecords(wrapInBlob({rec}));
    EXPECT_EQ(writer->dataSize(), rec.size());
    ASSERT_TRUE(writer->finalize());

    EXPECT_EQ(output().size(), headersSize + rec.size());
}

TEST_F(SmbiosWriterTest, MdrHeaderFields)
{
    auto rec = makeType1Record();
    writeRecords({rec});

    auto hdr = mdr();
    EXPECT_EQ(hdr.dirVer, 1U);
    EXPECT_EQ(hdr.mdrType, 2U);
    EXPECT_GT(hdr.timestamp, 0U);
    EXPECT_EQ(hdr.dataSize, Smbios3EntryPoint::wireSize + rec.size());
}

TEST_F(SmbiosWriterTest, Smbios3EntryPointFields)
{
    auto rec = makeType1Record();
    writeRecords({rec});

    auto raw = entryPointBytes();
    EXPECT_TRUE(
        std::ranges::equal(std::span(raw).first(5), Smbios3EntryPoint::anchor));
    auto ep = entryPoint();
    EXPECT_EQ(ep.smbiosMajor, 3);
    EXPECT_EQ(ep.smbiosMinor, 3);
    EXPECT_EQ(ep.entryPointLength, Smbios3EntryPoint::wireSize);
    EXPECT_EQ(ep.entryPointRevision, 0x01);
    EXPECT_EQ(ep.structureTableMaxSize, rec.size());
}

TEST_F(SmbiosWriterTest, Smbios3Checksum)
{
    writeRecords({makeType1Record()});

    auto raw = entryPointBytes();
    auto sum = std::accumulate(raw.begin(), raw.end(), 0U);
    EXPECT_EQ(sum % 256, 0U);
}

TEST_F(SmbiosWriterTest, MultipleRecords)
{
    auto rec1 = makeType1Record();
    auto rec17 = makeType17Record();
    writer->begin();
    writer->addRecords(wrapInBlob({rec1}));
    writer->addRecords(wrapInBlob({rec17}));
    EXPECT_EQ(writer->dataSize(), rec1.size() + rec17.size());
    ASSERT_TRUE(writer->finalize());

    EXPECT_EQ(output().size(), headersSize + rec1.size() + rec17.size());
}

TEST_F(SmbiosWriterTest, BlobWithSeveralRecords)
{
    auto rec1 = makeType1Record();
    auto rec17 = makeType17Record();
    writer->begin();
    writer->addRecords(wrapInBlob({rec1, rec17}));
    EXPECT_EQ(writer->dataSize(), rec1.size() + rec17.size());
}

TEST_F(SmbiosWriterTest, TruncatedBlobKeepsCompleteRecords)
{
    auto rec1 = makeType1Record();
    auto blob = wrapInBlob({rec1, makeType17Record()});
    blob.resize(blob.size() - 10);

    writer->begin();
    writer->addRecords(blob);
    EXPECT_EQ(writer->dataSize(), rec1.size());

    writer->begin();
    writer->addRecords(std::span(blob).first(3));
    EXPECT_EQ(writer->dataSize(), 0U);
}

TEST_F(SmbiosWriterTest, RawRecord)
{
    auto rec = makeType1Record();
    writer->begin();
    writer->addRecord(rec);
    EXPECT_EQ(writer->dataSize(), rec.size());
}

TEST_F(SmbiosWriterTest, MalformedRecordsAreDropped)
{
    const std::vector<std::vector<uint8_t>> malformed = {
        {},
        {0x01, 0x04, 0x01},                        // shorter than a header
        {0x01, 0x02, 0x01, 0x00, 0x00, 0x00},      // length below header
        {0x01, 0x08, 0x01, 0x00, 0x00, 0x00},      // length beyond record
        {0x01, 0x04, 0x01, 0x00, 'A', 0x00},       // no string terminator
        {0x01, 0x04, 0x01, 0x00, 0x00, 0x00, 'A'}, // trailing garbage
    };

    writer->begin();
    for (const auto& rec : malformed)
    {
        writer->addRecord(rec);
    }
    writer->addRecords(wrapInBlob(malformed));
    EXPECT_EQ(writer->dataSize(), 0U);
}

TEST_F(SmbiosWriterTest, MultiRecordMessageSkipsMalformedRecords)
{
    auto rec1 = makeType1Record();
    auto rec17 = makeType17Record();
    writer->begin();
    writer->addRecords(wrapInBlob({rec1, {0x01, 0x02}, rec17}));
    EXPECT_EQ(writer->dataSize(), rec1.size() + rec17.size());
}

TEST_F(SmbiosWriterTest, DirectoryVersionIncrements)
{
    writeRecords({makeType1Record()});
    const auto first = mdr().dirVer;
    writeRecords({makeType17Record()});
    EXPECT_EQ(mdr().dirVer, first + 1);
}

TEST_F(SmbiosWriterTest, DirectoryVersionSurvivesRestart)
{
    writeRecords({makeType1Record()});
    writeRecords({makeType1Record()});
    ASSERT_EQ(mdr().dirVer, 2);

    // A new writer, as after a service restart, continues from the file.
    writer = std::make_unique<SmbiosWriter>(testDir);
    writeRecords({makeType1Record()});
    EXPECT_EQ(mdr().dirVer, 3);
}

TEST_F(SmbiosWriterTest, NoTemporaryFileLeftBehind)
{
    writeRecords({makeType1Record()});
    for (const auto& entry : std::filesystem::directory_iterator(testDir))
    {
        EXPECT_EQ(entry.path().filename(), "smbios2");
    }
}

TEST_F(SmbiosWriterTest, RecordDataPreserved)
{
    auto rec = makeType1Record();
    writeRecords({rec});

    auto data = output();
    EXPECT_TRUE(std::ranges::equal(std::span(data).subspan(headersSize), rec));
}

} // namespace
} // namespace chif::test
