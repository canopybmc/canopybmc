// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <vector>

namespace chif::test
{

// Append the bytes of a trivially copyable value.
template <typename T>
void appendBytes(std::vector<uint8_t>& out, const T& value)
{
    auto bytes = std::bit_cast<std::array<uint8_t, sizeof(T)>>(value);
    out.insert(out.end(), bytes.begin(), bytes.end());
}

// Read a trivially copyable value from a stream.
template <typename T>
T readValue(std::istream& in)
{
    std::array<char, sizeof(T)> bytes{};
    in.read(bytes.data(), bytes.size());
    return std::bit_cast<T>(bytes);
}

// Read size bytes from a stream.
inline std::vector<uint8_t> readBytes(std::istream& in, size_t size)
{
    std::vector<char> bytes(size);
    in.read(bytes.data(), static_cast<std::streamsize>(size));
    return {bytes.begin(), bytes.end()};
}

} // namespace chif::test
