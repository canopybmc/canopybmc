#!/usr/bin/env sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
kexec=$here/kexec
cmdline="init=@init@ @kernelParams@"
copy_network=1
serial=

usage() {
  cat <<EOF
Usage: $0 [--no-network] [--serial-console TTY]

Boots the CanopyBMC test image installer with kexec. The running system
stops without a clean shutdown of its services if it does not use systemd.

  --no-network          do not pass this system's network settings to the
                        installer, which then uses DHCP and IPv6
                        autoconfiguration only
  --serial-console TTY  serial port for the installer's console, for example
                        ttyS1. Default: the serial console of this system,
                        or ttyS0
EOF
}

while [ $# -gt 0 ]; do
  case "$1" in
    --no-network) copy_network= ;;
    --serial-console)
      [ $# -gt 1 ] || { usage >&2; exit 2; }
      serial=${2#/dev/}
      shift
      ;;
    -h|--help) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
  esac
  shift
done

if [ "$(id -u)" -ne 0 ]; then
  echo "run as root" >&2
  exit 1
fi

# The kernel uses only one serial port as console, so take the one this system uses.
if [ -z "$serial" ]; then
  serial=$(awk '$1 ~ /^ttyS[0-9]+$/ { print $1; exit }' /proc/consoles 2>/dev/null || true)
fi
case "$serial" in
  "") serial=ttyS0 ;;
  tty[A-Za-z]*[0-9]) ;;
  *) echo "bad serial console '$serial'" >&2; exit 2 ;;
esac
cmdline="$cmdline console=$serial,115200n8"
echo "Serial console: $serial"

# Each interface with global addresses becomes
#   test_image.net=<MAC>,<address/prefix>...,via:<gateway>...
# The installer matches the MAC, as interface names can differ.
if [ -n "$copy_network" ]; then
  if command -v ip >/dev/null 2>&1; then
    for dev in /sys/class/net/*; do
      name=${dev##*/}
      [ "$name" != lo ] || continue
      mac=$(cat "$dev/address" 2>/dev/null) || continue
      case "$mac" in "" | 00:00:00:00:00:00) continue ;; esac
      addrs=$(ip -o addr show dev "$name" scope global | awk '{ print $4 }')
      [ -n "$addrs" ] || continue
      entry="test_image.net=$mac"
      for addr in $addrs; do
        entry="$entry,$addr"
      done
      gateways=$({
        ip -4 route show default dev "$name"
        ip -6 route show default dev "$name"
      } 2>/dev/null | awk '{ for (i = 1; i < NF; i++) if ($i == "via") print $(i + 1) }')
      for gw in $gateways; do
        entry="$entry,via:$gw"
      done
      cmdline="$cmdline $entry"
    done
  else
    echo "no 'ip' command, the installer uses DHCP only" >&2
  fi

  resolv=/etc/resolv.conf
  if [ -f /run/systemd/resolve/resolv.conf ]; then
    resolv=/run/systemd/resolve/resolv.conf
  fi
  dns=$(awk '$1 == "nameserver" && $2 !~ /^(127\.|::1$)/ { printf "%s%s", sep, $2; sep = "," }' "$resolv" 2>/dev/null || true)
  if [ -n "$dns" ]; then
    cmdline="$cmdline test_image.dns=$dns"
  fi
fi

if [ "${#cmdline}" -ge 2048 ]; then
  echo "The network settings do not fit on the kernel command line! use --no-network" >&2
  exit 1
fi

echo "Kernel command line: $cmdline"
if ! "$kexec" --load "$here/bzImage" --initrd="$here/initrd" --command-line="$cmdline"; then
  echo "Loading the installer failed. With Secure Boot, the kernel lockdown blocks kexec." >&2
  exit 1
fi

echo "Booting the installer in 5 seconds. SSH sessions to this machine will drop."
if [ -d /run/systemd/system ] && command -v systemctl >/dev/null 2>&1; then
  nohup sh -c 'sleep 5; systemctl kexec' >/dev/null 2>&1 &
else
  nohup sh -c "sleep 5; sync; '$kexec' -e" >/dev/null 2>&1 &
fi
