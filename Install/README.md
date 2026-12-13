**English** | [Русский](README.ru.md)

# Install helpers

PC-side scripts for the greatlte (Galaxy Note8) port. They talk to the phone
through `adb` while it is booted into **TWRP**. Every script verifies
`ro.product.device == greatlte` and resolves block nodes by name before it
writes anything. Without `-Yes` they only check and print a dry run.

| Script | What it does |
| --- | --- |
| `install-windows.ps1` | Full install from scratch: backups, GPT rebuild, WinPE build from your ISO, media to `WIN_DATA`, UEFI to `BOOT`, reboot into WinPE. |
| `flash-boot.ps1` | Only flashes `boot-greatlte.img` to `BOOT` (backs up `BOOT`/`EFS`/`RECOVERY` once, verifies by read-back). `-Restore -Yes` puts the backup back. |
| `install-drivers.ps1` | Stages the signed driver pack into the offline Windows image through a WinPE pass. |
| `winpe/install-windows.cmd` | WinPE side of the full install: format, `dism /Apply-Image`, `bcdboot`, drivers, certificate, reboot. |
| `winpe/install-drivers.cmd` | WinPE side of the driver pass: `dism /Add-Driver`, Wi-Fi re-enumeration, BCD restore, reboot. |

## What is in `../prebuilt`

The repository ships the build outputs that the installers need, so you do not
have to build EDK2 or the WDK toolchain first:

```
prebuilt/boot-greatlte.img      UEFI firmware image for BOOT (exynos8895 greatlte)
prebuilt/bcd/BCD.winpe          BCD store that boots WinPE from \sources\boot.wim
prebuilt/note8-woa-code.cer     public test certificate (no private key)
prebuilt/drivers/ufs/           boot-start UFS driver + certificate copy
prebuilt/drivers/touch|pen|buttons|battery|wifi/
```

Everything is signed with `note8-woa-code.cer`. The matching private key is
**not** in the repository; binaries are published, the key never is.

The Mali driver is not shipped: its UMD libraries come from Samsung firmware
and are not redistributable. Build it yourself with `Tools/` if you want it.

## Full install from scratch

Requirements: a PC with Windows, `adb`, an elevated PowerShell, and a Windows 11
**ARM64** ISO (x64 media will not boot on this phone).

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso            # dry run
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso -Yes       # install
```

That keeps Android. To wipe Android and rebuild the GPT (this is what the
reference phone has):

```powershell
.\Install\install-windows.ps1 -Iso D:\win11arm64.iso `
    -CreatePartitions -ConfirmErase "ERASE NOTE8" -Yes
```

What the script does, in order:

1. checks `greatlte`, 4096-byte sectors, and the presence of `sgdisk`,
   `mkfs.fat`, `awk`, `dd` in TWRP;
2. backs up `EFS`, `BOOT`, `RECOVERY` and the GPT into `Install\backup`;
3. with `-CreatePartitions`: deletes `SYSTEM`…`USERDATA` and creates
   `WIN_DATA` (FAT32), `ESP` and `WIN`, exactly like the reference phone;
4. mounts the ISO, picks the **arm64 Pro** index, exports it to
   `install.esd` (must stay below 4 GiB for FAT32);
5. copies `boot.wim`, injects the UFS driver, the test certificate and a
   `startnet.cmd` that runs `install.cmd`;
6. copies media + drivers + `install.cmd` to `WIN_DATA`;
7. flashes `prebuilt\boot-greatlte.img` to `BOOT` and verifies the write;
8. reboots. WinPE formats `WIN` as NTFS, applies the image, runs `bcdboot`
   onto `WIN_DATA`, installs all packages, imports the certificate, sets
   `testsigning`/`nointegritychecks`, disables the network OOBE page, sets
   `OverlayTestMode=5` for the Mali driver, then reboots into Windows.

The first boot continues in OOBE; touch and the S Pen work there.

## Driver-only pass

```powershell
.\Install\install-drivers.ps1            # dry run
.\Install\install-drivers.ps1 -Yes       # stage + reboot to WinPE
```

It mounts `WIN_DATA`, saves the working BCD to `bak-pen`, pushes the pack to
`drivers\`, writes `install.cmd` (CRLF) and `part.txt`, swaps in
`prebuilt\bcd\BCD.winpe` and reboots. WinPE restores the Windows BCD first,
installs the packages into the offline image on `Y:`, deletes the stale
`Enum\ACPI\EXYN8897` key (Wi-Fi), and reboots.

## Why WinPE

USB does not work inside Windows on this port (no S2MM005 role-switch driver),
so there is no `adb`/`pnputil` path into a running system. The FAT `WIN_DATA`
partition doubles as the WinPE medium.

Rules that cost time to learn:

- `.cmd` files must be CRLF, or `goto`/labels break;
- offline hives use `ControlSet001`, never `CurrentControlSet`;
- in WinPE `ESP` is `A:`, `WIN` is `Y:`, `WIN_DATA` is `W:` **only on the
  reference layout** — the scripts assign `Y:` themselves instead of trusting
  letters;
- never `diskpart remove letter=`;
- backup and read-back verification happen before any write.

## Restore

`BOOT`, `EFS`, `RECOVERY` and the GPT backup live in `Install\backup`
(ignored by git). `.\Install\flash-boot.ps1 -Restore -Yes` writes `BOOT` back.
A full Android restore also needs the stock firmware in Odin, which this
repository does not and cannot provide.
