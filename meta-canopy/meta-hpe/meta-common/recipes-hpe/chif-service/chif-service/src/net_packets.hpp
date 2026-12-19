// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include "net_config.hpp"
#include "wire.hpp"

#include <cstdint>

namespace chif::net
{

/** @brief Magic value for the v3 config layout. */
inline constexpr uint32_t cfgMagic = 0x439cd202;
inline constexpr uint32_t cfgVersion = 3;
inline constexpr uint32_t setIpv4Enabled = 0x80;
inline constexpr uint32_t setIpv6Enabled = 0x100;
inline constexpr uint32_t statIpAddr = (1U << 0);
inline constexpr uint32_t statGateway = (1U << 1);
inline constexpr uint32_t statDns = (1U << 2);
inline constexpr uint32_t dhcpEnabled = (1U << 0);
inline constexpr uint32_t dhcpStatIpAddr = (1U << 0);
inline constexpr uint32_t nicSettingsDefault = (1U << 0) | (1U << 1);

/** @name v6options bits
 *  HPE: "1 IPv6 enabled, 2 IPv4 enabled".
 *  @{
 */
inline constexpr uint32_t v6OptIpv6Enabled = (1U << 0);
inline constexpr uint32_t v6OptIpv4Enabled = (1U << 1);
/** @} */

inline constexpr uint32_t dhcpv6Stateful = (1U << 0);
inline constexpr uint32_t dhcpv6Stateless = (1U << 1);

inline constexpr uint8_t v6SrcStatic = 0;
inline constexpr uint8_t v6SrcSlaac = 1;
inline constexpr uint8_t v6SrcDhcpv6 = 2;

inline constexpr uint8_t v6StatePreferred = 0;
inline constexpr uint8_t v6StateNone = 0xff;
inline constexpr uint8_t v6HostPrefix = 128;

inline constexpr uint8_t postDispIpv4 = 0;
inline constexpr uint8_t postDispIpv6 = 1;
inline constexpr uint8_t postDispBoth = 2;
inline constexpr uint8_t postDispHidden = 3;
inline constexpr uint8_t postDispDisabled = 4;

/** @name Payload sizes of the replies, error code included
 *  @{
 */
inline constexpr size_t ipv4ConfigSize = 4 + 2048; ///< pkt_8006
inline constexpr size_t nicConfigSize = 276;       ///< pkt_8063
inline constexpr size_t ipv6ConfigSize = 504;      ///< pkt_8120
/** @} */

/** @brief Encodes the reply to SMIF 0x0006, the v3 interface configuration
 *         (iod_cfg) of the BMC NIC.
 *
 *  IPv4 addresses are encoded as little-endian u32 of their numeric value.
 */
void encodeIpv4Config(const NetworkConfig& net, wire::ByteWriter& w);

/** @brief Encodes the reply to SMIF 0x0063, the legacy NIC configuration. */
void encodeNicConfig(const NetworkConfig& net, wire::ByteWriter& w);

/** @brief Encodes the reply to SMIF 0x0120, the IPv6 configuration. */
void encodeIpv6Config(const NetworkConfig& net, wire::ByteWriter& w);

} // namespace chif::net
