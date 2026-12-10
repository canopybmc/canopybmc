// SPDX-License-Identifier: Apache-2.0
// Copyright (C) 2026 9elements GmbH
#pragma once

#include <array>
#include <cstdint>

namespace chif
{

// Magic value for v3 config layout
inline constexpr uint32_t netCfgMagic = 0x439cd202;
inline constexpr uint32_t netCfgVersion = 3;
inline constexpr uint32_t netSetIpv4Enabled = 0x80;
inline constexpr uint32_t netSetIpv6Enabled = 0x100;
inline constexpr uint32_t netStatIpAddr = 0x1;
inline constexpr uint32_t netStatGateway = 0x2;
inline constexpr uint32_t netStatDns = 0x4;
inline constexpr uint32_t netDhcpEnabled = 0x1;
inline constexpr uint32_t netDhcpStatIpAddr = 0x1;

struct IodRoute
{
    uint32_t dest;
    uint32_t gate;
    uint32_t mask;
} __attribute__((packed));

struct IodIntf
{
    uint32_t settings;
    uint32_t status;
    uint32_t dhcp_options;
    uint32_t dhcp_status;
    uint32_t ipaddr;
    uint32_t ip_mask;
    uint32_t gateway_ip;
    std::array<uint32_t, 2> wins_ip;
    std::array<uint32_t, 3> dns_ip;
    std::array<uint32_t, 2> ntp_ip;
    std::array<IodRoute, 3> route;
    uint16_t vlan_id;
    uint16_t QoS;
    std::array<char, 63> host_name;
    std::array<char, 193> domain_name;
    std::array<uint8_t, 64> dhcp_params;
    uint8_t dhcp_clientid_len;
    std::array<uint8_t, 16> dhcp_clientid_value;
    std::array<uint8_t, 75> reserved;
    uint32_t kernel;
} __attribute__((packed));

static_assert(sizeof(IodIntf) == 512, "IodIntf must be 512 bytes");

struct IodCfg
{
    uint32_t magic;
    uint32_t version;
    uint32_t checksum;
    uint32_t sequence;
    uint32_t settings;
    uint8_t physel;
    uint8_t sideband_sel;
    uint8_t channel;
    uint8_t package;
    uint8_t hidden_port;
    std::array<uint8_t, 999> reserved;
    std::array<IodIntf, 2> iface;
} __attribute__((packed));

static_assert(sizeof(IodCfg) == 2048, "IodCfg must be 2048 bytes");

struct Pkt8006
{
    uint32_t errorCode;
    IodCfg cfg;
} __attribute__((packed));

struct NicRoute
{
    uint32_t dest;
    uint32_t gate;
} __attribute__((packed));

struct Pkt8063
{
    uint32_t errorCode;
    uint32_t nic_settings;
    uint32_t nic_status;
    uint32_t nic_ipaddr;
    uint32_t nic_ip_mask;
    std::array<uint8_t, 6> nic_mac_addr;
    uint32_t nic_gateway_ip;
    // These are not 4-byte aligned, and std::array would access them through
    // misaligned uint32_t references.
    // NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays)
    uint32_t nic_wins_ip[2];
    uint32_t nic_dns_ip[3];
    // NOLINTEND(cppcoreguidelines-avoid-c-arrays)
    uint32_t dhcp_server_ip_address;
    uint32_t dhcp_options;
    uint32_t dhcp_status;
    uint32_t front_nic_ipaddr;
    uint32_t front_nic_ip_mask;
    uint32_t front_settings;
    std::array<NicRoute, 3> route;
    std::array<char, 50> nic_name;
    std::array<char, 128> nic_domain_name;
} __attribute__((packed));

inline constexpr uint32_t nicSettingsDefault = 0x3;

struct V6Addr
{
    std::array<uint8_t, 16> addr;
    uint8_t prefix;
    uint8_t source;
    uint8_t state;
    uint8_t reserved;
} __attribute__((packed));

static_assert(sizeof(V6Addr) == 20, "V6Addr must be 20 bytes");

struct Pkt8120
{
    uint32_t errorCode;
    uint32_t v6options;
    uint32_t dhcpv6options;
    std::array<V6Addr, 12> address;
    std::array<uint32_t, 5> reserved1;
    std::array<V6Addr, 3> dns;
    V6Addr gateway;
    V6Addr dest1;
    V6Addr gate1;
    V6Addr dest2;
    V6Addr gate2;
    V6Addr dest3;
    V6Addr gate3;
    uint8_t post_disp_cfg;
    std::array<uint8_t, 31> reserved2;
} __attribute__((packed));

static_assert(sizeof(Pkt8120) == 504, "Pkt8120 must be 504 bytes");

// v6options bits (HPE: "1 IPv6 enabled, 2 IPv4 enabled")
inline constexpr uint32_t v6OptIpv6Enabled = 0x1;
inline constexpr uint32_t v6OptIpv4Enabled = 0x2;

inline constexpr uint32_t dhcpv6Stateful = 0x1;
inline constexpr uint32_t dhcpv6Stateless = 0x2;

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

} // namespace chif
