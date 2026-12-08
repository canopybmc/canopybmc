#!/usr/bin/env bash

dir=/run/systemd/network
dns_servers=()
n=0

read -r -a options </proc/cmdline

for option in "${options[@]}"; do
  case "$option" in
    test_image.dns=*) IFS=, read -r -a dns_servers <<<"${option#test_image.dns=}" ;;
  esac
done

for option in "${options[@]}"; do
  case "$option" in
    test_image.net=*) ;;
    *) continue ;;
  esac
  IFS=, read -r -a fields <<<"${option#test_image.net=}"
  [ ${#fields[@]} -gt 1 ] || continue
  mac=${fields[0]}
  n=$((n + 1))
  mkdir -p "$dir"
  {
    echo "[Match]"
    echo "MACAddress=$mac"
    echo
    echo "[Network]"
    echo "DHCP=yes"
    echo "IPv6AcceptRA=yes"
    for field in "${fields[@]:1}"; do
      case "$field" in
        via:*) ;;
        *) echo "Address=$field" ;;
      esac
    done
    for server in "${dns_servers[@]}"; do
      echo "DNS=$server"
    done
    for field in "${fields[@]:1}"; do
      case "$field" in
        via:*) printf '\n[Route]\nGateway=%s\nGatewayOnLink=yes\n' "${field#via:}" ;;
      esac
    done
  } >"$dir/10-kexec-$n.network"
  echo "Network settings for $mac: ${fields[*]:1}"
done
