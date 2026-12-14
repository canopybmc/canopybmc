// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "bios_config_service.hpp"

#include "dbus.hpp"
#include "ev_storage.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/BIOSConfig/Manager/client.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace chif
{

namespace
{
using ManagerClient =
    sdbusplus::client::xyz::openbmc_project::bios_config::Manager<>;

constexpr std::chrono::milliseconds publishDelay{200};
constexpr std::chrono::seconds retryDelay{5};
constexpr int maxPublishAttempts = 24;

uint16_t readLe16(std::span<const uint8_t> data, size_t offset)
{
    return static_cast<uint16_t>(data[offset]) |
           static_cast<uint16_t>(static_cast<uint16_t>(data[offset + 1]) << 8);
}

} // namespace

BiosConfigService::BiosConfigService(sdbusplus::async::context& ctx,
                                     EvStorage& evStorage) :
    ctx(ctx), evStorage(evStorage),
    publisher(ctx, publishDelay, [this] { return publishSoon(); })
{
    // Refresh whenever a boot-option EV changes (or on a bulk clear). Other
    // EV writes (e.g. CQHBOOTORDER from BootService) are ignored to avoid
    // needless republishing.
    evStorage.addChangeCallback([this](std::string_view name) {
        if (name.empty() || name.starts_with(bootOptionEvPrefix))
        {
            publisher.trigger();
        }
    });
}

sdbusplus::async::task<> BiosConfigService::run()
{
    // The manager may start after this service.
    for (int attempt = 0; attempt < maxPublishAttempts; ++attempt)
    {
        if (co_await publish())
        {
            co_return;
        }
        co_await sdbusplus::async::sleep_for(ctx, retryDelay);
    }
    lg2::error("BIOS config: giving up, the boot options are published on "
               "the next change");
}

sdbusplus::async::task<> BiosConfigService::publishSoon()
{
    co_await publish();
}

std::optional<std::string> BiosConfigService::parseBootOptionName(
    std::span<const uint8_t> data)
{
    if (data.size() < 16)
    {
        return std::nullopt;
    }

    uint16_t bootStrLen = readLe16(data, 14);
    size_t nameOffset = 16 + bootStrLen + 6 + 2; // past structuredBootStr,
                                                 // reserved, uefi len field
    if (nameOffset >= data.size())
    {
        return std::nullopt;
    }

    std::string name;
    for (size_t i = nameOffset; i + 1 < data.size(); i += 2)
    {
        uint16_t ch = readLe16(data, i);
        if (ch == 0)
        {
            break;
        }
        // Boot option names are usually ASCII. Remove anything
        // outside of printable ASCII rather than mangling the UTF-16.
        name.push_back((ch >= 0x20 && ch < 0x7f) ? static_cast<char>(ch) : '?');
    }

    if (name.empty())
    {
        return std::nullopt;
    }
    return name;
}

std::optional<std::string> BiosConfigService::bootOptionId(
    const std::string& evName)
{
    if (!evName.starts_with(bootOptionEvPrefix))
    {
        return std::nullopt;
    }
    // The EV name is CQSBOOT#### (4 hex digits), but only the low two digits
    // identify the option on D-Bus.
    std::string digits = evName.substr(bootOptionEvPrefix.size());
    if (digits.size() < 4)
    {
        return std::nullopt;
    }
    return digits.substr(2, 2);
}

BiosConfigService::BiosAttribute BiosConfigService::makeStringAttribute(
    const std::string& value)
{
    return BiosAttribute{
        Manager::AttributeType::String,
        true,
        value,
        "HPE UEFI boot option",
        "Boot/BootOrder",
        value,
        value,
        {},
    };
}

BiosConfigService::BaseBiosTable BiosConfigService::buildTable() const
{
    BaseBiosTable table;
    for (const auto& entry : evStorage.entries())
    {
        auto id = bootOptionId(entry.name);
        if (!id)
        {
            continue;
        }

        auto name = parseBootOptionName(entry.data);
        if (!name)
        {
            lg2::warning("BIOS config: cannot parse boot option {EV}", "EV",
                         entry.name);
            continue;
        }

        lg2::debug("BIOS config: Boot{ID} = '{NAME}' ({BYTES} bytes)", "ID",
                   *id, "NAME", *name, "BYTES", entry.data.size());
        table.emplace("Boot" + *id, makeStringAttribute(*name));
    }
    return table;
}

sdbusplus::async::task<bool> BiosConfigService::publish()
{
    auto table = buildTable();
    lg2::debug("BIOS config: publishing {COUNT} boot options from {EVS} EVs",
               "COUNT", table.size(), "EVS", evStorage.count());

    auto service = co_await dbus::findService(ctx, Manager::instance_path,
                                              Manager::interface);
    if (!service)
    {
        lg2::warning("BIOS config: no BIOS configuration manager on D-Bus");
        co_return false;
    }

    const auto count = table.size();
    try
    {
        co_await ManagerClient(ctx)
            .service(*service)
            .path(Manager::instance_path)
            .base_bios_table(std::move(table));
    }
    catch (const std::exception& e)
    {
        lg2::error("BIOS config: failed to set BaseBIOSTable: {ERR}", "ERR",
                   e.what());
        co_return false;
    }

    lg2::info("BIOS config: published {COUNT} boot option(s)", "COUNT", count);
    co_return true;
}

} // namespace chif
