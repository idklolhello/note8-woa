# Install Windows on Galaxy S8

**English** · [Русский](INSTALL.ru.md) · [README](../README.md)

This guide describes the reference expanded UFS layout and a manual WinPE deployment. Use a bootloader-unlocked **Exynos Galaxy S8 (`dreamlte`)** with working TWRP and ADB. You also need your own Windows 11 Pro ARM64 **22H2 build 22621.1265** image, matching deployment tools, an ARM64 WinPE environment you can boot on the S8, and the [Sexynos-WOA BOOT image and signed drivers](BUILD.md). The repo contains sources. A clean clone requires Windows media, WinPE and the build inputs before it can install.

The archived expanded ESP contains ARM64 `bootmgfw.efi` **10.0.22621.5337**. The staged, patched `winload.efi` reports **10.0.22621.1194** in its PE version resource. The embedded fallback `BOOTAA64.EFI` in the UEFI image is **10.0.22621.1**. These are file versions from the reference artifacts. The installed Windows build was **22621.1265**. The counter workaround depends on the actual loader binary. Other Windows builds and loader combinations are unverified.

## 1. Verify recovery and plan storage

Back up your files, the device's `BOOT` image and both GPT copies to your host before changing anything. The expanded layout removes Android's system, product, vendor and userdata partitions. TWRP must remain bootable from `RECOVERY`.

Run these read-only checks in TWRP:

```sh
adb devices -l
adb shell 'getprop ro.product.device; getprop ro.bootloader; cat /proc/partitions'
adb shell 'readlink -f /dev/block/by-name/BOOT; readlink -f /dev/block/by-name/RECOVERY'
adb shell 'blockdev --getss /dev/block/sda; blockdev --getsize64 /dev/block/sda'
```

On the reference UFS LUN, the logical sector size is **4096 bytes** and there are **15,616,000 sectors**. Verify the model, size, logical sector size and both GPTs using your recovery GPT tool. Its listing must agree with the table below. Fresh stock devices require a deliberate GPT edit before formatting. On any different geometry, stop and adapt the UFS driver's write ranges and partition plan before proceeding.

| GPT label | First LBA | Last LBA | Format | Reference node |
| --- | ---: | ---: | --- | --- |
| `WIN_DATA` | 55168 | 3895167 | NTFS | `sda17` |
| `ESP` | 4149888 | 4215423 | FAT16 | `sda26` |
| `WIN` | 4215424 | 15615994 | NTFS | `sda27` |

With a GPT editor, replace the former SYSTEM, PRODUCT and VENDOR extents with one Microsoft Basic Data entry named `WIN_DATA`. Replace the former USERDATA extent with an EFI System Partition named `ESP` and a Microsoft Basic Data entry named `WIN`. Keep every other entry and its GUID and LBA range, especially `BOOT` and `RECOVERY`. Do not reuse a GPT backup from another phone. For the reference layout, keep GPT entries contiguous and verify both GPT headers, all extents and the resulting by-name mappings after rebooting to TWRP. Resolve `/dev/block/by-name/ESP` and `/dev/block/by-name/WIN` each time. The sample node numbers are historical observations.

If the volumes already contain a working installation, leave their GPT and filesystems intact. For a clean install, format only the three verified Windows volumes above using tools available in recovery. Use FAT16 for the 256 MiB ESP. Format the Windows target as NTFS.

## 2. Apply Windows and stage boot-critical drivers

Boot your ARM64 WinPE servicing environment. It needs a working Galaxy S8 UFS package loaded so it can see the phone's storage. The repo contains the UFS source and build tools. A bootable WinPE medium must be supplied separately. Confirm volumes by label, disk identity and capacity before assigning drive letters.

Below, `W:` is the phone's WIN volume, `S:` its ESP, and `M:` the servicing media. Use `DISM /Get-WimInfo /WimFile:M:\sources\install.wim` to identify the Pro ARM64 image index, substitute it for `N`, and use the actual WIM or ESD path. Place the **signed UFS boot-start package** and Touch package under the example media paths first.

```bat
dism /Apply-Image /ImageFile:M:\sources\install.wim /Index:N /ApplyDir:W:\
dism /Image:W:\ /Add-Driver /Driver:M:\drivers\UFS\Exynos8895Ufs.inf
dism /Image:W:\ /Add-Driver /Driver:M:\drivers\Touch\Exynos8895Touch.inf
dism /Image:W:\ /Get-Drivers /Format:Table
```

Verify the target SYSTEM hive before boot. The selected control set must have `Services\Exynos8895Ufs\Start = 0`, an image path resolving to the staged SYS and a boot-critical binding for `ACPI\EXYN8895`. The installed OS uses the boot-start INF built with `--expanded-layout --boot-install`. The WinPE demand-start package alone is insufficient. A missing binding or wrong write ranges can result in `INACCESSIBLE_BOOT_DEVICE`. [Microsoft DISM driver servicing](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/dism-driver-servicing-command-line-options-s14?view=windows-11)

## 3. Prepare ESP and flash UEFI

```bat
bcdboot W:\Windows /s S: /f UEFI
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum all
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on
```

Verify that the store's Windows entry resolves to the phone's WIN volume and the ARM64 loader, then compare the files actually used by the boot chain with the reference versions above. BCDBoot copies files from the applied Windows image. If its loaders differ, verify that your files and their counter workaround are compatible before flashing. A filename or PE version alone does not establish compatibility. The reference patched file is a local build input and is absent from a clean clone. Check any fallback `EFI\BOOT\BOOTAA64.EFI` that your boot path uses. Test-signing applies to this test installation. Use only trusted local test-signed packages and their matching public certificates. [BCDBoot](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/bcdboot-command-line-options-techref-di?view=windows-11) · [Test signing](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option)

Cleanly shut down servicing, then return to TWRP. Verify `BOOT` by name and compare the image's Android header/device tree with the compatible image or board reference. Check SHA-256 before and after copying the image to TWRP. Flash the packed Android boot image to **BOOT only**, with TWRP's **Install Image → Boot** or an equivalent verified block write. Read back exactly the image byte length and compare SHA-256. Keep TWRP available. Boot normally and select **Windows**.

## 4. Finish setup and verify

1. Complete Windows OOBE and confirm `winver` shows **22621.1265**. Have a USB keyboard available if Touch is not active yet.
2. Import the matching public test certificates for the local packages into **Local Machine → Trusted Root Certification Authorities** and **Trusted Publishers**. Install Wi-Fi, Battery and Buttons from an elevated prompt with `pnputil /add-driver "X:\path\driver.inf" /install`, one package at a time. Install Touch here if it still needs binding.
3. Turn off **Settings → Accessibility → Visual effects → Transparency effects** before installing Mali. Prefer the basic display path while verifying the rest of the system. If Mali causes a black screen or BSOD, disable it in Safe Mode or remove only its package from the offline image, then retest. Disabling blur reduces a known trigger. [Microsoft visual effects settings](https://support.microsoft.com/en-us/accessibility/windows/magnifier/appendix-d-set-up-your-device-for-screen-comfort)
4. Check Device Manager for UFS, touch, xHCI, Wi-Fi, buttons and battery. Test USB input, touch, Wi-Fi scan and WPA2 connection, the charging indicator and a clean restart. Verify `Reboot to TWRP` separately when you can safely return to Windows. Check Mali separately with transparency off.

If USB disappears after reboot, verify the actual screen or ask the owner to return to TWRP. Loss of ADB alone says only that recovery disconnected.
