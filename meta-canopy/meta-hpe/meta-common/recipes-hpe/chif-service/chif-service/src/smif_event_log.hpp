// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "host_event.hpp"

#include <sdbusplus/message/native_types.hpp>
#include <xyz/openbmc_project/Logging/Entry/common.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>

namespace chif
{

/** @brief A host event as sent with SMIF 0x0146 or 0x0148. */
struct QuickEvent
{
    /** @brief The event, with its effective severity. */
    HostEvent event;
    uint16_t matchMask = 0;
    /** @brief The number of the event to change, only for 0x0148. */
    uint32_t number = 0;
};

/** @brief Parses the payload of SMIF 0x0146.
 *
 *  @return The event, or std::nullopt if the payload is truncated or the
 *          data is larger than maxHostEventData.
 */
std::optional<QuickEvent> parseQuickAdd(std::span<const uint8_t> payload);

/** @brief Parses the payload of SMIF 0x0148.
 *
 *  @return The event, or std::nullopt if the payload is truncated or the
 *          data is larger than maxHostEventData.
 */
std::optional<QuickEvent> parseQuickModify(std::span<const uint8_t> payload);

/** @brief Returns the log entry level of a host severity. */
sdbusplus::common::xyz::openbmc_project::logging::Entry::Level hostEventLevel(
    uint8_t severity);

/** @brief Returns the AdditionalData of the log entry of a host event.
 *
 *  @param[in] event - The event, with its effective severity.
 *  @param[in] changed - The number of the event the host changed, if the
 *                       entry records a change.
 */
std::map<std::string, std::string> hostEventAdditionalData(
    const HostEvent& event, std::optional<uint32_t> changed = std::nullopt);

/** @brief Returns the ID of the log entry at an object path.
 *
 *  @param[in] path - For example "/xyz/openbmc_project/logging/entry/42".
 *
 *  @return The ID, or std::nullopt if the path does not end in one.
 */
std::optional<uint32_t> logEntryId(const sdbusplus::object_path& path);

} // namespace chif
