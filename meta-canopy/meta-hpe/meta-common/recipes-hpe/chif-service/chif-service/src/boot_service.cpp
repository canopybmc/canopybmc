// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#include "boot_service.hpp"

#include "bios_config_service.hpp"
#include "dbus.hpp"
#include "ev_storage.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/Control/Boot/Mode/client.hpp>
#include <xyz/openbmc_project/Control/Boot/Source/client.hpp>
#include <xyz/openbmc_project/Object/Enable/client.hpp>

#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace chif
{

namespace
{
namespace rules = sdbusplus::bus::match::rules;
namespace boot = sdbusplus::client::xyz::openbmc_project::control::boot;
using SourceClient = boot::Source<>;
using ModeClient = boot::Mode<>;
using EnableClient = sdbusplus::client::xyz::openbmc_project::object::Enable<>;

constexpr auto bootPath = "/xyz/openbmc_project/control/host0/boot";
constexpr auto oneTimeBootPath =
    "/xyz/openbmc_project/control/host0/boot/one_time";

/** @brief Delay before the settings are applied.
 *
 *  A Redfish PATCH of the boot override changes up to three properties,
 *  each with its own signal. The delay applies them together.
 */
constexpr std::chrono::milliseconds syncDelay{200};

constexpr std::chrono::seconds lookupRetryDelay{5};
constexpr int maxLookupAttempts = 24;

/** @brief Sets a flag for the lifetime of the guard. */
class [[nodiscard]] FlagGuard
{
  public:
    explicit FlagGuard(bool& flag) : flag(flag)
    {
        flag = true;
    }
    FlagGuard(const FlagGuard&) = delete;
    FlagGuard& operator=(const FlagGuard&) = delete;
    FlagGuard(FlagGuard&&) = delete;
    FlagGuard& operator=(FlagGuard&&) = delete;
    ~FlagGuard()
    {
        flag = false;
    }

  private:
    bool& flag;
};

} // namespace

BootService::BootService(sdbusplus::async::context& ctx, EvStorage& evStorage) :
    ctx(ctx), evStorage(evStorage),
    syncer(ctx, syncDelay, [this] { return sync(); })
{
    // The host deletes CQTBOOTNEXT once it consumes the one-time boot.
    evStorage.addChangeCallback([this](std::string_view name) {
        onEvChanged(name);
    });
}

sdbusplus::async::task<> BootService::run()
{
    // PropertiesChanged of the boot source, mode and one-time Enable
    sdbusplus::async::match changes(
        ctx, rules::type::signal() + rules::path_namespace(bootPath) +
                 rules::member("PropertiesChanged"));

    // The settings may reach the mapper after this service starts. Until
    // then no PropertiesChanged arrives, so look for them a while.
    for (int attempt = 1; attempt < maxLookupAttempts; ++attempt)
    {
        if (co_await settingsService())
        {
            break;
        }
        co_await sdbusplus::async::sleep_for(ctx, lookupRetryDelay);
    }

    co_await sync();
    while (!ctx.stop_requested())
    {
        co_await changes.next();
        syncer.trigger();
    }
}

sdbusplus::async::task<std::optional<std::string>>
    BootService::settingsService()
{
    if (!settingsServiceName)
    {
        settingsServiceName =
            co_await dbus::findService(ctx, bootPath, Source::interface);
    }
    co_return settingsServiceName;
}

sdbusplus::async::task<BootService::Settings> BootService::readSettings(
    const std::string& service)
{
    Settings s;
    try
    {
        s.source = co_await SourceClient(ctx)
                       .service(service)
                       .path(bootPath)
                       .boot_source();
        s.mode = co_await ModeClient(ctx)
                     .service(service)
                     .path(bootPath)
                     .boot_mode();
        s.oneTime = co_await EnableClient(ctx)
                        .service(service)
                        .path(oneTimeBootPath)
                        .enabled();
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to read the boot settings: {ERR}", "ERR", e.what());
        // Forget the service, it may have restarted under another name.
        settingsServiceName.reset();
    }
    co_return s;
}

std::optional<uint16_t> BootService::optionNumber(std::string_view evName)
{
    if (!evName.starts_with(bootOptionEvPrefix))
    {
        return std::nullopt;
    }
    auto digits = evName.substr(bootOptionEvPrefix.size());
    if (digits.size() != 4)
    {
        return std::nullopt;
    }
    uint16_t value = 0;
    const auto* end = digits.data() + digits.size();
    auto [ptr, ec] = std::from_chars(digits.data(), end, value, 16);
    if (ec != std::errc{} || ptr != end)
    {
        return std::nullopt;
    }
    return value;
}

std::vector<std::string_view> BootService::targetKeywords(Sources source,
                                                          Modes mode)
{
    // BIOS setup is requested through Boot.Mode and takes precedence.
    if (mode == Modes::Setup)
    {
        return {"System Utilities", "Setup"};
    }

    switch (source)
    {
        case Sources::Network:
            return {"Network Boot", "PXE"};
        case Sources::HTTP:
            return {"HTTP Boot", "HTTP"};
        case Sources::RemovableMedia:
            return {"USB"};
        case Sources::ExternalMedia:
            return {"Virtual Media", "Virtual CD", "Virtual", "CD/DVD", "CD",
                    "DVD",           "Optical",    "Blu-ray"};
        case Sources::Disk:
            return {"Logical Drive", "Bay", "NVMe", "SATA", "SAS",
                    "SSD",           "HDD", "RAID", "Hard", "Disk"};
        case Sources::Default:
            break;
    }
    return {};
}

std::optional<uint16_t> BootService::matchOption(
    const std::vector<std::pair<uint16_t, std::string>>& options,
    const std::vector<std::string_view>& keywords)
{
    for (auto keyword : keywords)
    {
        for (const auto& [number, name] : options)
        {
            if (name.contains(keyword))
            {
                return number;
            }
        }
    }
    return std::nullopt;
}

std::vector<uint8_t> BootService::reorderBootOrder(
    std::span<const uint8_t> current, uint16_t option)
{
    std::vector<uint16_t> order;
    order.reserve(current.size() / 2);
    for (size_t i = 0; i + 1 < current.size(); i += 2)
    {
        order.push_back(static_cast<uint16_t>(
            current[i] | (static_cast<uint16_t>(current[i + 1]) << 8)));
    }

    std::erase(order, option);
    order.insert(order.begin(), option);

    std::vector<uint8_t> out;
    out.reserve(order.size() * 2);
    for (uint16_t v : order)
    {
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        out.push_back(static_cast<uint8_t>(v >> 8));
    }
    return out;
}

std::vector<uint8_t> BootService::encodeOption(uint16_t option)
{
    return {static_cast<uint8_t>(option & 0xFF),
            static_cast<uint8_t>(option >> 8)};
}

std::optional<uint16_t> BootService::resolveTarget(Sources source,
                                                   Modes mode) const
{
    auto keywords = targetKeywords(source, mode);
    if (keywords.empty())
    {
        return std::nullopt;
    }

    std::vector<std::pair<uint16_t, std::string>> options;
    for (const auto& entry : evStorage.entries())
    {
        auto number = optionNumber(entry.name);
        if (!number)
        {
            continue;
        }
        auto name = BiosConfigService::parseBootOptionName(entry.data);
        if (!name)
        {
            continue;
        }
        options.emplace_back(*number, std::move(*name));
    }

    auto option = matchOption(options, keywords);
    if (!option)
    {
        lg2::warning("Boot override: no boot option matches source {SRC} "
                     "and mode {MODE}",
                     "SRC", Source::convertSourcesToString(source), "MODE",
                     Mode::convertModesToString(mode));
    }
    return option;
}

bool BootService::applyOneTime(uint16_t option)
{
    FlagGuard guard(applyingOverride);
    if (!evStorage.set(bootNextEvName, encodeOption(option)))
    {
        lg2::error("One-time boot: failed to persist {EV}", "EV",
                   bootNextEvName);
        return false;
    }
    lg2::info("One-time boot: option {OPT}", "OPT", lg2::hex, option);
    return true;
}

bool BootService::applyPersistent(uint16_t option)
{
    const auto* entry = evStorage.find(bootOrderEvName);
    if (entry == nullptr || entry->data.size() < 2)
    {
        lg2::error("Persistent boot: {EV} missing; cannot reorder "
                   "(host must boot once to publish it)",
                   "EV", bootOrderEvName);
        return false;
    }

    auto payload = reorderBootOrder(entry->data, option);
    FlagGuard guard(applyingOverride);
    if (!evStorage.set(bootOrderEvName, payload))
    {
        lg2::error("Persistent boot: Failed to persist {EV}", "EV",
                   bootOrderEvName);
        return false;
    }
    lg2::info("Persistent boot: option {OPT} moved to front", "OPT", lg2::hex,
              option);
    return true;
}

void BootService::clearOneTime()
{
    if (evStorage.find(bootNextEvName) == nullptr)
    {
        return;
    }
    FlagGuard guard(applyingOverride);
    if (evStorage.remove(bootNextEvName))
    {
        lg2::info("One-time boot override cleared");
    }
    else
    {
        lg2::error("Failed to clear {EV}", "EV", bootNextEvName);
    }
}

void BootService::onEvChanged(std::string_view name)
{
    if (applyingOverride)
    {
        return; // our own EV write
    }
    if (!name.empty() && name != bootNextEvName)
    {
        return; // unrelated EV
    }
    if (evStorage.find(bootNextEvName) != nullptr)
    {
        return; // not consumed yet
    }
    ctx.spawn(clearConsumedOverride());
}

sdbusplus::async::task<> BootService::clearConsumedOverride()
{
    auto service = co_await settingsService();
    if (!service)
    {
        co_return;
    }
    if (!(co_await readSettings(*service)).oneTime)
    {
        co_return; // no active one-time override to reconcile
    }

    lg2::info("One-time boot consumed by host! Clearing override in settings");
    try
    {
        co_await ModeClient(ctx).service(*service).path(bootPath).boot_mode(
            Modes::Regular);
        co_await SourceClient(ctx).service(*service).path(bootPath).boot_source(
            Sources::Default);
        co_await EnableClient(ctx)
            .service(*service)
            .path(oneTimeBootPath)
            .enabled(false);
    }
    catch (const std::exception& e)
    {
        lg2::error("Failed to clear the boot override: {ERR}", "ERR", e.what());
    }
}

sdbusplus::async::task<> BootService::sync()
{
    auto service = co_await settingsService();
    if (!service)
    {
        lg2::warning("Boot settings not found on D-Bus");
        co_return;
    }
    const auto settings = co_await readSettings(*service);

    lg2::info("Boot settings sync: source {SRC}, mode {MODE}, one-time {ONE}",
              "ONE", settings.oneTime, "SRC",
              Source::convertSourcesToString(settings.source), "MODE",
              Mode::convertModesToString(settings.mode));

    auto option = resolveTarget(settings.source, settings.mode);
    if (!option)
    {
        // Drop any pending one-time selection. The persistent order is
        // left untouched: the original order cannot be reconstructed, and
        // the ROM publishes it again on every boot anyway.
        clearOneTime();
        co_return;
    }

    if (settings.oneTime)
    {
        applyOneTime(*option);
    }
    else
    {
        // A persistent selection supersedes a stale one-time entry.
        clearOneTime();
        applyPersistent(*option);
    }
}

} // namespace chif
