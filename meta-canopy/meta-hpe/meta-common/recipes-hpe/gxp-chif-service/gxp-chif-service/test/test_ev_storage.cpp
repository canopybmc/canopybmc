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
#include <string>
#include <vector>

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
    EXPECT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, SramCopySurvivesWithoutFile)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("CQHBOOTORDER", bytes({1, 2, 3})));
        ASSERT_TRUE(evs.set("CQSBOOT0001", bytes({4})));
    }

    // A freshly flashed BMC has no file, but SRAM kept the store
    fs::remove(file);

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    ASSERT_EQ(evs.count(), 2U);
    EXPECT_EQ(evs.getByName("CQHBOOTORDER")->data, bytes({1, 2, 3}));
    EXPECT_TRUE(fs::exists(file));
}

TEST_F(EvStorageTest, FileIsMigratedToSram)
{
    {
        EvStorage evs(file);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("CQHMEM", bytes({0x40, 0x60})));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        EXPECT_EQ(evs.count(), 1U);
    }

    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    ASSERT_EQ(evs.count(), 1U);
    EXPECT_EQ(evs.getByName("CQHMEM")->data, bytes({0x40, 0x60}));
}

TEST_F(EvStorageTest, InterruptedFileUpdateKeepsSram)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }
    fs::copy_file(file, dir / "before.dat");
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({2})));
    }

    // The BMC reset after the SRAM write, before the file was replaced
    fs::copy_file(dir / "before.dat", file,
                  fs::copy_options::overwrite_existing);

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({2}));

    EvStorage reread(file);
    ASSERT_EQ(reread.load(), 0);
    EXPECT_EQ(reread.getByName("A")->data, bytes({2}));
}

TEST_F(EvStorageTest, FileChangedByOlderImageWins)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("B", bytes({1})));
    }

    // An older image without the SRAM copy runs and changes the file
    {
        EvStorage old(file);
        ASSERT_EQ(old.load(), 0);
        ASSERT_TRUE(old.set("A", bytes({7})));
        ASSERT_TRUE(old.del("B"));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        EXPECT_EQ(evs.getByName("A")->data, bytes({7}));
        EXPECT_FALSE(evs.getByName("B"));
    }

    // The file content was copied into SRAM
    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({7}));
    EXPECT_FALSE(evs.getByName("B"));
}

TEST_F(EvStorageTest, CorruptFileUsesSram)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "garbage";

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({1}));
}

TEST_F(EvStorageTest, CorruptNewestSlotFallsBackToOlder)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1}))); // slot 0
        ASSERT_TRUE(evs.set("A", bytes({2}))); // slot 1
    }

    // Damage the image in slot 1, as an interrupted write would, on a
    // BMC without the file
    corruptSram(1, 40);
    fs::remove(file);

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({1}));

    // The next write goes to the damaged slot and becomes the newest
    ASSERT_TRUE(evs.set("A", bytes({3})));
    EvStorage again(file, sram);
    ASSERT_EQ(again.load(), 0);
    EXPECT_EQ(again.getByName("A")->data, bytes({3}));
}

TEST_F(EvStorageTest, BothSlotsCorruptUsesFile)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("A", bytes({2})));
    }
    corruptSram(0, 40);
    corruptSram(1, 40);

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({2}));
}

TEST_F(EvStorageTest, DeleteAllPersists)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.deleteAll());
    }

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, DeleteAllEmptiesBothSlots)
{
    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
        ASSERT_TRUE(evs.set("A", bytes({2})));
        ASSERT_TRUE(evs.deleteAll());
    }
    fs::remove(file);
    // Break the CRC of one slot; the other one must be empty as well
    corruptSram(0, 8);

    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.count(), 0U);
}

TEST_F(EvStorageTest, CorruptFileWithoutSramFails)
{
    std::ofstream(file, std::ios::binary) << "garbage";

    EvStorage evs(file, sram);
    EXPECT_EQ(evs.load(), -1);
}

TEST_F(EvStorageTest, NoTemporaryFileLeftBehind)
{
    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    ASSERT_TRUE(evs.set("A", bytes({1})));

    auto tmp = file;
    tmp += ".tmp";
    EXPECT_FALSE(fs::exists(tmp));
}

TEST_F(EvStorageTest, ForeignSramContentIsReplaced)
{
    std::ofstream(sram, std::ios::binary | std::ios::trunc)
        << std::string(sramSize, '\xa5');
    {
        EvStorage evs(file);
        ASSERT_EQ(evs.load(), 0);
        ASSERT_TRUE(evs.set("A", bytes({1})));
    }

    {
        EvStorage evs(file, sram);
        ASSERT_EQ(evs.load(), 0);
        EXPECT_EQ(evs.getByName("A")->data, bytes({1}));
    }

    fs::remove(file);
    EvStorage evs(file, sram);
    ASSERT_EQ(evs.load(), 0);
    EXPECT_EQ(evs.getByName("A")->data, bytes({1}));
}
