# CanopyBMC host test image

A NixOS image for the hosts of CanopyBMC test machines, built on the
[FirmwareCI base image](https://github.com/BlindspotSoftware/firmwareci-base-image).

## Building the installer

```sh
nix build .#installer
```

The ISO is in `result/iso/`. It contains the test image, so the installation
downloads only a few small packages. Write it to a USB stick or attach it as
BMC virtual media.

### kexec

If you cannot attach the ISO, start the installer from the Linux that runs on
the machine:

```sh
nix build .#kexec
scp result/test-image-kexec.tar root@${machine}:/tmp/
ssh root@${machine} 'cd /tmp && tar xf test-image-kexec.tar && ./test-image-kexec/kexec-boot'
```

`kexec-boot` starts the installer about 5 seconds later, and the SSH session
drops. The bundle contains its own static `kexec`, so the running system does
not need kexec-tools.

`kexec-boot` passes the IP addresses, default gateways and DNS servers of the
running system to the installer on the kernel command line. The installer
applies them to the network interface with the same MAC address and also runs
DHCP and IPv6 autoconfiguration. So you log in over SSH at the same addresses
as before. `--no-network` leaves out the old settings. An address on a VLAN
interface lands on the untagged interface, because both have the same MAC
address.

Unlike the ISO, the bundle does not contain the test image, because the
initrd holds the whole installer in RAM. The installation downloads the test
image, so the machine needs internet access. With Secure Boot enabled, the
kernel lockdown blocks kexec, and you have to use the ISO.

## Installing

Boot the ISO in UEFI mode. The guide starts on the video console and on the
serial consoles, which include SOL. It will guide you through the process.

Without a console, log in over SSH as root and run the guide without questions:

```sh
install-test-image --yes --hostname dl320g11-1 --disk /dev/nvme0n1 \
    [--interface eno1 --address 10.0.0.10/24 --address 2001:db8::10/64 \
     --gateway 10.0.0.1 --gateway fe80::1 --dns 10.0.0.1,2001:db8::53] \
    [--github-user USER] [--ssh-key "ecdsa-sha2-nistp384 ..."] [--reboot]
```

The installer creates a 1 GiB EFI system partition and an ext4 root partition
on the disk. It writes the machine's settings to `/etc/nixos`.

| File                         | Content                                                             |
| ---------------------------- | ------------------------------------------------------------------- |
| `flake.nix`                  | uses this flake and adds the two files below                        |
| `host.nix`                   | host name, network, extra GitHub users and SSH keys, state version  |
| `hardware-configuration.nix` | disks and kernel modules, from `nixos-generate-config`              |

The kernel can use only one serial port as console. It prints its log and
systemd's boot messages on `testImage.serialConsole`, `ttyS0` by default. The
ISO boot menu has an entry for `ttyS0` and one for `ttyS1`. `kexec-boot` uses
the serial console of the running system. If the guide runs on a serial port,
it writes that port to `host.nix`. Pass `--serial-console ttyS1` to either
script to choose the port yourself.

The installer adds no EFI boot entry. The firmware boots the disk's fallback
loader, so detach the installer or put the disk first in the boot order.

## SSH access

Root accepts the SSH keys on GitHub of each user in `testImage.ssh.githubUsers`.
The team list is in `modules/ssh.nix`. To get access, add your GitHub user name
to that list.

The `github-ssh-keys` service fetches `https://github.com/<user>.keys` into
`/var/lib/github-ssh-keys/root`. It runs 10 seconds after boot, once a day,
and after a switch that changes the list of users. A key that you add to or
remove from GitHub takes effect within a day, without a rebuild. If GitHub
cannot be reached, root keeps the keys from the last successful fetch. The
installer also fetches the keys, so SSH works on the first boot.

## Updating

On the machine:

```sh
test-image-update              # pull the newest test image and switch to it
test-image-update --boot       # same, but activate on the next boot
test-image-update --no-update  # apply edits to /etc/nixos/host.nix only
```

`test-image-update` refuses to change the system until the host has been up
for 15 minutes, to prevent short-running CI tests to corrupt the generation.
A machine that has just booted for a test keeps its system.
`--build` runs at any uptime, and `--force` skips the check. To change the
minimum, set `testImage.update.minUptimeMinutes` in `host.nix`.

Updates come from `github:canopybmc/canopybmc?dir=test-image`. To follow a
branch or pin a commit, change the URL in `/etc/nixos/flake.nix`. A new
machine runs the image version from the installer ISO until its first
`test-image-update`. `nixos-version --configuration-revision` shows the
installed revision.

## Changing the image

Edit the modules here and merge them. The machine will get the change with its
next `test-image-update`.
