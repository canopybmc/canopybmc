// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace chif::wire
{

template <typename T>
concept Integer = std::unsigned_integral<T> && !std::same_as<T, bool>;

class ByteReader
{
  public:
    constexpr explicit ByteReader(std::span<const uint8_t> buf) noexcept :
        buf(buf)
    {}

    template <Integer T>
    constexpr T read() noexcept
    {
        auto b = take(sizeof(T));
        T value = 0;
        for (size_t i = 0; i < b.size(); ++i)
        {
            value |= static_cast<T>(static_cast<T>(b[i]) << (8 * i));
        }
        return value;
    }

    constexpr uint8_t u8() noexcept
    {
        return read<uint8_t>();
    }

    constexpr uint16_t u16() noexcept
    {
        return read<uint16_t>();
    }

    constexpr uint32_t u32() noexcept
    {
        return read<uint32_t>();
    }

    constexpr uint64_t u64() noexcept
    {
        return read<uint64_t>();
    }

    /** @brief Returns the next n bytes, or an empty span past the end. */
    constexpr std::span<const uint8_t> bytes(size_t n) noexcept
    {
        return take(n);
    }

    std::string_view fixedString(size_t width) noexcept
    {
        auto b = take(width);
        auto end = std::ranges::find(b, uint8_t{0});
        // Viewing bytes as characters is allowed by the aliasing rules.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        return {reinterpret_cast<const char*>(b.data()),
                static_cast<size_t>(end - b.begin())};
    }

    constexpr void skip(size_t n) noexcept
    {
        take(n);
    }

    /** @brief Returns the rest of the buffer and moves to its end. */
    constexpr std::span<const uint8_t> rest() noexcept
    {
        return take(remaining());
    }

    constexpr size_t remaining() const noexcept
    {
        return inBounds ? buf.size() - pos : 0;
    }

    constexpr size_t position() const noexcept
    {
        return pos;
    }

    constexpr bool ok() const noexcept
    {
        return inBounds;
    }

  private:
    constexpr std::span<const uint8_t> take(size_t n) noexcept
    {
        if (!inBounds || n > buf.size() - pos)
        {
            inBounds = false;
            return {};
        }
        auto out = buf.subspan(pos, n);
        pos += n;
        return out;
    }

    std::span<const uint8_t> buf;
    size_t pos = 0;
    bool inBounds = true;
};

class ByteWriter
{
  public:
    constexpr explicit ByteWriter(std::span<uint8_t> buf) noexcept : buf(buf) {}

    template <Integer T>
    constexpr ByteWriter& put(T value) noexcept
    {
        auto b = take(sizeof(T));
        for (size_t i = 0; i < b.size(); ++i)
        {
            b[i] = static_cast<uint8_t>(value >> (8 * i));
        }
        return *this;
    }

    constexpr ByteWriter& u8(uint8_t v) noexcept
    {
        return put(v);
    }

    constexpr ByteWriter& u16(uint16_t v) noexcept
    {
        return put(v);
    }

    constexpr ByteWriter& u32(uint32_t v) noexcept
    {
        return put(v);
    }

    constexpr ByteWriter& u64(uint64_t v) noexcept
    {
        return put(v);
    }

    constexpr ByteWriter& bytes(std::span<const uint8_t> b) noexcept
    {
        if (auto dst = take(b.size()); dst.size() == b.size())
        {
            std::ranges::copy(b, dst.begin());
        }
        return *this;
    }

    constexpr ByteWriter& zeros(size_t n) noexcept
    {
        std::ranges::fill(take(n), uint8_t{0});
        return *this;
    }

    constexpr ByteWriter& fixedString(std::string_view s, size_t width) noexcept
    {
        auto field = take(width);
        if (field.empty())
        {
            return *this;
        }

        auto offset = std::min(s.size(), field.size() - 1);
        std::ranges::transform(s.substr(0, offset), field.begin(), [](char c) {
            return static_cast<uint8_t>(c);
        });
        std::ranges::fill(field.subspan(offset), uint8_t{0});
        return *this;
    }

    /** @brief Like fixedString, but without the guaranteed NUL.
     *
     *  A string of exactly width bytes fills the whole field.
     */
    constexpr ByteWriter& paddedString(std::string_view s,
                                       size_t width) noexcept
    {
        auto field = take(width);
        auto offset = std::min(s.size(), field.size());
        std::ranges::transform(s.substr(0, offset), field.begin(), [](char c) {
            return static_cast<uint8_t>(c);
        });
        std::ranges::fill(field.subspan(offset), uint8_t{0});
        return *this;
    }

    /** @brief Claims the next n bytes for the caller to fill.
     *
     *  The caller can fill them through a nested ByteWriter, for example.
     *
     *  @return The claimed bytes, or an empty span on overflow.
     */
    constexpr std::span<uint8_t> reserve(size_t n) noexcept
    {
        return take(n);
    }

    /** @brief Overwrites an already written value.
     *
     *  Used for values such as a length known only at the end. Fails if the
     *  range was not written yet.
     */
    template <Integer T>
    constexpr ByteWriter& patch(size_t offset, T value) noexcept
    {
        if (!inBounds || offset > pos || sizeof(T) > pos - offset)
        {
            inBounds = false;
            return *this;
        }
        for (size_t i = 0; i < sizeof(T); ++i)
        {
            buf[offset + i] = static_cast<uint8_t>(value >> (8 * i));
        }
        return *this;
    }

    constexpr size_t size() const noexcept
    {
        return pos;
    }

    constexpr size_t remaining() const noexcept
    {
        return inBounds ? buf.size() - pos : 0;
    }

    constexpr bool ok() const noexcept
    {
        return inBounds;
    }

    constexpr std::span<const uint8_t> written() const noexcept
    {
        return buf.first(pos);
    }

  private:
    constexpr std::span<uint8_t> take(size_t n) noexcept
    {
        if (!inBounds || n > buf.size() - pos)
        {
            inBounds = false;
            return {};
        }
        auto out = buf.subspan(pos, n);
        pos += n;
        return out;
    }

    std::span<uint8_t> buf;
    size_t pos = 0;
    bool inBounds = true;
};

template <typename T>
concept Encodable = requires(const T& t, ByteWriter& w) {
                        { T::wireSize } -> std::convertible_to<size_t>;
                        { t.encode(w) } -> std::same_as<void>;
                    };

template <typename T>
concept Decodable = requires(ByteReader& r) {
                        { T::wireSize } -> std::convertible_to<size_t>;
                        { T::decode(r) } -> std::same_as<T>;
                    };

template <Encodable T>
constexpr ByteWriter& operator<<(ByteWriter& w, const T& value) noexcept
{
    value.encode(w);
    return w;
}

} // namespace chif::wire
