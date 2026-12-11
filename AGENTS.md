# Sexynos-WOA installation agent

**English** · [Русский](AGENTS.ru.md)

Use this runbook when the user asks you to install or update Sexynos-WOA on their Galaxy S8. For a docs review or repository inspection, stay on the host.

## Sources of truth

- [Installation guide](Docs/INSTALL.md) · [Руководство на русском](Docs/INSTALL.ru.md)
- [Build guide](Docs/BUILD.md) and [driver versions](driver_status.md)
- The live device's GPT, resolved by-name paths, firmware hashes and Windows logs

Target **`dreamlte`, Exynos 8895**. The tested OS is **Windows 11 Pro ARM64 22H2, 22621.1265**. The archived ESP, staged patched winload and embedded fallback report different EFI file versions. Read the [version breakdown](Docs/INSTALL.md) and verify the exact ARM64 files and counter workaround before rebooting.

## Run the installation

1. Determine whether this is a clean installation, a BOOT update, or a driver update. Inventory the supplied artifacts and check the one target with `adb devices -l` and explicit device selection. Confirm the codename, recovery state, disk geometry, GPT labels and extents, and `BOOT`/`RECOVERY` mappings before device writes.
2. Locate or build the packed Android BOOT image and verify its hash, header, device tree and build flags. Check the signed UFS boot-start and Touch packages. For a clean install, locate the user's Windows media and a bootable ARM64 WinPE with compatible UFS support. State the exact missing prerequisite if a clone or host lacks one. Use user-supplied media and trusted test certificates.
3. For clean install, back up both GPT copies, BOOT and user data. Show the exact extents affected and obtain approval before any repartition or format. Use the expanded layout in the guide only when the actual geometry matches. Keep unrelated partitions and TWRP intact. For a BOOT or driver update, use the existing layout.
4. Apply the correct Pro ARM64 image to the verified WIN volume. Service boot-start UFS and Touch offline. Before reboot, verify the selected SYSTEM control set, UFS `Start=0`, effective `ImagePath` and `ACPI\EXYN8895` boot binding. Create or verify the ESP BCD, its target volume, the exact ARM64 loader versions and `testsigning` for the local test drivers. If DISM emits I/O errors, stop writes and verify UFS and NTFS before retrying.
5. Flash only the verified BOOT partition in TWRP. Hash the transferred image and hash a readback of the written prefix. Keep the original BOOT available until the new image starts. Reboot normally, finish OOBE, verify `winver` and confirm that Windows reaches the desktop. Use a read-only check or ask the owner what the screen shows when Windows is beyond ADB reach.
6. Install supported packages individually. Verify USB, touch, Wi-Fi scanning and WPA2, charging, buttons and clean reboot. **Disable Transparency effects before enabling the unstable Mali driver.** If Mali causes a black screen or BSOD, fall back to the basic display path and review the crash logs. Keep Bluetooth and onboard audio out of the install.
7. Verify **Reboot to TWRP** when the owner can safely return to Windows. Report the device identity, Windows/loader/driver versions, image and readback hashes, verified results and any pending checks. A build success, a successful ADB write and a live Windows device check are separate results.

## Recovery operations

- Resolve `/dev/block/by-name/WIN` and `ESP` on each run. Use `mount.ntfs` in TWRP. Before a writable mount, ensure the volume is unmounted and use `fsck.ntfs -d`. After work, `sync`, cleanly unmount and check with `fsck.ntfs -n`. Avoid traversing NTFS junctions through TWRP FUSE.
- Prefer Windows servicing tools for driver packages. If an offline registry edit is necessary, recover dirty hives from their transaction logs before editing, validate the committed hive, verify the readback SHA-256, then remove only that hive's stale `.LOG1` and `.LOG2` before unmounting.
- Do not reuse another device's BOOT, backup GPT, BCD or registry hive. For a failed boot, capture the exact error and relevant logs first. Restore the target's own verified backup when needed.
