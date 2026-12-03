// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "protocol.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace chif
{

// ---------------------------------------------------------------------------
// Health service (service_id 0x10)
//
// Requests have header command 0 and the request type in the first payload
// byte. The reply carries the type in the header command field (without the
// response bit) and echoes it as the first payload byte.
// ---------------------------------------------------------------------------
inline constexpr uint8_t healthTypeQueryStatus = 0x02;
inline constexpr uint8_t healthTypeNvramSecure = 0x11;
inline constexpr uint8_t healthTypeResetStatus = 0x12;
inline constexpr uint8_t healthTypeRomEventStatus = 0x13;
inline constexpr uint8_t healthTypeLedControl = 0x14;
inline constexpr uint8_t healthTypeEncapsulatedIpmi = 0x15;
inline constexpr uint8_t healthTypePlatDefVersion = 0x1C;
inline constexpr uint8_t healthTypePostFlags = 0x1D;

// LED control (type 0x14) request payload:
//   [0] type, [1] version, [2] LED, [3] operation, [4] state, [5] color
// Reply payload: [0] type, [1] version, [2] LED, [3] status
inline constexpr uint8_t healthLedUid = 1;
inline constexpr uint8_t healthLedHealth = 2;
inline constexpr uint8_t healthLedOpGet = 1;
inline constexpr uint8_t healthLedOpSet = 2;
inline constexpr uint8_t healthLedMaxType = 5;

class HealthService : public ServiceHandler
{
  public:
    HandlerResult handle(const Request& req, std::span<uint8_t> reply) override;

    uint8_t serviceId() const noexcept override
    {
        return healthServiceId;
    }

    std::string_view name() const noexcept override
    {
        return "health";
    }
};

} // namespace chif
