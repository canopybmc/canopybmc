// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace chif
{

/** @name Logs the host BIOS adds events to
 *  @{
 */
inline constexpr uint8_t hostLogIml = 0x01;      ///< System event log.
inline constexpr uint8_t hostLogMc = 0x02;       ///< Management controller log.
inline constexpr uint8_t hostLogSecurity = 0x04; ///< Security log.
/** @} */

/** @name Event severities, as sent by the host
 *  @{
 */
inline constexpr uint8_t hostSevDefault = 0x0; ///< Use the event's default.
inline constexpr uint8_t hostSevInformational = 0x2;
inline constexpr uint8_t hostSevRepaired = 0x6;
inline constexpr uint8_t hostSevCaution = 0x9;
inline constexpr uint8_t hostSevCritical = 0xF;
/** @} */

/** @brief Largest event data the host may send. */
inline constexpr size_t maxHostEventData = 0x200;

/** @brief An event the host BIOS reports. */
struct HostEvent
{
    uint8_t logType = hostLogIml;
    uint16_t eventClass = 0;
    uint16_t code = 0;
    uint8_t severity = hostSevInformational;
    std::vector<uint8_t> data;
};

} // namespace chif
