# ASPEED's AST2700 DC-SCM reference card, shared by the A1 and A2 machines.
# Include after the SoC includes.

require conf/machine/include/ast-ssp.inc
require conf/machine/include/ast-tsp.inc
require conf/machine/include/obmc-bsp-common.inc

MACHINEOVERRIDES .= ":dcscm"

FLASH_SIZE = "131072"
FLASH_UBOOT_OFFSET:flash-131072 = "0"
FLASH_UBOOT_ENV_OFFSET:flash-131072 = "4096"
FLASH_KERNEL_OFFSET:flash-131072 = "4224"
FLASH_ROFS_OFFSET:flash-131072 = "16512"
FLASH_RWFS_OFFSET:flash-131072 = "98304"

PREFERRED_PROVIDER_virtual/bootloader = "u-boot-aspeed"
PREFERRED_PROVIDER_u-boot = "u-boot-aspeed"
PREFERRED_PROVIDER_u-boot-fw-utils = "libubootenv"
UBOOT_MACHINE = "evb-ast2700_defconfig"

# aspeed-sdk.inc adds runqemu support, which would build QEMU for every image
IMAGE_CLASSES:remove = "qemuboot"
EXTRA_IMAGEDEPENDS:remove = "qemu-helper-native"

KBUILD_DEFCONFIG = "aspeed_g7_defconfig"

MACHINE_FEATURES += "\
        obmc-phosphor-flash-mgmt \
        obmc-bmc-state-mgmt \
        "

OBMC_HOST_INSTANCES = ""
OBMC_CHASSIS_INSTANCES = ""
VIRTUAL-RUNTIME_obmc-fan-presence = ""
