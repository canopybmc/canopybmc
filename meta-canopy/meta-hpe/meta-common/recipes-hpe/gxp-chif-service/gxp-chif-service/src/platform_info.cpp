// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "platform_info.hpp"

#include <phosphor-logging/lg2.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace chif
{

namespace
{

constexpr size_t maxPropertySize = 256;

std::optional<std::string> readProperty(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return std::nullopt;
    }

    std::string value(maxPropertySize + 1, '\0');
    file.read(value.data(), static_cast<std::streamsize>(value.size()));
    value.resize(static_cast<size_t>(file.gcount()));

    if (value.size() > maxPropertySize)
    {
        return std::nullopt;
    }
    return value;
}

} // namespace

std::string shortProductId(std::string_view model)
{
    constexpr std::string_view prefix = "HPE ProLiant ";
    if (model.starts_with(prefix))
    {
        model.remove_prefix(prefix.size());
    }

    std::string str(model);

    // " Gen11" becomes "G11", " Gen12" becomes "G12".
    constexpr std::string_view gen = " Gen";
    if (auto match = std::ranges::search(str, gen); !match.empty())
    {
        str.replace(match.begin(), match.end(), "G");
    }

    std::erase(str, ' ');
    return str;
}

std::string PlatformInfo::productId() const
{
    auto id = shortProductId(model);
    return id.empty() ? "UNKNOWN" : id;
}

PlatformInfo PlatformInfo::read(const std::filesystem::path& root)
{
    PlatformInfo info;

    auto serverId = readProperty(root / "hpe,server-id");
    if (serverId && serverId->size() == sizeof(uint32_t))
    {
        std::array<char, sizeof(uint32_t)> bytes{};
        std::ranges::copy(*serverId, bytes.begin());
        unsigned int id(std::bit_cast<uint32_t>(bytes));

        // Device tree cells are big-endian
        if constexpr (std::endian::native == std::endian::little)
        {
            id = std::byteswap(id);
        }

        if (id <= std::numeric_limits<uint16_t>::max())
        {
            info.serverId = static_cast<uint16_t>(id);
        }
        else
        {
            lg2::warning("Device tree: server ID {ID} out of range", "ID",
                         lg2::hex, id);
        }
    }
    else
    {
        lg2::warning("Device tree: no hpe,server-id, U-Boot too old?");
    }

    if (auto serial = readProperty(root / "serial-number"))
    {
        info.serial = serial->substr(0, serial->find('\0'));
    }
    if (info.serial.empty())
    {
        info.serial = "UNKNOWN";
        lg2::warning("Device tree: no serial number, using fallback");
    }

    if (auto model = readProperty(root / "model"))
    {
        info.model = model->substr(0, model->find('\0'));
    }
    if (info.model.empty())
    {
        lg2::warning("Device tree: no model");
    }

    lg2::info("Platform: server ID {ID}, serial {SN}, model {MODEL}", "ID",
              lg2::hex, info.serverId.value_or(0), "SN", info.serial, "MODEL",
              info.model);
    return info;
}

} // namespace chif
