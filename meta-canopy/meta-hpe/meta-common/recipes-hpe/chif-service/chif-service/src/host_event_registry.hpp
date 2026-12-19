// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "host_event.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace chif
{

/** @brief The description of a host event. */
struct HostEventText
{
    std::string message;
    std::string resolution;
};

/** @brief Returns the effective severity of a host event.
 *
 *  Informational, repaired, caution and critical are kept. Other values
 *  become informational. hostSevDefault becomes the default severity of a
 *  known event, and informational for all other events.
 *
 *  @param[in] event - The event as sent by the host.
 *
 *  @return One of the four known severities.
 */
uint8_t hostEventSeverity(const HostEvent& event) noexcept;

/** @brief Describes a host event.
 *
 *  Known events of the system event log get their own message with decoded
 *  data, all others a generic one with the severity and the data as hex.
 *
 *  @param[in] event - The event, with its effective severity.
 *
 *  @return The message and resolution.
 */
HostEventText describeHostEvent(const HostEvent& event);

/** @brief Returns the name of a normalized host severity. */
std::string_view hostSeverityName(uint8_t severity) noexcept;

} // namespace chif
