# Patch Overview

Every patch should contain an "Upstream-Status" tag as described in the
[Yocto doc](https://docs.yoctoproject.org/current/contributor-guide/recipe-style-guide.html#patch-upstream-status).

## Pure fixes to upstream

- 0001 # spi: gxp: fix out-of-bounds access in memory-mapped read
- 0002 # spi: gxp: support addressed reads with dummy cycles
- 0003 # i2c: gxp: fix use of error pointer on syscon lookup failure
- 0093 # i2c: gxp: support SMBus block read (I2C_M_RECV_LEN)
- 0095 # i2c: gxp: clear stray master events and abort on timeout
- 0004 # mtd: spi-nor: macronix: allow MX66L51235F probe without SFDP

## Changes to upstream

- 0005 # dt-bindings: arm: hpe: simplify to generic GXP compatible
- 0006 # ARM: dts: hpe-gxp: convert to standalone device tree

## Additions

- 0007 # ARM: dts: hpe-gxp: expand device tree for boot support
- 0092 # ARM: dts: hpe: gxp: add nvram partitions

### virtual EEPROM

- 0008 # dt-bindings: nvmem: add HPE GXP virtual EEPROM binding
- 0009 # nvmem: add HPE GXP virtual EEPROM driver
- 0010 # ARM: dts: hpe-gxp: add NVMEM virtual EEPROM with MAC address cells

### GXP reset controller
- 0011 # dt-bindings: reset: add HPE GXP reset controller
- 0012 # reset: simple: add HPE GXP support

### UMAC ethernet controller

Pending [upstream](https://lore.kernel.org/all/20261217-umac-v4-0-5b09ed224277@9elements.com/).
- 0013 # dt-bindings: net: ethernet-controller: Add use-ncsi
- 0014 # dt-bindings: net: add HPE GXP UMAC ethernet controller bindings
- 0015 # net: ethernet: add HPE GXP UMAC driver
    - note: it differs from the submitted version by umac_set_rx_mode(). 6.18
      does not have .ndo_set_rx_mode_async, thus umac_set_rx_mode() here has
      a different function signature to match .ndo_set_rx_mode which is how 
      the RX mode has to be set in 6.18.
- 0016 # ARM: dts: hpe-gxp: add UMAC ethernet and MDIO nodes

### GXP SOC

- 0017 # dt-bindings: soc: hpe: add GXP SoC subsystem bindings
- 0018 # soc: hpe: add GXP SoC infrastructure drivers
- 0019 # gpio: add HPE GXP GPIO controller driver

### power, temp, cooling

#### GXP fan control (change/addition)
- 0020 # dt-bindings: hwmon: hpe,gxp-fan-ctrl: use syscon phandles
- 0021 # hwmon: gxp-fan-ctrl: use syscon phandles for XREG and FN2

#### GXP host power controller (new/addition)

- 0022 # dt-bindings: soc: hpe: add GXP host power controller binding
- 0023 # soc: hpe: add GXP host power controller driver
- 0024 # ARM: dts: hpe-gxp: add SoC infrastructure and power control
    - TODO: ? only regarding power controller. so split out LED,…

### Virtual UART

- 0030 # dt-bindings: serial: add HPE GXP Virtual UART binding
- 0031 # serial: 8250: add HPE GXP Virtual UART driver
- 0032 # ARM: dts: hpe-gxp: add Virtual UART node

### CHIF

- 0033 # dt-bindings: soc: hpe: add GXP CHIF binding
- 0034 # soc: hpe: add GXP CHIF driver
- 0035 # ARM: dts: hpe-gxp: add CHIF node

### CPLD host power supply

- 0036 # dt-bindings: regulator: add HPE GXP CPLD host power supply
- 0037 # regulator: gxp-cpld: add HPE GXP CPLD host power supply driver
- 0038 # dt-bindings: regulator: hpe,gxp-host-power-supply: add interrupts

#### HWMON fan control

- 0040 # dt-bindings: hwmon: gxp-fan-ctrl: replace fn2 syscon with fan-supply
- 0041 # hwmon: gxp-fan-ctrl: use fan-supply regulator and fix sysfs semantics
- 0042 # dt-bindings: soc: hpe: gxp-fn2: allow regulator child nodes

#### needs CLPD & fan-supply (not directly related)

- 0043 # ARM: dts: hpe-gxp: add CPLD host power regulator and fan-supply
- 0044 # ARM: dts: hpe-gxp: add PGOOD interrupt to host power regulator
- 0045 # regulator: gxp-cpld: debounce PGOOD IRQ before notifying consumers

### SOC temp

- 0049 # dt-bindings: hwmon: add HPE GXP SoC temperature sensor binding
- 0050 # hwmon: gxp-coretemp: add HPE GXP SoC temperature sensor driver
- 0051 # ARM: dts: hpe-gxp: add coretemp sensor node

### PECI

- 0052 # peci: core: export device lifecycle helpers for controller drivers
- 0053 # peci: request: retry on unrecognized completion codes
- 0054 # dt-bindings: peci: add HPE GXP PECI controller binding
- 0055 # peci: controller: add HPE GXP PECI controller driver
- 0056 # ARM: dts: hpe-gxp: add PECI controller node

- 0059 # peci: core: serialize device creation with per-controller mutex

### Fan speed on BMC reboot/shutdown/kernel panic

- 0063 # dt-bindings: hwmon: gxp-fan-ctrl: add fan-shutdown-percent property
- 0064 # hwmon: gxp-fan-ctrl: restore safe fan speed on shutdown and removal
- 0065 # ARM: dts: hpe-gxp: set fan shutdown speed to 50 percent
- 0066 # hwmon: gxp-fan-ctrl: restore fan speed on kernel panic

### unrelated? undecided

- 0068 # ARM: dts: hpe-gxp: add mmio-mux for i2c bus mux select registers

### GXP PSU

- 0069 # hwmon: add HPE GXP PSU driver
    - TODO: add Signed-off-by by original (HPE) authors

### regulators?

- 0071 # hwmon: sbtsi_temp: add regulator supply and probe deferral support
- 0072 # misc: sbrmi: add regulator supply support
- 0073 # misc: amd-sbi: add SB-RMI revision 0x21 (Turin) protocol support

### I2C passthrough

- 0074 # dt-bindings: soc: hpe: add GXP I2C passthrough binding
- 0075 # soc: hpe: add GXP I2C passthrough driver
- 0076 # ARM: dts: hpe-gxp: add I2C passthrough node

### KCS

- 0077 # dt-bindings: soc: hpe: add GXP KCS Interface binding
    - TODO: proper commit description
- 0078 # soc: hpe: add GXP KCS interface driver
    - TODO: proper commit description
    - TODO: original (HPE) authors: Co-developed-by tag?

### Video capture engine

- 0079 # dt-bindings: media: add HPE GXP Thumbnail Video Capture
- 0080 # media: add GXP thumbnail video capture driver
- 0081 # ARM: dts: hpe-gxp: add node for GXP video thumbnail engine

### UDC (gadget)

- 0082 # dt-bindings: usb: add HPE USB Device Controllers binding
- 0083 # usb: gadget: udc: add HPE GXP USB device controller driver
- 0084 # ARM: dts: hpe-gxp: add USB UDC nodes

### UBM backplane 

- 0089 # misc: ubm: add minimal UBM backplane init driver
