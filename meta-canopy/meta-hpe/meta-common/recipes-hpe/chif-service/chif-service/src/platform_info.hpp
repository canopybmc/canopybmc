// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace chif
{

struct PlatformInfo
{
    /** @brief CPLD server ID from "hpe,server-id", which selects the PlatDef
     *         bundle.
     */
    std::optional<uint16_t> serverId;
    /** @brief System serial number from "serial-number". */
    std::string serial;
    /** @brief Model name from "model", e.g. "HPE ProLiant DL365 Gen11". */
    std::string model;

    /** @brief Returns the short product ID the BIOS expects.
     *
     *  @return The short product ID, e.g. "DL365G11", or "UNKNOWN".
     */
    std::string productId() const;

    static PlatformInfo read(
        const std::filesystem::path& root = "/proc/device-tree");
};

/** @brief Maps "HPE ProLiant DL365 Gen11" to "DL365G11". */
std::string shortProductId(std::string_view model);

} // namespace chif
