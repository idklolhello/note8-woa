// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile with: iasl -tc Dsdt.asl
DefinitionBlock ("", "DSDT", 2, "SAMSNG", "EXYN8895", 1)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0) // A53 cluster 1 core 0 (MPIDR 0x100)
        }
        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 1) // A53 cluster 1 core 1 (MPIDR 0x101)
        }
        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2) // A53 cluster 1 core 2 (MPIDR 0x102)
        }
        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3) // A53 cluster 1 core 3 (MPIDR 0x103)
        }
        Device (CPU4)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 4) // Mongoose M2 cluster 0 core 0 (MPIDR 0x000)
        }
        Device (CPU5)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 5) // Mongoose M2 cluster 0 core 1 (MPIDR 0x001)
        }
        Device (CPU6)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 6) // Mongoose M2 cluster 0 core 2 (MPIDR 0x002)
        }
        Device (CPU7)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 7) // Mongoose M2 cluster 0 core 3 (MPIDR 0x003)
        }

        // Resources from exynos8895.dtsi; read-only Storport bring-up.
        Device (UFS0)
        {
            Name (_HID, "EXYN8895")
            Name (_UID, Zero)
            Name (_CCA, Zero) // Uncached DMA buffers; no coherency assumption.
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x11120000, 0x00002000)
                Memory32Fixed (ReadWrite, 0x11110000, 0x00008000)
                Memory32Fixed (ReadWrite, 0x11124000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x11130000, 0x00001000)
                // DTS SPI334 plus32 = INTID366.
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 366 }
            })
        }

        // Firmware leaves DWC3 and the PHY in host mode. This describes the
        // xHCI interface; it does not provide a Type-C role-switch driver.
        Device (USB0)
        {
            Name (_HID, "PNP0D10")
            Name (_UID, Zero)
            Name (_CCA, Zero) // Non-coherent DMA, as in the UEFI host driver.
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x10C00000, 0x00010000)
                // DTS SPI 337 + the 32 SGIs/PPIs = GIC INTID 369.
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                {
                    369
                }
            })
        }

        // MAX77865 battery gauge and charger status on HSI2C_32.
        Device (BAT0)
        {
            Name (_HID, "EXYN88B0")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x10970000, 0x00001000)
            })
        }

        // Samsung Y761 (sec_ts) touchscreen on HSI2C_23 (USI9_0) and GPA1[0] EINT.
        Device (TCH0)
        {
            Name (_HID, "EXYN8896")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x108E0000, 0x00001000) // HSI2C_23
                Memory32Fixed (ReadWrite, 0x10821000, 0x00001000) // SYSREG_PERIC1 (USI9 SW_CONF +0x1C)
                Memory32Fixed (ReadWrite, 0x10980000, 0x00001000) // PINCTRL_PERIC1 (GPE3 +0x120)
                Memory32Fixed (ReadWrite, 0x164B0040, 0x00000010) // PINCTRL_ALIVE GPA1 (CON/DAT/PUD/DRV)
                Memory32Fixed (ReadWrite, 0x164B0704, 0x00000004) // WEINT_GPA1_CON
                Memory32Fixed (ReadWrite, 0x164B0904, 0x00000004) // WEINT_GPA1_MASK
                Memory32Fixed (ReadWrite, 0x164B0A04, 0x00000004) // WEINT_GPA1_PEND
                Memory32Fixed (ReadWrite, 0x15B50000, 0x00001000) // SPEEDY (S2MPS17 PMIC LDO34/35)
                // GPA1[0] wakeup EINT: DTS SPI 8 + 32 = GIC INTID 40.
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                {
                    40
                }
            })
        }

        // Exynos PCIe channel 0 and the BCM4361 endpoint use noncoherent DMA.
        Device (WLN0)
        {
            Name (_HID, "EXYN8897")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x116A0000, 0x00001000) // ELBI
                Memory32Fixed (ReadWrite, 0x116C0000, 0x00001000) // PCS
                Memory32Fixed (ReadWrite, 0x116D0000, 0x00001000) // PHY
                Memory32Fixed (ReadWrite, 0x11700000, 0x00001000) // DBI
                Memory32Fixed (ReadWrite, 0x11BFF000, 0x00001000) // PCI config
                Memory32Fixed (ReadWrite, 0x16480000, 0x00001000) // PMU
                Memory32Fixed (ReadWrite, 0x11420000, 0x00002000) // SYSREG FSYS1
                Memory32Fixed (ReadWrite, 0x11400000, 0x00003000) // CMU FSYS1
                Memory32Fixed (ReadWrite, 0x15A80000, 0x00003000) // CMU TOP
                Memory32Fixed (ReadWrite, 0x11430000, 0x00001000) // GPJ1
                Memory32Fixed (ReadWrite, 0x11B00000, 0x00010000) // BCM4361 BAR0
                Memory32Fixed (ReadWrite, 0x11800000, 0x00300000) // BCM4361 BAR2
            })
        }

        // Mali-G71 MP20 ("G3D"). Order of Memory32Fixed is binding for Mali Probe/WDDM:
        // Mali MMIO must be first (0x13900000), PMU EMBEDDED_G3D page second (0x16484000).
        // AcpiPlatformDxe enables GPEN = 1 only when G3D + ACPM + GPU_ID succeed.
        Device (GPU0)
        {
            Name (_HID, "EXYN8898")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Name (GPEN, Zero)
            Method (_STA, 0, NotSerialized)
            {
                If (LEqual (GPEN, One))
                {
                    Return (0x0F)
                }
                Return (Zero)
            }
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x13900000, 0x00005000) // Mali-G71 MP20 (mali@13900000)
                Memory32Fixed (ReadWrite, 0x16484000, 0x00001000) // PMU EMBEDDED_G3D_STATUS (+0x00E4)
                Memory32Fixed (ReadWrite, 0x12860000, 0x00001000) // DECON_F frame update
                Memory32Fixed (ReadWrite, 0x128B1000, 0x00001000) // DPU DMA G0, including shadow registers
                Memory32Fixed (ReadWrite, 0x12910000, 0x00003000) // SysMMU_DPU1 for G0
                Memory32Fixed (ReadOnly, 0x13800000, 0x00001000) // CMU_G3D PLL frequency readback
                Memory32Fixed (ReadWrite, 0x12870000, 0x00001000) // MIPI DSIM0 (panel sleep/wake)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                {
                    92, // JOB (DT SPI 60 + 32)
                    93, // MMU (DT SPI 61 + 32)
                    91  // GPU (DT SPI 59 + 32)
                }
            })
        }

        // Hardware GPIO keys on PINCTRL_ALIVE: VolumeUp (GPA0[3]), VolumeDown (GPA0[4]),
        // Bixby/Wink (GPA0[6]), and Power (GPA2[4]). Sub-page windows avoid overlapping TCH0's GPA1.
        Device (BTN0)
        {
            Name (_HID, "EXYN889A")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x164B0020, 0x00000010) // PINCTRL_ALIVE GPA0 (CON/DAT/PUD/DRV)
                Memory32Fixed (ReadWrite, 0x164B0060, 0x00000010) // PINCTRL_ALIVE GPA2 (CON/DAT/PUD/DRV)
                Memory32Fixed (ReadWrite, 0x164B0700, 0x00000004) // WEINT_GPA0_CON
                Memory32Fixed (ReadWrite, 0x164B0708, 0x00000004) // WEINT_GPA2_CON
                Memory32Fixed (ReadWrite, 0x164B0900, 0x00000004) // WEINT_GPA0_MASK
                Memory32Fixed (ReadWrite, 0x164B0908, 0x00000004) // WEINT_GPA2_MASK
                Memory32Fixed (ReadWrite, 0x164B0A00, 0x00000004) // WEINT_GPA0_PEND
                Memory32Fixed (ReadWrite, 0x164B0A08, 0x00000004) // WEINT_GPA2_PEND
                // GPA0[3] = VolUp (SPI 3 -> INTID 35), GPA0[4] = VolDown (SPI 4 -> INTID 36),
                // GPA0[6] = Bixby (SPI 6 -> INTID 38).
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)
                {
                    35,
                    36,
                    38
                }
                // GPA2[4] = Power shares wakeup EINT bank (SPI 16 -> INTID 48).
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared)
                {
                    48
                }
            })
        }

        // Samsung W9018 S-Pen digitiser (sec_epen) on HSI2C_10 and GPA2[2] EINT.
        // HSI2C_10 is not USI-muxed, but the USI2 SW_CONF page is still mapped so
        // the driver can confirm the mux state on its own.
        Device (PEN0)
        {
            Name (_HID, "EXYN889B")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x10490000, 0x00001000) // HSI2C_10
                Memory32Fixed (ReadWrite, 0x10421000, 0x00001000) // SYSREG_PERIC0 (USI2 SW_CONF +0x08)
                Memory32Fixed (ReadWrite, 0x104D0000, 0x00001000) // PINCTRL_PERIC0 (GPD2 +0x40, GPE7 +0xA0)
                Memory32Fixed (ReadWrite, 0x164B0060, 0x00000010) // PINCTRL_ALIVE GPA2 (CON/DAT/PUD/DRV)
                Memory32Fixed (ReadWrite, 0x164B0708, 0x00000004) // WEINT_GPA2_CON
                Memory32Fixed (ReadWrite, 0x164B0908, 0x00000004) // WEINT_GPA2_MASK
                Memory32Fixed (ReadWrite, 0x164B0A08, 0x00000004) // WEINT_GPA2_PEND
                // GPA2[2] wakeup EINT: DTS SPI 18 -> GIC INTID 50, active low.
                Interrupt (ResourceConsumer, Level, ActiveLow, Exclusive)
                {
                    50
                }
            })
        }

    }
}
