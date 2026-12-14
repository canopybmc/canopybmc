// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace chif
{

/** @brief Parses an IPv4 address or mask.
 *
 *  IPv4 addresses and masks are numeric values.
 */
std::optional<uint32_t> parseV4(const std::string& s);
std::optional<std::array<uint8_t, 16>> parseV6(const std::string& s);
std::optional<std::array<uint8_t, 6>> parseMac(std::string_view s);
uint32_t prefixToMask4(uint8_t prefix);

} // namespace chif
