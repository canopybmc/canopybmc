// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "ev_storage.hpp"
#include "sram_regions.hpp"

#include <sys/types.h>
#include <unistd.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <span>
#include <string>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace chif;

namespace fs = std::filesystem;

class EvStorageTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        dir = fs::temp_directory_path() /
              ("ev_storage_test_" + std::to_string(::getpid()) + "_" +
               ::testing::UnitTest::GetInstance()->current_test_info()->name());
        fs::remove_all(dir);
        fs::create_directories(dir);
        file = dir / "evs.dat";
        sram = dir / "sram.bin";
        // Fake SRAM partition, like a fresh board: all zero
        std::ofstream(sram, std::ios::binary) << std::string(sramSize, '\0');
    }

    void TearDown() override
    {
        fs::remove_all(dir);
    }

    static std::vector<uint8_t> bytes(std::initializer_list<uint8_t> b)
    {
        return b;
    }

    void corruptSram(size_t slot, off_t at)
    {
        std::fstream f(sram, std::ios::binary | std::ios::in | std::ios::out);
        // The EV store is the first region on a fresh SRAM
        f.seekp(static_cast<off_t>(sramTableSize + slot * evSramSlotSize) + at);
        char c = 0x5a;
        f.write(&c, 1);
    }

    static constexpr size_t sramSize = 0x70000;
    fs::path dir, file, sram;
};

TEST_F(EvStorageTest, FreshStoreIsEmpty)
{
    EvStorage evs(file, sram);
    EXPECT_TRUE(evs.load());
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, SramCopySurvivesWithoutFile)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("CQHBOOTORDER", bytes({1, 2, 3})));
        ASSERT_TRUE(evs.set("CQSBOOT0001", bytes({4})));
    }

    // A freshly flashed BMC has no file, but SRAM kept the store
    fs::remove(file);

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    ASSERT_EQ(evs.count(), 2U);
    EXPECT_EQ(evs.find("CQHBOOTORDER")->data, bytes({1, 2, 3}));
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(EvStorageTest, FileIsMigratedToSram)
{
    {
        EvStorage evs(file);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("CQHMEM", bytes({0x40, 0x60})));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        EXPECT_EQ(evs.count(), 1U);
    }

    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    ASSERT_EQ(evs.count(), 1U);
    EXPECT_EQ(evs.find("CQHMEM")->data, bytes({0x40, 0x60}));
}

TEST_F(EvStorageTest, InterruptedFileUpdateKeepsSram)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }
    fs::copy_file(file, dir / "before.dat");
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({2})));
    }

    // The BMC reset after the SRAM write, before the file was replaced
    fs::copy_file(dir / "before.dat", file,
                  fs::copy_options::overwrite_existing);

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({2}));

    EvStorage reread(file);
    ASSERT_TRUE(reread.load());
    EXPECT_EQ(reread.find("A")->data, bytes({2}));
}

TEST_F(EvStorageTest, FileChangedByOlderImageWins)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("B", bytes({1})));
    }

    // An older image without the SRAM copy runs and changes the file
    {
        EvStorage old(file);
        ASSERT_TRUE(old.load());
        ASSERT_TRUE(old.set("A", bytes({7})));
        ASSERT_TRUE(old.remove("B"));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        EXPECT_EQ(evs.find("A")->data, bytes({7}));
        EXPECT_FALSE(evs.find("B"));
    }

    // The file content was copied into SRAM
    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({7}));
    EXPECT_FALSE(evs.find("B"));
}

TEST_F(EvStorageTest, CorruptFileUsesSram)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "garbage";

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({1}));
}

TEST_F(EvStorageTest, CorruptNewestSlotFallsBackToOlder)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1}))); // slot 0
        ASSERT_TRUE(evs.set("A", bytes({2}))); // slot 1
    }

    // Damage the image in slot 1, as an interrupted write would, on a
    // BMC without the file
    corruptSram(1, 40);
    fs::remove(file);

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({1}));

    // The next write goes to the damaged slot and becomes the newest
    ASSERT_TRUE(evs.set("A", bytes({3})));
    EvStorage again(file, sram);
    ASSERT_TRUE(again.load());
    EXPECT_EQ(again.find("A")->data, bytes({3}));
}

TEST_F(EvStorageTest, BothSlotsCorruptUsesFile)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("A", bytes({2})));
    }
    corruptSram(0, 40);
    corruptSram(1, 40);

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({2}));
}

TEST_F(EvStorageTest, DeleteAllPersists)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.clear());
    }

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, DeleteAllEmptiesBothSlots)
{
    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("A", bytes({2})));
        ASSERT_TRUE(evs.clear());
    }
    fs::remove(file);
    // Break the CRC of one slot; the other one must be empty as well
    corruptSram(0, 8);

    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, CorruptFileWithoutSramFails)
{
    std::ofstream(file, std::ios::binary) << "garbage";

    EvStorage evs(file, sram);
    EXPECT_FALSE(evs.load());
}

TEST_F(EvStorageTest, NoTemporaryFileLeftBehind)
{
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    ASSERT_TRUE(evs.set("A", bytes({1})));

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir))
    {
        files.push_back(entry.path());
    }
    EXPECT_THAT(files, ::testing::UnorderedElementsAre(file, sram));
}

TEST_F(EvStorageTest, ForeignSramContentIsReplaced)
{
    std::ofstream(sram, std::ios::binary | std::ios::trunc)
        << std::string(sramSize, '\xa5');
    {
        EvStorage evs(file);
        ASSERT_TRUE(evs.load());
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_TRUE(evs.load());
        EXPECT_EQ(evs.find("A")->data, bytes({1}));
    }

    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    EXPECT_EQ(evs.find("A")->data, bytes({1}));
}

TEST_F(EvStorageTest, FailedWriteRollsBack)
{
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());
    ASSERT_TRUE(evs.set("A", bytes({1})));
    ASSERT_TRUE(evs.set("B", bytes({2})));

    // Replace the SRAM device with something that cannot be opened for
    // writing.
    fs::remove(sram);
    fs::create_directory(sram);

    auto update = evs.set("A", bytes({9}));
    ASSERT_FALSE(update);
    EXPECT_EQ(update.error(), EvError::deviceError);
    EXPECT_EQ(evs.find("A")->data, bytes({1}));

    auto add = evs.set("C", bytes({3}));
    ASSERT_FALSE(add);
    EXPECT_EQ(evs.find("C"), nullptr);

    auto remove = evs.remove("A");
    ASSERT_FALSE(remove);
    ASSERT_EQ(evs.count(), 2U);
    EXPECT_EQ(evs.entries()[0].name, "A");

    ASSERT_FALSE(evs.clear());
    EXPECT_EQ(evs.count(), 2U);
}

TEST_F(EvStorageTest, ErrorCodes)
{
    EvStorage evs(file, sram);
    ASSERT_TRUE(evs.load());

    EXPECT_EQ(evs.set("", bytes({1})).error(), EvError::nameTooLong);
    EXPECT_EQ(evs.set(std::string(maxEvNameLen, 'N'), bytes({1})).error(),
              EvError::nameTooLong);
    EXPECT_EQ(evs.set("BIG", std::vector<uint8_t>(maxEvDataSize + 1)).error(),
              EvError::dataTooLarge);
    EXPECT_EQ(evs.remove("MISSING").error(), EvError::noSuchEv);
}

TEST_F(EvStorageTest, StoreFullReportsDataTooLarge)
{
    EvStorage evs(file);
    ASSERT_TRUE(evs.load());
    const std::vector<uint8_t> chunk(maxEvDataSize);
    size_t i = 0;
    while (evs.remainingSize() >= maxEvNameLen + 2 + chunk.size())
    {
        ASSERT_TRUE(evs.set("E" + std::to_string(i++), chunk));
    }
    EXPECT_EQ(evs.set("FULL", chunk).error(), EvError::dataTooLarge);
    // Replacing an EV with data of the same size still fits.
    EXPECT_TRUE(evs.set("E0", chunk));
}

TEST_F(EvStorageTest, ImageRoundTrip)
{
    const std::vector<EvEntry> entries = {
        {"CQHBOOTORDER", {1, 2, 3, 4}},
        {"EMPTY", {}},
        {std::string(maxEvNameLen - 1, 'X'), {0xff}},
    };
    auto image = EvStorage::serialize(entries);
    EXPECT_EQ(image.size(), EvStorage::imageSize(entries));
    auto parsed = EvStorage::parse(image);
    ASSERT_TRUE(parsed);
    ASSERT_EQ(parsed->size(), entries.size());
    for (size_t i = 0; i < entries.size(); ++i)
    {
        EXPECT_EQ((*parsed)[i].name, entries[i].name);
        EXPECT_EQ((*parsed)[i].data, entries[i].data);
    }
}

TEST_F(EvStorageTest, ParseRejectsTruncatedImage)
{
    const std::vector<EvEntry> entries = {{"A", {1, 2, 3}}};
    auto image = EvStorage::serialize(entries);
    for (size_t n = 0; n < image.size(); ++n)
    {
        EXPECT_FALSE(EvStorage::parse(std::span<const uint8_t>(image).first(n)))
            << n;
    }
}
