# Exynos8895 UFS

**English** · [Русский](README.ru.md) · [Installation guide](../../Docs/INSTALL.md)

The Windows ARM64 Storport miniport binds to `ACPI\EXYN8895`. It boots Windows from the internal UFS on the reference Galaxy S8. It uses the controller state prepared by firmware, so the expected UEFI handoff and GPT matter.

## Build and deployment

```sh
python3 Tools/build_ufs_driver.py --expanded-layout --boot-install
```

Run from the repository root. Use the [SDK/WDK toolchain](../../Docs/BUILD.md). The command emits `out/ufs-driver/boot-package/`. After a rebuild, sign the SYS and generate a matching signed catalog. Stage it into the offline Windows image and verify `Start=0`, the driver path and the boot-critical ACPI binding. The demand-start INF is for diagnostics. `--recovery-on-bsod` is a separate RAM-WinPE configuration and cannot be combined with `--boot-install`.

The expanded build accepts writes only within a single allowed partition range (`WIN_DATA`, `ESP` or `WIN`). The primary and backup GPT areas are excluded from the write range. Driver limits are compiled in, so other GPT layouts need explicit review of the partition bounds. See the [exact reference LBAs](../../Docs/INSTALL.md).

`UfsDiag.exe` can report the controller state, transfer results and failure indicators through the project's diagnostic IOCTL. Use the helper from the matching build. For `INACCESSIBLE_BOOT_DEVICE` check the active control set, the boot-start INF and its binary, GPT and BCD first. For I/O errors during servicing, check the UFS state and NTFS before writing again.

Adapted from ntdevlabs/exynos9810-woa, commit `6e2cacf15f6b99b198ed12ad242da69eb2259bac`. The upstream [license](LICENSE) is retained.
