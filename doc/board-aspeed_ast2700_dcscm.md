# ASPEED AST2700 DC-SCM

## Supported Boards

- `ast2700-a1-dcscm`: ASPEED's DC-SCM 2.x reference card with AST2700 A1
  silicon and an AST1060 PFR chip.
- `ast2700-dcscm`: ASPEED's DC-SCM reference card with AST2700 A2 silicon
  and an AST1060 PFR chip. ASPEED is upstreaming AST2700 A2 support to
  OpenBMC.

The machines are single-node and hostless. Host and chassis control, host IPMI,
SOL, KVM and fan management are not installed.

> [!WARNING]
> `ast2700-a1-dcscm` is a development target and is not meant for production
> use, since upstream OpenBMC will only support A2. Both machines are built
> with ASPEED's public test keys and without secure boot; see
> [Signing](#signing).

## Build

```bash
source setup ast2700-a1-dcscm # or ast2700-dcscm for A2
bitbake obmc-phosphor-image
```

Images are written to `build/<machine>/tmp/deploy/images/<machine>/`.
`obmc-phosphor-image-<machine>.static.mtd` as a 128 MiB flash image.

## Firmware

The boot firmware, kernel and image assembly come from the vendored ASPEED SDK
layer; see [vendor/README.md](../vendor/README.md). U-Boot is the
`v2026.10-openbmc` branch of `openbmc/u-boot`, with patches and a DC-SCM device
tree carried in `meta-canopy/meta-aspeed/recipes-bsp/u-boot/`.

On A1, the U-Boot region of the flash image holds, in order:

- Caliptra firmware (`caliptra-fw.bin`) at 0, 128 KiB.
- The BootMCU FMC image (Zephyr `mcu-runtime`) at 128 KiB, 896 KiB.
  ASPEED SDK releases before v10.00 used U-Boot SPL here.
- The Caliptra manifest image at 1 MiB, which carries the DDR and DP firmware,
  TF-A, OP-TEE, U-Boot and the SSP/TSP firmware.

Boards with A1 ROM patch v1 require
`CALIPTRA_FW_BINARY = "caliptra-fw-v1p1.bin"`.

On A2, the U-Boot region holds only the Caliptra manifest image, which also
carries the Caliptra firmware (`caliptra-fw.bin`) and the BootMCU firmware.

Boards with rotated vendor LMS keys 16 to 31 require
`CALIPTRA_FW_BINARY = "caliptra-fw-v2.bin"`.

## Boot

The AST1060 holds the BMC in reset and gates its boot flash chip select. The
BMC only boots once the AST1060 runs firmware that releases it.

## Signing

Secure boot and OTP image generation are not included. The SDK only ships
public test keys. Production images need controlled keys and provisioning.
