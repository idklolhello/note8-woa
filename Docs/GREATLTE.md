# greatlte (Galaxy Note8) port — notes and differences

What is changed for the **Galaxy Note8 SM-N950F** (`greatlte`, Exynos 8895)
compared with the original Galaxy S8 (`dreamlte`) target, and the evidence
behind every change.

Every register, GPIO, address and interrupt comes from the phone's own device
tree (`reference/greatlte.dt`, extracted from the stock `BOOT.img`) and from
Samsung's released kernel sources. Nothing is guessed.

## 1. Platform switch

```sh
./build.sh -D PLATFORM_GREATLTE=1
```

`PLATFORM_GREATLTE` lives in `Exynos8895Pkg/Exynos8895Pkg.dsc` and becomes
`EXYNOS_PLATFORM_GREATLTE` for C and ASL code. The default is `0`, so
`dreamlte` keeps building exactly as before.

## 2. Memory and UFS

| Item | Value |
| --- | --- |
| UFS controller | `0x11120000` |
| Logical sector | 4096 bytes |
| Total sectors | 15,616,000 |
| DRAM banks | 3, about 6 GiB |
| Published to Windows | bank 2, 4 GiB at `0x880000000` |

Bank 2 contains a ~350 MiB camera carveout that is not published to Windows.
This is a documented limitation.

The UFS driver (`Drivers/Exynos8895Ufs`) is boot-start and fenced to exact
write ranges; the Windows GPT lives inside them. A foreign layout can produce
`INACCESSIBLE_BOOT_DEVICE`.

## 3. Verified layout on this phone

| Partition | Sectors | FS | Purpose |
| --- | ---: | --- | --- |
| `WIN_DATA` | 1,539,968 – 3,895,167 | FAT32, 4096-byte sectors | Windows loader + WinPE + install.cmd |
| `ESP` | 4,149,888 – 4,215,423 | NTFS | system BCD created by `bcdboot /s` |
| `WIN` | 4,215,424 – 15,615,994 | NTFS | Windows |

`WIN_DATA` doubles as the installer medium: it holds `bootmgfw.efi`, a BCD and
WinPE. `ESP` holds the system BCD. This is the tested greatlte layout; the
layout in the generic `Docs/INSTALL.md` describes an earlier variant.

TWRP nodes here: `BOOT` = `sda7`, `SYSTEM` = `sda15`, `WIN_DATA` = `sda21`,
`ESP` = `sda22`, `WIN` = `sda23`. Node numbers can move — always resolve
`/dev/block/by-name/...`.

## 4. Display

Panel is `s6e3ha6_great`, 1440x2960. UEFI hands Windows a linear framebuffer at
`0xCC000000`, stride 5760. Coordinate scale and orientation are verified on
the real panel.

## 5. ACPI devices (DSDT)

`Exynos8895Pkg/Drivers/AcpiPlatformDxe/Dsdt.asl`:

| `_HID` | Device | Memory windows |
| --- | --- | --- |
| `EXYN8895` | UFS | UFS controller |
| `EXYN8896` | touch | HSI2C + pinctrl |
| `EXYN8897` | Wi-Fi BCM4361 | PCIe ELBI/PCS/PHY/DBI + config + PMU |
| `EXYN8898` | Mali-G71 | Mali MMIO first, then PMU `0x16484000` |
| `EXYN8899` | battery | SPEEDY `0x15B50000` |
| `EXYN889A` | buttons | GPA0/GPA2 + WEINT, INTID 35/36/38 and shared 48 |
| `EXYN889B` | S Pen | HSI2C_10, USI2 SW_CONF, PINCTRL_PERIC0, GPA2/WEINT |

Rules learned the hard way:

- `Memory32Fixed` windows of different devices must not overlap, or PnP
  refuses to start the device.
- All wakeup EINT pins on Exynos 8895 land on one GIC line, `GIC_SPI 16`
  (**INTID 48**). Power (`GPA2[4]`) and the button bank therefore use
  `Interrupt (... Shared) { 48 }`, not individual numbers.
- The Mali windows are ordered: Mali MMIO first, then the PMU page. The driver
  validates this.

## 6. Drivers

### Touch (`Drivers/Exynos8895Touch`)

HSI2C on PERIC1 (`GPE3`), HID minidriver, logical range 0..4095, portrait.
Confirmed working on hardware.

### S Pen (`Drivers/Exynos8895Pen`)

Hardware:

- Wacom W9018 at I2C `0x56` on `hsi2c@10490000` (HSI2C_10);
- boot address `0x09` is only used for firmware download;
- USI2 `SW_CONF` at `0x10421008`, mode `hsi2c0_hsi2c1` = `0x3`;
- SDA/SCL `GPD2[2]/[3]`, function 2, no pulls;
- power enable `GPE7[2]`, active high, 3.3 V;
- `FWE` `GPE7[4]` (high→low pulse before power-on);
- `IRQ` `GPA2[2]`, `PDCT` `GPA2[1]`.

Protocol:

- coordinate packet 14 bytes: `[0]` bit7 ready, bit6 eraser, bit5 side
  button, bit4 tip; `[1..2]` X BE; `[3..4]` Y BE; `[5..6]` pressure BE;
  `[8]` tilt Y; `[9]` tilt X;
- capability query 29 bytes, payload at offset 14, header `0x0F`; max X
  `0x385E` (14,430), Y `0x1B6C` (7,020), pressure `0x0FFF`;
- transform: `lcd_x = raw_y`, `lcd_y = 14430 - raw_x`, then scale to 0..4095.

About the interrupt: there is no dedicated GIC line for `GPA2[2]`; the whole
wakeup-EINT bank is INTID 48. `PEN0` declares `Interrupt { 50 }`, but in
practice the driver runs on an **8 ms timer/watchdog**: it reads packets while
`GPA2[2]` is asserted. The counters show `StatsIrq = 0`, `StatsWdg > 0` and a
growing `StatsPkt`. This is the tested, working mode; a proper shared interrupt
is future work.

Driver diagnostics live in
`HKLM\SYSTEM\CurrentControlSet\Services\Exynos8895Pen`
(`QueryOk`, `FwVer`, `StatsPkt`, `StatsWdg`, `Pdct`, `Gpa2Dat`).

### Buttons (`Drivers/Exynos8895Buttons`) (currently not working)

`GPA0[3]` VolUp, `GPA0[4]` VolDown, `GPA0[6]` Bixby, `GPA2[4]` Power.
INTID 35/36/38 and shared 48.

### Battery (`Drivers/Exynos8895Battery`)

S2MPS17 fuel gauge through SPEEDY `0x15B50000`; charge state and the
notification RGB LED work.

### Wi-Fi (`Drivers/Exynos8895Wifi`) (currently not working)

BCM4361 over PCIe, WiFiCx driver. Firmware (`fw.bin`), NVRAM and CLM are
**embedded into the .sys** at build time from the phone's `/vendor/firmware`.
The blobs are not in the repo; put them in `out/wifi-firmware` before building.

Install quirk: `dism /Add-Driver` only populates the driver store. The ACPI
device can stay at `ConfigFlags = 0x40` (failed install) with no service.
Deleting the stale `Enum\ACPI\EXYN8897` key in the offline `SYSTEM` hive makes
Windows install the package from the store on the next boot. That is what
`Install/install-drivers.ps1` does.

### Mali (`Drivers/Exynos8895MaliWddm`)

WDDM driver plus four UMD libraries (`maliumd_arm64.dll`, `maliumd_x64.dll`,
`maliumd_x86.dll`, forwarder `maliumd_fwd.dll`). Hardware rendering works, but
desktop composition can still trip the GPU.

Before testing: turn transparency off and set
`HKLM\SOFTWARE\Microsoft\Windows\Dwm\OverlayTestMode = 5`.

## 7. Installation and offline WinPE passes

`Install/install-windows.ps1` automates a full install from a Windows 11 ARM64
ISO: it backs up the phone, optionally rebuilds the GPT, builds WinPE with the
UFS driver, puts the media on `WIN_DATA`, flashes `prebuilt/boot-greatlte.img`
to `BOOT` and reboots. See [../Install/README.md](../Install/README.md).

Everything below is the manual mechanism that the script follows.

USB does not work inside Windows, so offline-image changes are made from WinPE,
not from the running OS.

Pass recipe:

1. prepare `install.cmd` on the PC (CRLF!) and put it in the FAT root
   (`WIN_DATA`, `W:` in WinPE);
2. replace `EFI/Microsoft/Boot/BCD` with `BCD.winpe` (RAM-disk WinPE);
3. reboot — UEFI starts WinPE, `startnet` runs `W:\install.cmd`;
4. the script restores the working BCD from `bak-pen` and runs
   `wpeutil reboot` → Windows.

Non-obvious rules:

- offline hives use `ControlSet001`, never `CurrentControlSet`;
- in WinPE `ESP` is `A:`, `WIN` is `Y:`, `WIN_DATA` is `W:` **on the reference
  layout**; after a repartition the letters move, so the install scripts assign
  `Y:` with `diskpart` instead of trusting them;
- `.cmd` files must be CRLF or labels/`goto` break;
- test-signed drivers need `testsigning on` + `nointegritychecks on` in every
  BCD and the certificate in `Root` and `TrustedPublisher` of every offline
  image;
- never use `diskpart remove letter=`.

## 8. Not working

| Feature | Reason |
| --- | --- |
| USB host / OTG | no S2MM005 Type-C role-switch driver and no OTG-boost control in MAX77865 |
| Audio, Bluetooth | no devices in DSDT yet, needs a new driver |
| Stable Mali | UMD is unstable under desktop composition |
| Hardware buttons | driver present, reports not delivered (in progress) |
| Wi-Fi (BCM4361) | driver present, ioctl does not complete (in progress) |
