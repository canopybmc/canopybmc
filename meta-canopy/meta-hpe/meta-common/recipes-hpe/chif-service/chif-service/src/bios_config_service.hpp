// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "ev_storage.hpp"

#include <sdbusplus/bus.hpp>
#include <xyz/openbmc_project/BIOSConfig/Manager/common.hpp>

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace chif
{

inline constexpr std::string_view bootOptionEvPrefix = "CQSBOOT";

class BiosConfigService
{
  public:
    BiosConfigService(sdbusplus::bus_t& bus, EvStorage& evStorage);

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

    /** @brief Rebuilds the boot-option attributes from the EV store and
     *         merges them into the BaseBIOSTable of the manager.
     */
    void publish();

    static BiosAttribute makeStringAttribute(const std::string& value);

    BaseBiosTable getBaseTable();
    bool setBaseTable(const BaseBiosTable& table);

    sdbusplus::bus_t& bus;
    EvStorage& evStorage;
    /** @brief Attribute keys published last time.
     *
     *  Lets publish() refresh only its own entries without disturbing
     *  attributes owned by other providers.
     */
    std::set<std::string> managedKeys;
};

} // namespace chif
