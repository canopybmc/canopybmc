// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "ev_storage.hpp"

#include <sdbusplus/bus.hpp>
#include <sdbusplus/bus/match.hpp>
#include <sdbusplus/message.hpp>
#include <xyz/openbmc_project/Control/Boot/Mode/common.hpp>
#include <xyz/openbmc_project/Control/Boot/Source/common.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace chif
{
inline constexpr auto bootOrderEvName = "CQHBOOTORDER";
inline constexpr auto bootNextEvName = "CQTBOOTNEXT";

class BootService
{
  public:
    using Source =
        sdbusplus::common::xyz::openbmc_project::control::boot::Source;
    using Sources = Source::Sources;
    using Mode = sdbusplus::common::xyz::openbmc_project::control::boot::Mode;
    using Modes = Mode::Modes;

    BootService(sdbusplus::bus_t& bus, EvStorage& evStorage);

    /** @brief Parses the 16-bit UEFI option number out of a CQSBOOT#### EV
     *         name.
     *
     *  @param[in] evName - The EV name.
     *
     *  @return The option number, or std::nullopt if the name is not a
     *          boot-option EV.
     */
    static std::optional<uint16_t> optionNumber(std::string_view evName);

    /** @brief Returns the display-name keywords to match for a boot target.
     *
     *  The keywords are in priority order. Matching on display names is a
     *  workaround: no common identifier is known that could be used to
     *  filter the boot options.
     *
     *  @param[in] source - The requested boot source.
     *  @param[in] mode - The requested boot mode.
     *
     *  @return The keywords, empty if the target needs no override.
     */
    static std::vector<std::string_view> targetKeywords(Sources source,
                                                        Modes mode);

    /** @brief Finds the boot option whose display name contains a keyword.
     *
     *  Keywords are tried in priority order.
     *
     *  @param[in] options - Pairs of option number and display name.
     *  @param[in] keywords - The keywords in priority order.
     *
     *  @return The option number of the first matching pair, or
     *          std::nullopt if none matches.
     */
    static std::optional<uint16_t> matchOption(
        const std::vector<std::pair<uint16_t, std::string>>& options,
        const std::vector<std::string_view>& keywords);

    /** @brief Moves an option to the front of a CQHBOOTORDER array.
     *
     *  Parses the existing array and moves the option to the front, adding
     *  it if absent.
     *
     *  @param[in] current - The current CQHBOOTORDER payload.
     *  @param[in] option - The option number to move to the front.
     *
     *  @return The new CQHBOOTORDER payload.
     */
    static std::vector<uint8_t> reorderBootOrder(
        std::span<const uint8_t> current, uint16_t option);

    /** @brief Encodes a single option number as a uint16.
     *
     *  Used mainly for CQTBOOTNEXT.
     */
    static std::vector<uint8_t> encodeOption(uint16_t option);

  private:
    void syncEffective();

    /** @brief Resolves the active phosphor boot target to a boot-option
     *         number.
     *
     *  Matches the CQSBOOT#### display names in the EV store.
     *
     *  @param[in] source - The requested boot source.
     *  @param[in] mode - The requested boot mode.
     *
     *  @return The option number, or std::nullopt for no override.
     */
    std::optional<uint16_t> resolveTarget(Sources source, Modes mode);

    bool applyOneTime(uint16_t option);
    bool applyPersistent(uint16_t option);
    void clearOneTime();

    void onEvChanged(std::string_view name);
    void clearOverrideSettings();

    Sources getBootSource(const std::string& path);
    Modes getBootMode(const std::string& path);
    bool getOneTimeEnabled();

    sdbusplus::bus_t& bus;
    EvStorage& evStorage;
    std::vector<sdbusplus::bus::match_t> matches;
    /** @brief Set while BootService itself mutates the EV store, so
     *         onEvChanged() does not misread its own writes as a host-side
     *         consumption.
     */
    bool applyingOverride = false;
};

} // namespace chif
