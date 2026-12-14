// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "platform_info.hpp"

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <ios>
#include <string>

#include <gtest/gtest.h>

namespace chif
{
namespace
{

namespace fs = std::filesystem;

class PlatformInfoTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        root = fs::temp_directory_path() /
               ("dt_test_" + std::to_string(::getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
    }

    void TearDown() override
    {
        fs::remove_all(root);
    }

    void write(const std::string& name, const std::string& value)
    {
        std::ofstream(root / name, std::ios::binary) << value;
    }

    fs::path root;
};

TEST_F(PlatformInfoTest, ReadsDeviceTree)
{
    write("hpe,server-id", std::string("\0\0\x02\x49", 4));
    write("serial-number", std::string("CZ12345678\0", 11));
    write("model", std::string("HPE ProLiant DL320 Gen11\0", 25));

    auto info = PlatformInfo::read(root);
    EXPECT_EQ(info.serverId, 0x249);
    EXPECT_EQ(info.serial, "CZ12345678");
    EXPECT_EQ(info.model, "HPE ProLiant DL320 Gen11");
    EXPECT_EQ(info.productId(), "DL320G11");
}

TEST_F(PlatformInfoTest, MissingPropertiesFallBack)
{
    auto info = PlatformInfo::read(root);
    EXPECT_FALSE(info.serverId);
    EXPECT_EQ(info.serial, "UNKNOWN");
    EXPECT_EQ(info.productId(), "UNKNOWN");
}

TEST_F(PlatformInfoTest, RejectsMalformedServerId)
{
    write("hpe,server-id", std::string("\x02\x49", 2));
    EXPECT_FALSE(PlatformInfo::read(root).serverId);

    write("hpe,server-id", std::string("\x00\x01\x00\x00", 4));
    EXPECT_FALSE(PlatformInfo::read(root).serverId);
}

TEST_F(PlatformInfoTest, OversizedPropertyIsIgnored)
{
    write("serial-number", std::string(1000, 'A'));
    EXPECT_EQ(PlatformInfo::read(root).serial, "UNKNOWN");
}

TEST(ShortProductId, MapsModelNames)
{
    EXPECT_EQ(shortProductId("HPE ProLiant DL365 Gen11"), "DL365G11");
    EXPECT_EQ(shortProductId("HPE ProLiant DL380a Gen11"), "DL380aG11");
    EXPECT_EQ(shortProductId("Other Board"), "OtherBoard");
    EXPECT_EQ(shortProductId(""), "");
}

} // namespace
} // namespace chif
