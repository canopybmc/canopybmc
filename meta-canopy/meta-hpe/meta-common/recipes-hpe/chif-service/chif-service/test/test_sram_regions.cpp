// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "sram_regions.hpp"

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>

#include <gtest/gtest.h>

using namespace chif;

namespace fs = std::filesystem;

namespace
{
constexpr uint32_t tagA = 0x41414141; ///< "AAAA"
constexpr uint32_t tagB = 0x42424242; ///< "BBBB"
} // namespace

class SramRegionsTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        path =
            fs::temp_directory_path() /
            ("sram_regions_test_" + std::to_string(::getpid()) + "_" +
             ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::ofstream(path, std::ios::binary) << std::string(sramSize, '\0');
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX API
        fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
        ASSERT_GE(fd, 0);
    }

    void TearDown() override
    {
        close(fd);
        fs::remove(path);
    }

    void poke(off_t at, uint8_t value) const
    {
        ASSERT_EQ(pwrite(fd, &value, 1, at), 1);
    }

    static constexpr size_t sramSize = 0x70000;
    fs::path path;
    int fd = -1;
};

TEST_F(SramRegionsTest, RegionsFollowTheTable)
{
    auto a = claimSramRegion(fd, tagA, 0x1800);
    ASSERT_TRUE(a);
    EXPECT_EQ(a->offset, static_cast<off_t>(sramTableSize));
    EXPECT_EQ(a->size, 0x1800U);

    auto b = claimSramRegion(fd, tagB, 0x100);
    ASSERT_TRUE(b);
    EXPECT_EQ(b->offset, static_cast<off_t>(sramTableSize + 0x2000));
}

TEST_F(SramRegionsTest, ExistingRegionIsKept)
{
    ASSERT_TRUE(claimSramRegion(fd, tagA, 0x1000));
    auto b = claimSramRegion(fd, tagB, 0x1000);
    ASSERT_TRUE(b);

    auto again = claimSramRegion(fd, tagB, 0x800);
    ASSERT_TRUE(again);
    EXPECT_EQ(again->offset, b->offset);
    EXPECT_EQ(again->size, 0x1000U);
}

TEST_F(SramRegionsTest, TooSmallRegionIsRejected)
{
    ASSERT_TRUE(claimSramRegion(fd, tagA, 0x1000));
    EXPECT_FALSE(claimSramRegion(fd, tagA, 0x2000));
}

TEST_F(SramRegionsTest, CorruptTableIsRecreated)
{
    ASSERT_TRUE(claimSramRegion(fd, tagA, 0x1000));
    ASSERT_TRUE(claimSramRegion(fd, tagB, 0x1000));
    poke(16, 0x5a); // inside the first entry

    // The old regions are gone, so B now gets the first slot
    auto b = claimSramRegion(fd, tagB, 0x1000);
    ASSERT_TRUE(b);
    EXPECT_EQ(b->offset, static_cast<off_t>(sramTableSize));
}

TEST_F(SramRegionsTest, RegionMustFit)
{
    EXPECT_FALSE(claimSramRegion(fd, tagA, sramSize));
    auto a = claimSramRegion(fd, tagA, sramSize - sramTableSize);
    ASSERT_TRUE(a);
    EXPECT_FALSE(claimSramRegion(fd, tagB, 1));
}
