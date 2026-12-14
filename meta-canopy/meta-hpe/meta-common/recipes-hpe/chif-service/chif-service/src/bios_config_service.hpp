// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "dbus.hpp"
#include "ev_storage.hpp"

#include <sdbusplus/async.hpp>
#include <xyz/openbmc_project/BIOSConfig/Manager/common.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace chif
{

inline constexpr std::string_view bootOptionEvPrefix = "CQSBOOT";

/** @brief Publishes the UEFI boot options of the host as BIOS attributes.
 *
 *  The boot options are the CQSBOOT#### EVs. They become string attributes
 *  in the BaseBIOSTable of the BIOS configuration manager. This service is
 *  the BIOS-side provider of the table and owns all of it.
 */
class BiosConfigService
{
  public:
    BiosConfigService(sdbusplus::async::context& ctx, EvStorage& evStorage);

    /** @brief Publishes the table once the manager is available. */
    sdbusplus::async::task<> run();

    /** @brief Extracts the display name from a CQSBOOT#### EV payload.
     *
     *  @param[in] data - The EV payload.
     *
     *  @return The display name, or std::nullopt if the payload is too short
     *          or holds no printable name.
     */
    static std::optional<std::string> parseBootOptionName(
        std::span<const uint8_t> data);

    /** @brief Returns the two-digit option ID used on D-Bus.
     *
     *  The ID is the low two digits of the CQSBOOT#### suffix, for example
     *  "01".
     *
     *  @param[in] evName - The EV name.
     *
     *  @return The option ID, or std::nullopt if the name is not a
     *          boot-option EV.
     */
    static std::optional<std::string> bootOptionId(const std::string& evName);

  private:
    using Manager =
        sdbusplus::common::xyz::openbmc_project::bios_config::Manager;
    using BaseBiosTable = decltype(Manager::properties_t::base_bios_table);
    using BiosAttribute = BaseBiosTable::mapped_type;

    /** @brief Builds the boot-option attributes from the EV store. */
    BaseBiosTable buildTable() const;

    /** @brief Builds the table and sets it on the manager.
     *
     *  @return false if the manager is not available or the call failed.
     */
    sdbusplus::async::task<bool> publish();
    sdbusplus::async::task<> publishSoon();

    static BiosAttribute makeStringAttribute(const std::string& value);

    sdbusplus::async::context& ctx;
    EvStorage& evStorage;
    dbus::Debouncer publisher;
};

} // namespace chif
