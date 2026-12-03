// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH

#include "wire.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

namespace chif::wire
{
namespace
{

TEST(ByteReader, ReadsLittleEndianIntegers)
{
    constexpr std::array<uint8_t, 15> buf = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    ByteReader r(buf);
    EXPECT_EQ(r.u8(), 0x01);
    EXPECT_EQ(r.u16(), 0x0302);
    EXPECT_EQ(r.u32(), 0x07060504U);
    EXPECT_EQ(r.u64(), 0x0f0e0d0c0b0a0908U);
    EXPECT_TRUE(r.ok());
    EXPECT_EQ(r.remaining(), 0U);
}

TEST(ByteReader, ReadsAtUnalignedOffsets)
{
    constexpr std::array<uint8_t, 5> buf = {0xff, 0x78, 0x56, 0x34, 0x12};
    ByteReader r(buf);
    r.skip(1);
    EXPECT_EQ(r.u32(), 0x12345678U);
}

TEST(ByteReader, ShortReadIsStickyAndReturnsZero)
{
    constexpr std::array<uint8_t, 3> buf = {0x01, 0x02, 0x03};
    ByteReader r(buf);
    EXPECT_EQ(r.u32(), 0U);
    EXPECT_FALSE(r.ok());
    // Even a read that would fit fails once the reader is in error.
    EXPECT_EQ(r.u8(), 0U);
    EXPECT_EQ(r.remaining(), 0U);
    EXPECT_TRUE(r.bytes(1).empty());
}

TEST(ByteReader, FixedStringStopsAtNul)
{
    constexpr std::array<uint8_t, 8> buf = {'A', 'B', 0, 'C', 0, 0, 0, 0};
    ByteReader r(buf);
    EXPECT_EQ(r.fixedString(8), "AB");
    EXPECT_EQ(r.position(), 8U);
}

TEST(ByteReader, FixedStringWithoutNulSpansField)
{
    constexpr std::array<uint8_t, 4> buf = {'A', 'B', 'C', 'D'};
    ByteReader r(buf);
    EXPECT_EQ(r.fixedString(4), "ABCD");
}

TEST(ByteReader, RestReturnsRemainder)
{
    constexpr std::array<uint8_t, 4> buf = {1, 2, 3, 4};
    ByteReader r(buf);
    r.skip(1);
    auto rest = r.rest();
    ASSERT_EQ(rest.size(), 3U);
    EXPECT_EQ(rest[0], 2);
    EXPECT_EQ(r.remaining(), 0U);
    EXPECT_TRUE(r.ok());
}

TEST(ByteWriter, WritesLittleEndianIntegers)
{
    std::array<uint8_t, 7> buf{};
    ByteWriter w(buf);
    w.u8(0x01).u16(0x0302).u32(0x07060504);
    EXPECT_TRUE(w.ok());
    EXPECT_EQ(w.size(), 7U);
    EXPECT_EQ(buf, (std::array<uint8_t, 7>{1, 2, 3, 4, 5, 6, 7}));
}

TEST(ByteWriter, OverflowIsStickyAndLeavesBufferAlone)
{
    std::array<uint8_t, 3> buf = {0xaa, 0xbb, 0xcc};
    ByteWriter w(buf);
    w.u32(0x11223344);
    EXPECT_FALSE(w.ok());
    w.u8(0x55);
    w.bytes(std::array<uint8_t, 1>{0x66});
    EXPECT_EQ(buf, (std::array<uint8_t, 3>{0xaa, 0xbb, 0xcc}));
    EXPECT_EQ(w.remaining(), 0U);
}

TEST(ByteWriter, FixedStringTruncatesAndTerminates)
{
    std::array<uint8_t, 4> buf{0xff, 0xff, 0xff, 0xff};
    ByteWriter w(buf);
    w.fixedString("ABCDEF", 4);
    EXPECT_EQ(buf, (std::array<uint8_t, 4>{'A', 'B', 'C', 0}));
}

TEST(ByteWriter, FixedStringPads)
{
    std::array<uint8_t, 4> buf{0xff, 0xff, 0xff, 0xff};
    ByteWriter w(buf);
    w.fixedString("A", 4);
    EXPECT_EQ(buf, (std::array<uint8_t, 4>{'A', 0, 0, 0}));
}

TEST(ByteWriter, PaddedStringMayFillField)
{
    std::array<uint8_t, 4> buf{};
    ByteWriter w(buf);
    w.paddedString("ABCDEF", 4);
    EXPECT_EQ(buf, (std::array<uint8_t, 4>{'A', 'B', 'C', 'D'}));
}

TEST(ByteWriter, ZerosClearStaleBytes)
{
    std::array<uint8_t, 3> buf{0xff, 0xff, 0xff};
    ByteWriter w(buf);
    w.zeros(3);
    EXPECT_EQ(buf, (std::array<uint8_t, 3>{}));
}

TEST(ByteWriter, PatchOverwritesWrittenValue)
{
    std::array<uint8_t, 4> buf{};
    ByteWriter w(buf);
    w.u16(0).u16(0xbeef);
    w.patch<uint16_t>(0, 0x1234);
    EXPECT_TRUE(w.ok());
    EXPECT_EQ(buf, (std::array<uint8_t, 4>{0x34, 0x12, 0xef, 0xbe}));
}

TEST(ByteWriter, PatchBeyondWrittenFails)
{
    std::array<uint8_t, 4> buf{};
    ByteWriter w(buf);
    w.u16(0);
    w.patch<uint32_t>(0, 1);
    EXPECT_FALSE(w.ok());
}

TEST(ByteWriter, ReserveClaimsRange)
{
    std::array<uint8_t, 4> buf{};
    ByteWriter w(buf);
    w.u8(1);
    auto region = w.reserve(2);
    ASSERT_EQ(region.size(), 2U);
    region[1] = 7;
    w.u8(9);
    EXPECT_EQ(buf, (std::array<uint8_t, 4>{1, 0, 7, 9}));
    EXPECT_TRUE(w.reserve(2).empty());
    EXPECT_FALSE(w.ok());
}

struct Pair
{
    static constexpr size_t wireSize = 3;
    uint8_t a = 0;
    uint16_t b = 0;

    void encode(ByteWriter& w) const
    {
        w.u8(a).u16(b);
    }

    static Pair decode(ByteReader& r)
    {
        Pair p;
        p.a = r.u8();
        p.b = r.u16();
        return p;
    }
};

TEST(Encodable, RoundTrip)
{
    std::array<uint8_t, Pair::wireSize> buf{};
    ByteWriter w(buf);
    w << Pair{.a = 7, .b = 0x0102};
    EXPECT_EQ(w.size(), Pair::wireSize);

    ByteReader r(buf);
    auto p = Pair::decode(r);
    EXPECT_EQ(p.a, 7);
    EXPECT_EQ(p.b, 0x0102);
}

constexpr bool constexprRoundTrip()
{
    std::array<uint8_t, 4> buf{};
    ByteWriter w(buf);
    w.u32(0xdeadbeef);
    ByteReader r(buf);
    return r.u32() == 0xdeadbeef;
}

static_assert(constexprRoundTrip());

} // namespace
} // namespace chif::wire
