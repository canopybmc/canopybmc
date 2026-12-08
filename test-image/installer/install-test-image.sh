#!/usr/bin/env bash
# iso.nix sets TEST_IMAGE_SOURCE, TEST_IMAGE_URL, TEST_IMAGE_STATE_VERSION,
# TEAM_GITHUB_USERS and HOST_FLAKE before this script.

mnt=/mnt
min_disk_bytes=$((16 * 1024 * 1024 * 1024))

hostname=
disk=
url=$TEST_IMAGE_URL
net=
net_iface=
net_addrs=()
net_gw4=
net_gw6=
net_dns=()
dns_arg=()
github_users=()
ssh_keys=()
assume_yes=
reboot_after=
serial_console=

# Set by ask.
choice=
confirm=
answer=
key=
extra_users=

usage() {
  cat <<EOF
Usage: install-test-image [options]

Installs the CanopyBMC host test image on a local disk. Whatever is not
given as an option is asked for.

  --hostname NAME          host name of the machine
  --disk DEVICE            disk to install on (ALL DATA ON IT IS LOST!!!)
  --dhcp                   DHCPv4 and IPv6 autoconfiguration (router
                           advertisements, DHCPv6) on all interfaces (default)
  --interface IFACE        static configuration on IFACE instead, with:
  --address ADDR/PREFIX      an IPv4 or IPv6 address, may be repeated
  --gateway ADDR             IPv4 and/or IPv6 default gateway, may be given
                             once per family
  --dns ADDR[,ADDR...]       DNS servers, IPv4 or IPv6, may be repeated
  --github-user USER       GitHub user whose SSH keys log in as root, in
                           addition to the team ($TEAM_GITHUB_USERS)
                           may be repeated
  --ssh-key KEY            your own SSH public key for root, may be repeated
  --serial-console TTY     serial port for boot messages, for example ttyS1.
                           Default: the port the guide runs on, or ttyS0
  --url URL                flake the machine updates from
                           (default: $TEST_IMAGE_URL)
  --yes                    ask nothing. needs --hostname and --disk
  --reboot, --no-reboot    what to do after installing
  -h, --help               show this help
EOF
}

die() {
  echo "install-test-image: $*" >&2
  exit 1
}

bold() { printf '\n\033[1m%s\033[0m\n' "$*"; }

ask() {
  local prompt=$2
  local default=${3:-}
  local reply

  [ -n "$default" ] && prompt+=" [$default]"
  read -r -p "$prompt: " reply || die "no answer, giving up"
  printf -v "$1" '%s' "${reply:-$default}"
}

valid_hostname() {
  [[ $1 =~ ^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?$ ]]
}
valid_ipv4() {
  local octet

  [[ $1 =~ ^[0-9]{1,3}(\.[0-9]{1,3}){3}$ ]] || return 1
  for octet in ${1//./ }; do
    [ "$((10#$octet))" -le 255 ] || return 1
  done
}

valid_ipv6() {
  local a=$1
  local part
  local -a parts=()

  [[ $a == *:* && $a =~ ^[0-9A-Fa-f:.]+$ ]] || return 1
  if [[ $a == *.* ]]; then
    valid_ipv4 "${a##*:}" || return 1
    a="${a%:*}:0:0"
  fi

  [[ $a != *::*::* ]] || return 1
  if [[ $a == *::* ]]; then
    local head=${a%%::*}
    local tail=${a#*::}

    [[ $head != :* && $tail != *: ]] || return 1
    [ -z "$head" ] || IFS=: read -r -a parts <<<"$head"

    if [ -n "$tail" ]; then
      local -a tail_parts
      IFS=: read -r -a tail_parts <<<"$tail"
      parts+=("${tail_parts[@]}")
    fi

    [ ${#parts[@]} -le 7 ] || return 1
  else
    [[ $a != :* && $a != *: ]] || return 1
    IFS=: read -r -a parts <<<"$a"
    [ ${#parts[@]} -eq 8 ] || return 1
  fi

  for part in "${parts[@]}"; do
    [[ $part =~ ^[0-9A-Fa-f]{1,4}$ ]] || return 1
  done
}

valid_ip() {
  valid_ipv4 "$1" || valid_ipv6 "$1"
}

valid_cidr() {
  local addr=${1%/*} prefix=${1##*/}
  [[ $1 == */* && $prefix =~ ^[0-9]{1,3}$ ]] || return 1
  if valid_ipv4 "$addr"; then
    [ "$((10#$prefix))" -le 32 ]
  elif valid_ipv6 "$addr"; then
    [ "$((10#$prefix))" -le 128 ]
  else
    return 1
  fi
}

has_family() { # has_family 4|6 ADDR/PREFIX...
  local family=$1 a
  shift
  for a in "$@"; do
    if [ "$family" = 4 ] && valid_ipv4 "${a%/*}"; then return 0; fi
    if [ "$family" = 6 ] && valid_ipv6 "${a%/*}"; then return 0; fi
  done
  return 1
}

split_list() {
  read -r -a "$1" <<<"${2//,/ }"
}

valid_ssh_key() {
  [[ $1 =~ ^(ssh-|ecdsa-|sk-)[^[:space:]]+[[:space:]]+[A-Za-z0-9+/=]+ ]]
}

valid_github_user() {
  [[ $1 =~ ^[A-Za-z0-9](-?[A-Za-z0-9])*$ ]] && [ ${#1} -le 39 ]
}

# Fails only if GitHub says the user does not exist, so an installation
# without internet access still works.
check_github_user() {
  local code

  valid_github_user "$1" || { echo "'$1' is not a GitHub user name"; return 1; }
  code=$(curl -s -o /dev/null -w '%{http_code}' --max-time 15 "https://github.com/$1.keys") || code=000
  case "$code" in
    200) ;;
    404) echo "GitHub has no user '$1'"; return 1 ;;
    *) echo "warning: cannot check GitHub user '$1' (HTTP $code), taking it anyway" ;;
  esac
}

nix_string() {
  local s=$1
  s=${s//\\/\\\\}
  s=${s//\"/\\\"}
  s=${s//\$\{/\\\$\{}
  printf '"%s"' "$s"
}

# The disk the installer itself runs from, which is never a target.
installer_disk() {
  local src
  local parent

  src=$(findmnt -nro SOURCE /iso 2>/dev/null) || return 0
  src=$(readlink -f "$src")
  parent=$(lsblk -ndpo PKNAME "$src" 2>/dev/null || true)

  echo "${parent:-$src}"
}

candidate_disks() {
  local skip
  skip=$(installer_disk)
  lsblk -dnpo NAME,TYPE,RO | awk -v skip="$skip" \
    '$2 == "disk" && $3 == "0" && $1 != skip && $1 !~ /^\/dev\/(zram|loop|sr)/ { print $1 }'
}

describe_disk() {
  lsblk -dno SIZE,TRAN,MODEL,SERIAL "$1" | tr -s ' '
}

check_disk() {
  local d=$1

  [ -b "$d" ] || { echo "$d is not a block device"; return 1; }
  [ "$(lsblk -dno TYPE "$d")" = disk ] || { echo "$d is not a whole disk"; return 1; }
  [ "$d" != "$(installer_disk)" ] || { echo "$d holds the installer"; return 1; }
  if [ "$(lsblk -bdno SIZE "$d")" -lt "$min_disk_bytes" ]; then
    echo "$d is smaller than $((min_disk_bytes >> 30)) GiB"
    return 1
  fi
}

while [ $# -gt 0 ]; do
  case "$1" in
    --hostname)
      hostname=${2:?--hostname needs a value}
      shift
      ;;
    --disk)
      disk=${2:?--disk needs a value}
      shift
      ;;
    --dhcp)
      net=dhcp
      ;;
    --interface)
      net=static
      net_iface=${2:?--interface needs a value}
      shift
      ;;
    --address)
      net=static
      net_addrs+=("${2:?--address needs a value}")
      shift
      ;;
    --gateway)
      net=static
      if valid_ipv4 "${2:?--gateway needs a value}"; then
        net_gw4=$2
      else
        net_gw6=$2
      fi
      shift
      ;;
    --dns)
      net=static
      split_list dns_arg "${2:?--dns needs a value}"
      net_dns+=("${dns_arg[@]}")
      shift
      ;;
    --github-user)
      github_users+=("${2:?--github-user needs a value}")
      shift
      ;;
    --ssh-key)
      ssh_keys+=("${2:?--ssh-key needs a value}")
      shift
      ;;
    --serial-console) serial_console=${2:?--serial-console needs a value}; shift ;;
    --url)
      url=${2:?--url needs a value}
      shift
      ;;
    --yes)
      assume_yes=1
      ;;
    --reboot)
      reboot_after=1
      ;;
    --no-reboot)
      reboot_after=0
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      usage >&2
      exit 2
      ;;
  esac
  shift
done

[ "$(id -u)" -eq 0 ] || die "run as root!"
[ -d /sys/firmware/efi ] || die "the installer was not started in UEFI mode!"

if [ -n "$assume_yes" ]; then
  [ -n "$hostname" ] && [ -n "$disk" ] || die "--yes needs --hostname and --disk"
  net=${net:-dhcp}
  reboot_after=${reboot_after:-0}
fi

if [ -z "$assume_yes" ]; then
  bold "CanopyBMC host test image installer"
  cat <<EOF
This installs the test image on a local disk and erases that disk.
Press Ctrl-C at any time before the final confirmation to stop.
You'll get a shell and can start again with "sudo install-test-image"
EOF
fi

# Host name
while :; do
  if [ -z "$hostname" ]; then
    bold "1. Host name"
    echo "Use lowercase letters, digits and '-', for example dl320g11-1."
    ask hostname "Host name"
  fi
  hostname=${hostname,,}
  valid_hostname "$hostname" && break
  echo "'$hostname' is not a valid host name."
  [ -z "$assume_yes" ] || exit 1
  hostname=
done

# Disk
if [ -n "$disk" ]; then
  disk=$(readlink -f "$disk")
  check_disk "$disk" || die "cannot install on $disk"
else
  bold "2. Disk"
  mapfile -t disks < <(candidate_disks)
  [ ${#disks[@]} -gt 0 ] || die "no disk found to install on"
  for i in "${!disks[@]}"; do
    printf '  %d) %-14s %s\n' $((i + 1)) "${disks[$i]}" "$(describe_disk "${disks[$i]}")"
    lsblk -no NAME,FSTYPE,LABEL,SIZE "${disks[$i]}" | tail -n +2 | sed 's/^/        /'
  done
  while :; do
    ask choice "Install on disk number" "$([ ${#disks[@]} -eq 1 ] && echo 1)"
    if [[ $choice =~ ^[0-9]+$ ]] && [ "$choice" -ge 1 ] && [ "$choice" -le ${#disks[@]} ]; then
      disk=${disks[$((choice - 1))]}
      check_disk "$disk" && break
    else
      echo "Pick a number from the list."
    fi
  done
fi

# Network
if [ -z "$net" ]; then
  bold "3. Network"
  ip -br addr show | grep -v '^lo ' | sed 's/^/  /'
  echo "dhcp:   DHCPv4 and IPv6 autoconfiguration (router advertisements, DHCPv6)"
  echo "        on all interfaces"
  echo "static: fixed IPv4 and/or IPv6 addresses on one interface"
  while :; do
    ask net "Network configuration (dhcp/static)" dhcp
    case "$net" in dhcp|static) break ;; esac
  done
  if [ "$net" = static ]; then
    while ask net_iface "Interface"; [ ! -e "/sys/class/net/$net_iface" ]; do
      echo "No interface '$net_iface'."
    done
    echo "Addresses with prefix length, IPv4 and/or IPv6, separated by spaces,"
    echo "for example 10.0.0.10/24 2001:db8::10/64."
    while :; do
      ask answer "Addresses"
      split_list net_addrs "$answer"
      ok=${net_addrs[*]:+1}
      for a in "${net_addrs[@]}"; do valid_cidr "$a" || { echo "'$a' is not ADDRESS/PREFIX"; ok=; }; done
      [ -n "$ok" ] && break
    done
    if has_family 4 "${net_addrs[@]}"; then
      while ask net_gw4 "IPv4 gateway (empty for none)"; [ -n "$net_gw4" ] && ! valid_ipv4 "$net_gw4"; do
        echo "'$net_gw4' is not an IPv4 address."
      done
    fi
    if has_family 6 "${net_addrs[@]}"; then
      while ask net_gw6 "IPv6 gateway, may be link-local like fe80::1 (empty for none)"; [ -n "$net_gw6" ] && ! valid_ipv6 "$net_gw6"; do
        echo "'$net_gw6' is not an IPv6 address."
      done
    fi
    default_dns=$net_gw4
    if [ -n "$net_gw6" ] && [[ ${net_gw6,,} != fe80:* ]]; then
      default_dns="${default_dns:+$default_dns }$net_gw6"
    fi
    while :; do
      ask answer "DNS servers, IPv4 and/or IPv6, separated by spaces (empty for none)" "$default_dns"
      split_list net_dns "$answer"
      ok=1
      for d in "${net_dns[@]}"; do valid_ip "$d" || { echo "'$d' is not an IP address"; ok=; }; done
      [ -n "$ok" ] && break
    done
  fi
fi
if [ "$net" = static ]; then
  [ -n "$net_iface" ] || die "a static configuration needs --interface"
  [[ $net_iface =~ ^[A-Za-z0-9._-]+$ ]] || die "bad interface name '$net_iface'"
  [ ${#net_addrs[@]} -gt 0 ] || die "a static configuration needs at least one --address"
  for a in "${net_addrs[@]}"; do valid_cidr "$a" || die "bad address '$a', expected ADDRESS/PREFIX"; done
  [ -z "$net_gw4" ] || valid_ipv4 "$net_gw4" || die "bad gateway '$net_gw4'"
  [ -z "$net_gw6" ] || valid_ipv6 "$net_gw6" || die "bad gateway '$net_gw6'"
  [ -z "$net_gw4" ] || has_family 4 "${net_addrs[@]}" || die "IPv4 gateway $net_gw4 without an IPv4 address"
  for d in "${net_dns[@]}"; do valid_ip "$d" || die "bad DNS server '$d'"; done
fi

if [ -z "$serial_console" ]; then
  current_tty=$(tty 2>/dev/null || true)
  case "$current_tty" in
    /dev/ttyS* | /dev/ttyAMA*) serial_console=$current_tty ;;
  esac
fi
serial_console=${serial_console#/dev/}
if [ -n "$serial_console" ] && ! [[ $serial_console =~ ^tty[A-Za-z]+[0-9]+$ ]]; then
  die "bad serial console '$serial_console', expected a name like ttyS1"
fi

# SSH access
if [ -z "$assume_yes" ]; then
  bold "4. SSH access for root"
  echo "Root logs in with the SSH keys on GitHub of the team ($TEAM_GITHUB_USERS)"
  echo "and with the FirmwareCI key. The machine fetches GitHub keys daily."
  while [ ${#github_users[@]} -eq 0 ]; do
    ask extra_users "More GitHub users, separated by spaces (empty for none)"
    [ -n "$extra_users" ] || break
    read -r -a github_users <<<"${extra_users//,/ }"
    for user in "${github_users[@]}"; do check_github_user "$user" || github_users=(); done
  done
  echo "Paste your own public keys, one per line. Once done, enter an empty line."
  while ask key "SSH key"; [ -n "$key" ]; do
    if valid_ssh_key "$key"; then ssh_keys+=("$key"); else echo "That does not look like an SSH public key."; fi
  done
fi
for user in "${github_users[@]}"; do
  check_github_user "$user" >/dev/null || die "bad GitHub user '$user'"
done
for key in "${ssh_keys[@]}"; do
  valid_ssh_key "$key" || die "bad SSH key: $key"
done
read -r -a team_users <<<"$TEAM_GITHUB_USERS"

# Confirmation
if [ "$net" = static ]; then
  net_summary="$net_iface ${net_addrs[*]}"
  net_summary+=$'\n'"              gateways: ${net_gw4:-no IPv4}, ${net_gw6:-no IPv6}"
  net_summary+=$'\n'"              DNS: ${net_dns[*]:-none}"
else
  net_summary="DHCPv4 and IPv6 autoconfiguration on all interfaces"
fi
bold "Summary"
cat <<EOF
  Host name:  $hostname
  Disk:       $disk ($(describe_disk "$disk")), ALL DATA IS ERASED
  Serial:     ${serial_console:-ttyS0}
  Network:    $net_summary
  GitHub:     team${github_users[*]:+ and ${github_users[*]}}
  SSH keys:   ${#ssh_keys[@]} of your own
  Updates:    $url
EOF
if [ -z "$assume_yes" ]; then
  ask confirm "Type 'yes' to install"
  [ "$confirm" = yes ] || die "stopped, nothing was changed"
fi

exec 9>/run/install-test-image.lock
flock -n 9 || die "an installation is already running on another console"

set -x

# Partition and format
umount -R "$mnt" 2>/dev/null || true
if [ -n "$(lsblk -no MOUNTPOINTS "$disk" | tr -d '[:space:]')" ]; then
  die "$disk is in use (mounted)"
fi
lsblk -lnpo NAME,TYPE "$disk" | awk '$2 == "part" { print $1 }' | xargs -r wipefs -af
wipefs -af "$disk"
sgdisk --zap-all "$disk"
sgdisk \
  --new=1:1MiB:+1GiB --typecode=1:ef00 --change-name=1:ESP \
  --new=2:0:0 --typecode=2:8304 --change-name=2:nixos \
  "$disk"
partx -u "$disk" || true
udevadm settle

mapfile -t parts < <(lsblk -lnpo NAME,TYPE "$disk" | awk '$2 == "part" { print $1 }')
[ ${#parts[@]} -eq 2 ] || die "expected 2 partitions on $disk, found ${#parts[@]}"
esp=${parts[0]}
root=${parts[1]}

mkfs.vfat -F 32 -n ESP "$esp"
mkfs.ext4 -F -q -L nixos "$root"
udevadm settle

mount "$root" "$mnt"
mkdir -p "$mnt/boot"
mount -o fmask=0077,dmask=0077 "$esp" "$mnt/boot"

# Configuration
nixos-generate-config --root "$mnt"
rm -f "$mnt/etc/nixos/configuration.nix"

{
  echo "# Settings of this machine, written by install-test-image on $(date -u +%F)."
  echo "# Apply changes with test-image-update --no-update"
  echo "{"
  echo "  networking.hostName = $(nix_string "$hostname");"
  if [ -n "$serial_console" ]; then
    echo "  testImage.serialConsole = $(nix_string "$serial_console");"
  fi
  if [ "$net" = static ]; then
    echo
    echo "  networking.useDHCP = false;"
    echo "  networking.interfaces.$(nix_string "$net_iface") = {"
    for family in 4 6; do
      has_family "$family" "${net_addrs[@]}" || continue
      echo "    ipv$family.addresses = ["
      for a in "${net_addrs[@]}"; do
        has_family "$family" "$a" || continue
        echo "      { address = $(nix_string "${a%/*}"); prefixLength = $((10#${a##*/})); }"
      done
      echo "    ];"
    done
    echo "  };"
    if [ -n "$net_gw4" ]; then
      echo "  networking.defaultGateway = { address = $(nix_string "$net_gw4"); interface = $(nix_string "$net_iface"); };"
    fi
    if [ -n "$net_gw6" ]; then
      echo "  networking.defaultGateway6 = { address = $(nix_string "$net_gw6"); interface = $(nix_string "$net_iface"); };"
    fi
    if [ ${#net_dns[@]} -gt 0 ]; then
      printf '  networking.nameservers = ['
      for d in "${net_dns[@]}"; do printf ' %s' "$(nix_string "$d")"; done
      echo " ];"
    fi
  fi
  if [ ${#github_users[@]} -gt 0 ]; then
    echo
    printf '  testImage.ssh.githubUsers = ['
    for user in "${github_users[@]}"; do printf ' %s' "$(nix_string "$user")"; done
    echo " ];"
  fi
  if [ ${#ssh_keys[@]} -gt 0 ]; then
    echo
    echo "  users.users.root.openssh.authorizedKeys.keys = ["
    for key in "${ssh_keys[@]}"; do echo "    $(nix_string "$key")"; done
    echo "  ];"
  fi
  echo
  echo "  system.stateVersion = $(nix_string "$TEST_IMAGE_STATE_VERSION");"
  echo "}"
} >"$mnt/etc/nixos/host.nix"

host_flake=$(<"$HOST_FLAKE")
printf '%s\n' "${host_flake//@url@/$url}" >"$mnt/etc/nixos/flake.nix"

nixos-install \
  --root "$mnt" \
  --no-root-passwd \
  --no-channel-copy \
  --flake "$mnt/etc/nixos#test-image" \
  --override-input test-image "path:$TEST_IMAGE_SOURCE"

github-ssh-keys -d "$mnt/var/lib/github-ssh-keys" "${team_users[@]}" "${github_users[@]}" ||
  echo "Could not fetch all GitHub keys. The machine tries again after it boots." >&2

umount -R "$mnt"
set +x

bold "Installed the test image on $disk as $hostname."
cat <<EOF
Detach the installer medium, or put $disk first in the boot order, then reboot.
Root logs in with the GitHub keys of the team${github_users[*]:+ and ${github_users[*]}},
your own keys, or the team password.

To update the machine later, run test-image-update.
Machine settings are in /etc/nixos/host.nix.
EOF

if [ -z "$reboot_after" ]; then
  ask answer "Reboot now? (y/n)" n
  case "${answer,,}" in y|yes) reboot_after=1 ;; esac
fi
if [ "$reboot_after" = 1 ]; then
  reboot
fi
