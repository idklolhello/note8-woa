#
#  Platform description for Samsung Exynos 8895 (Galaxy S8 / S8+, dreamlte).
#
#  Chainloaded by Samsung sboot as if it were an arm64 Linux kernel: entered at
#  EL1 with MMU and caches off. Structure follows Platform/Qualcomm/RB3Gen2,
#  which solves the same "UEFI as a bootloader payload on a phone SoC" problem.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#

################################################################################
#
# Defines Section
#
################################################################################
[Defines]
  PLATFORM_NAME           = Exynos8895Pkg
  PLATFORM_GUID           = 42059e31-fa72-443e-b5db-edbfdbcd81f4
  PLATFORM_VERSION        = 0.1
  DSC_SPECIFICATION       = 0x00010005
  OUTPUT_DIRECTORY        = Build/Exynos8895Pkg
  SUPPORTED_ARCHITECTURES = AARCH64
  BUILD_TARGETS           = DEBUG|RELEASE|NOOPT
  SKUID_IDENTIFIER        = DEFAULT
  FLASH_DEFINITION        = Exynos8895Pkg/Exynos8895Pkg.fdf

  DEFINE DEBUG_PRINT_ERROR_LEVEL = 0x8000004F

  #
  # Bring-up switch: keep everything away from the UART.
  #
  # exynos8895.dtsi has serial_0 status = "disabled", so there is no promise
  # sboot leaves UART_DBG clocked, and an MMIO access to an unclocked block on
  # this SoC aborts. The first flash died in exactly that shape - sboot's
  # exception handler caught it at PrePiLib.c:151, which is the DEBUG() call
  # right after BuildModuleHob, on the way into the DXE core.
  #
  # With this TRUE SerialDxe is left out and nothing goes near UART_DBG. Set it
  # to FALSE once the UART is known to be alive.
  #
  # It no longer silences DEBUG(): that output now goes to the persistent RAM
  # log instead of the UART, which costs nothing and is readable over adb. See
  # Library/RamLogSerialPortLib.
  #
  DEFINE SILENT_BRINGUP = TRUE
  DEFINE LOADER_COUNTER_WORKAROUND = 0
  DEFINE LOADER_EXEC_TRACE = 0
  DEFINE RTC_BOOT_TRACE = 0
  DEFINE BOOT_DIAGNOSTICS = 0
  DEFINE EMBED_WINDOWS_BOOT = 1

  #
  # Board target. 0 = dreamlte/dream2lte (Galaxy S8/S8+), 1 = greatlte
  # (Galaxy Note8, SM-N950F/FD/N). All differences are derived from the
  # greatlte device tree in reference/greatlte.dt; pass
  # "-D PLATFORM_GREATLTE=1" to build.sh for the Note8 target.
  #
  DEFINE PLATFORM_GREATLTE = 0

  DEFINE FIRMWARE_PROBE_ONLY = 0
  DEFINE WLAN_PROBE_ONLY = 0
  DEFINE GPU_PROBE_ONLY = 0
  DEFINE GPU_ENABLE = 0
  DEFINE GPU_546MHZ = 0

################################################################################
#
# Library Class section
#
################################################################################

!include MdePkg/MdeLibs.dsc.inc

[LibraryClasses.common]
!if $(TARGET) == RELEASE
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
!else
  DebugLib|MdePkg/Library/BaseDebugLibSerialPort/BaseDebugLibSerialPort.inf
!endif
  DebugPrintErrorLevelLib|MdePkg/Library/BaseDebugPrintErrorLevelLib/BaseDebugPrintErrorLevelLib.inf

  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  SafeIntLib|MdePkg/Library/BaseSafeIntLib/BaseSafeIntLib.inf
  BmpSupportLib|MdeModulePkg/Library/BaseBmpSupportLib/BaseBmpSupportLib.inf
  SynchronizationLib|MdePkg/Library/BaseSynchronizationLib/BaseSynchronizationLib.inf
  PerformanceLib|MdePkg/Library/BasePerformanceLibNull/BasePerformanceLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  PeCoffGetEntryPointLib|MdePkg/Library/BasePeCoffGetEntryPointLib/BasePeCoffGetEntryPointLib.inf
  PeCoffLib|MdePkg/Library/BasePeCoffLib/BasePeCoffLib.inf
  IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
  UefiDecompressLib|MdePkg/Library/BaseUefiDecompressLib/BaseUefiDecompressLib.inf
  CpuLib|MdePkg/Library/BaseCpuLib/BaseCpuLib.inf

  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  HobLib|MdePkg/Library/DxeHobLib/DxeHobLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLibDevicePathProtocol/UefiDevicePathLibDevicePathProtocol.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  DxeServicesTableLib|MdePkg/Library/DxeServicesTableLib/DxeServicesTableLib.inf
  DxeServicesLib|MdePkg/Library/DxeServicesLib/DxeServicesLib.inf
  UefiDriverEntryPoint|MdePkg/Library/UefiDriverEntryPoint/UefiDriverEntryPoint.inf
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  HiiLib|MdeModulePkg/Library/UefiHiiLib/UefiHiiLib.inf
  UefiHiiServicesLib|MdeModulePkg/Library/UefiHiiServicesLib/UefiHiiServicesLib.inf
  SortLib|MdeModulePkg/Library/UefiSortLib/UefiSortLib.inf
  ShellLib|ShellPkg/Library/UefiShellLib/UefiShellLib.inf
  FileHandleLib|MdePkg/Library/UefiFileHandleLib/UefiFileHandleLib.inf
  ImagePropertiesRecordLib|MdeModulePkg/Library/ImagePropertiesRecordLib/ImagePropertiesRecordLib.inf
  UefiRuntimeLib|MdePkg/Library/UefiRuntimeLib/UefiRuntimeLib.inf
  OrderedCollectionLib|MdePkg/Library/BaseOrderedCollectionRedBlackTreeLib/BaseOrderedCollectionRedBlackTreeLib.inf
  FileExplorerLib|MdeModulePkg/Library/FileExplorerLib/FileExplorerLib.inf

  PcdLib|MdePkg/Library/DxePcdLib/DxePcdLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLibOptDxe/BaseMemoryLibOptDxe.inf

  # ARM architectural libraries
  CacheMaintenanceLib|ArmPkg/Library/ArmCacheMaintenanceLib/ArmCacheMaintenanceLib.inf
  # UefiCpuPkg's DxeCpuExceptionHandlerLib is x86-only; AArch64 uses ArmExceptionLib.
  CpuExceptionHandlerLib|ArmPkg/Library/ArmExceptionLib/ArmExceptionLib.inf
  DefaultExceptionHandlerLib|ArmPkg/Library/DefaultExceptionHandlerLib/DefaultExceptionHandlerLib.inf
  ArmSmcLib|MdePkg/Library/ArmSmcLib/ArmSmcLib.inf
  ArmHvcLib|ArmPkg/Library/ArmHvcLib/ArmHvcLib.inf
  ArmMonitorLib|ArmPkg/Library/ArmMonitorLib/ArmMonitorLib.inf
  ArmTransferListLib|ArmPkg/Library/ArmTransferListLib/ArmTransferListLib.inf
  ArmLib|MdePkg/Library/ArmLib/ArmBaseLib.inf
  ArmMmuLib|UefiCpuPkg/Library/ArmMmuLib/ArmMmuBaseLib.inf

  #
  # exynos8895.dtsi marks the arch timer use-physical-timer, and we run at EL1
  # under Samsung's own EL2 hypervisor, so the virtual counter offset is not
  # ours to trust. Use the physical counter.
  #
  # Ours rather than ArmPkg's, because sboot leaves CNTFRQ_EL0 reading zero and
  # EL1 cannot write it - which stopped the firmware dead in SEC. See the
  # library for the whole story.
  #
  ArmGenericTimerCounterLib|Exynos8895Pkg/Library/Exynos8895TimerCounterLib/Exynos8895TimerCounterLib.inf
  TimerLib|ArmPkg/Library/ArmArchTimerLib/ArmArchTimerLib.inf

  PlatformPeiLib|ArmPlatformPkg/PlatformPei/PlatformPeiLib.inf
  MemoryInitPeiLib|ArmPlatformPkg/MemoryInitPei/MemoryInitPeiLib.inf
  ResetSystemLib|ArmPkg/Library/ArmPsciResetSystemLib/ArmPsciResetSystemLib.inf
  ArmPlatformLib|Exynos8895Pkg/Library/Exynos8895Lib/Exynos8895Lib.inf

  #
  # Where DEBUG() goes.
  #
  # Not the UART: that needs a jig with a 619 kOhm ID resistor, which we do not
  # have, and exynos8895.dtsi leaves serial_0 disabled so there is no promise
  # the block is even clocked. Exynos8895SerialPortLib is kept for whoever does
  # have the jig.
  #
  # This one writes into the ramoops region, which survives a reset and comes
  # back as a file under /sys/fs/pstore on the next boot. One reboot into
  # recovery then hands over the entire boot log via adb, instead of the
  # coloured bands on the panel that cost a reboot each.
  #
  SerialPortLib|Exynos8895Pkg/Library/RamLogSerialPortLib/RamLogSerialPortLib.inf

  TimeBaseLib|EmbeddedPkg/Library/TimeBaseLib/TimeBaseLib.inf
  RealTimeClockLib|EmbeddedPkg/Library/VirtualRealTimeClockLib/VirtualRealTimeClockLib.inf

  #
  # USB.
  #
  # Non-coherent, because nothing says the USB master snoops the caches on this
  # SoC. It costs uncached buffers and explicit maintenance; assuming coherence
  # that is not there costs descriptors that are almost right.
  #
  #
  # The bus the MUIC is on, which is the only way to put 5 V on the connector.
  #
  ExynosI2cLib|Exynos8895Pkg/Library/ExynosI2cLib/ExynosI2cLib.inf

  DmaLib|EmbeddedPkg/Library/NonCoherentDmaLib/NonCoherentDmaLib.inf
  NonDiscoverableDeviceRegistrationLib|MdeModulePkg/Library/NonDiscoverableDeviceRegistrationLib/NonDiscoverableDeviceRegistrationLib.inf
  UefiUsbLib|MdePkg/Library/UefiUsbLib/UefiUsbLib.inf

  # Debug support
  PeCoffExtraActionLib|ArmPkg/Library/DebugPeCoffExtraActionLib/DebugPeCoffExtraActionLib.inf
  DebugAgentLib|MdeModulePkg/Library/DebugAgentLibNull/DebugAgentLibNull.inf
  DebugAgentTimerLib|EmbeddedPkg/Library/DebugAgentTimerLibNull/DebugAgentTimerLibNull.inf

  # Secure boot is not in scope for this milestone; stub the lot out so the
  # build does not drag in OpenSSL.
  TpmMeasurementLib|MdeModulePkg/Library/TpmMeasurementLibNull/TpmMeasurementLibNull.inf
  AuthVariableLib|MdeModulePkg/Library/AuthVariableLibNull/AuthVariableLibNull.inf
  PeilessSecMeasureLib|SecurityPkg/Library/PeilessSecMeasureLib/PeilessSecMeasureLibNull.inf
  RngLib|MdeModulePkg/Library/BaseRngLibTimerLib/BaseRngLibTimerLib.inf

  VarCheckLib|MdeModulePkg/Library/VarCheckLib/VarCheckLib.inf
  VariableFlashInfoLib|MdeModulePkg/Library/BaseVariableFlashInfoLib/BaseVariableFlashInfoLib.inf
  VariablePolicyLib|MdeModulePkg/Library/VariablePolicyLib/VariablePolicyLib.inf
  VariablePolicyHelperLib|MdeModulePkg/Library/VariablePolicyHelperLib/VariablePolicyHelperLib.inf

  UefiBootManagerLib|MdeModulePkg/Library/UefiBootManagerLib/UefiBootManagerLib.inf
  ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf

  CapsuleLib|MdeModulePkg/Library/DxeCapsuleLibNull/DxeCapsuleLibNull.inf
  BootLogoLib|MdeModulePkg/Library/BootLogoLib/BootLogoLib.inf
  PlatformBootManagerLib|Exynos8895Pkg/Library/PlatformBootManagerLib/PlatformBootManagerLib.inf
  CustomizedDisplayLib|MdeModulePkg/Library/CustomizedDisplayLib/CustomizedDisplayLib.inf

[LibraryClasses.common.SEC]
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  DebugAgentLib|ArmPkg/Library/DebugAgentSymbolsBaseLib/DebugAgentSymbolsBaseLib.inf
  HobLib|EmbeddedPkg/Library/PrePiHobLib/PrePiHobLib.inf
  PrePiHobListPointerLib|ArmPlatformPkg/Library/PrePiHobListPointerLib/PrePiHobListPointerLib.inf
  MemoryAllocationLib|EmbeddedPkg/Library/PrePiMemoryAllocationLib/PrePiMemoryAllocationLib.inf
  PrePiLib|EmbeddedPkg/Library/PrePiLib/PrePiLib.inf
  ExtractGuidedSectionLib|EmbeddedPkg/Library/PrePiExtractGuidedSectionLib/PrePiExtractGuidedSectionLib.inf
  PerformanceLib|MdePkg/Library/BasePerformanceLibNull/BasePerformanceLibNull.inf

[LibraryClasses.common.DXE_CORE]
  HobLib|MdePkg/Library/DxeCoreHobLib/DxeCoreHobLib.inf
  MemoryAllocationLib|MdeModulePkg/Library/DxeCoreMemoryAllocationLib/DxeCoreMemoryAllocationLib.inf
  DxeCoreEntryPoint|MdePkg/Library/DxeCoreEntryPoint/DxeCoreEntryPoint.inf
  ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
  PerformanceLib|MdeModulePkg/Library/DxeCorePerformanceLib/DxeCorePerformanceLib.inf

[LibraryClasses.common.DXE_DRIVER]
  SecurityManagementLib|MdeModulePkg/Library/DxeSecurityManagementLib/DxeSecurityManagementLib.inf
  PerformanceLib|MdeModulePkg/Library/DxePerformanceLib/DxePerformanceLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  NonDiscoverableDeviceRegistrationLib|MdeModulePkg/Library/NonDiscoverableDeviceRegistrationLib/NonDiscoverableDeviceRegistrationLib.inf

[LibraryClasses.common.UEFI_APPLICATION]
  PerformanceLib|MdeModulePkg/Library/DxePerformanceLib/DxePerformanceLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf

[LibraryClasses.common.UEFI_DRIVER]
  ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
  PerformanceLib|MdeModulePkg/Library/DxePerformanceLib/DxePerformanceLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf

[LibraryClasses.common.DXE_RUNTIME_DRIVER]
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  CapsuleLib|MdeModulePkg/Library/DxeCapsuleLibNull/DxeCapsuleLibNull.inf
  VariablePolicyLib|MdeModulePkg/Library/VariablePolicyLib/VariablePolicyLibRuntimeDxe.inf
!if $(TARGET) != RELEASE
  DebugLib|MdePkg/Library/DxeRuntimeDebugLibSerialPort/DxeRuntimeDebugLibSerialPort.inf
!endif

###################################################################################################
# BuildOptions
###################################################################################################

[BuildOptions.common.EDKII.DXE_RUNTIME_DRIVER]
  GCC:*_*_AARCH64_DLINK_FLAGS = -z common-page-size=0x10000

[BuildOptions]
  GCC:*_*_AARCH64_PP_FLAGS = -DEXYNOS_BOOT_DIAGNOSTICS=$(BOOT_DIAGNOSTICS)
  GCC:*_*_AARCH64_CC_FLAGS = -DEXYNOS_BOOT_DIAGNOSTICS=$(BOOT_DIAGNOSTICS) -DEXYNOS_PLATFORM_GREATLTE=$(PLATFORM_GREATLTE)
  GCC:*_*_AARCH64_CC_FLAGS = -DEXYNOS_PROBE_ONLY=$(FIRMWARE_PROBE_ONLY) -DEXYNOS_RTC_TRACE=$(RTC_BOOT_TRACE) -DEXYNOS_LOADER_EXEC_TRACE=$(LOADER_EXEC_TRACE) -DEXYNOS_LOADER_COUNTER_WORKAROUND=$(LOADER_COUNTER_WORKAROUND)
  GCC:*_*_AARCH64_CC_FLAGS = -DEXYNOS_WLAN_PROBE_ONLY=$(WLAN_PROBE_ONLY) -DEXYNOS_GPU_PROBE_ONLY=$(GPU_PROBE_ONLY) -DEXYNOS_GPU_ENABLE=$(GPU_ENABLE) -DEXYNOS_GPU_546MHZ=$(GPU_546MHZ)
  GCC:RELEASE_*_*_CC_FLAGS = -DMDEPKG_NDEBUG

################################################################################
#
# Pcd Section
#
################################################################################

[PcdsFeatureFlag.common]
  gEfiMdeModulePkgTokenSpaceGuid.PcdHiiOsRuntimeSupport|FALSE
  gEmbeddedTokenSpaceGuid.PcdPrePiProduceMemoryTypeInformationHob|TRUE

[PcdsFixedAtBuild.common]
  gEfiMdePkgTokenSpaceGuid.PcdMaximumUnicodeStringLength|1000000
  gEfiMdePkgTokenSpaceGuid.PcdMaximumAsciiStringLength|1000000
  gEfiMdePkgTokenSpaceGuid.PcdMaximumLinkedListLength|1000000
  gEfiMdePkgTokenSpaceGuid.PcdSpinLockTimeout|10000000
  gEfiMdePkgTokenSpaceGuid.PcdDebugClearMemoryValue|0xAF
  gEfiMdePkgTokenSpaceGuid.PcdPostCodePropertyMask|0
  gEfiMdePkgTokenSpaceGuid.PcdUefiLibMaxPrintBufferSize|320

!if $(TARGET) == RELEASE
  gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x21
!else
  #
  # 0x0f, not the usual 0x2f: asserts print but do not dead-loop.
  #
  # Every boot costs a reboot by hand, so the firmware should report as much as
  # it can before it stops rather than halting on the first complaint. Stopping
  # is what hid the timer bug for as long as it did - the assert fired in SEC
  # and took everything after it with it.
  #
  gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x0f
!endif
  gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|$(DEBUG_PRINT_ERROR_LEVEL)

  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiReservedMemoryType|0
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiRuntimeServicesData|600
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiRuntimeServicesCode|400
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiBootServicesCode|1500
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiBootServicesData|12000
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiLoaderCode|20
  gEmbeddedTokenSpaceGuid.PcdMemoryTypeEfiLoaderData|0

  gEfiMdeModulePkgTokenSpaceGuid.PcdImageProtectionPolicy|0x3
  gEfiMdeModulePkgTokenSpaceGuid.PcdDxeNxMemoryProtectionPolicy|0xC000000000007FD5
  gEfiMdeModulePkgTokenSpaceGuid.PcdSetNxForStack|TRUE

  #
  # Memory layout. DRAM bank 0 from exynos8895-dreamlte_common.dtsi
  # (memory@80000000, 0x3C800000 long). The other two banks are described by
  # the virtual memory map and handed to the OS later; UEFI itself lives
  # entirely in bank 0.
  #
  #
  # The window UEFI runs in. This is not the whole of DRAM on purpose.
  #
  # PeilessSec puts its stack at the top of this window and the UEFI region
  # just below it (see ArmPlatformPkg/PeilessSec/AArch64/ModuleEntryPoint.S).
  # Handing it the full bank 0 from the device tree - 0x80000000+0x3C800000 -
  # put the stack at 0xBC800000, and the first push there took a synchronous
  # external abort: that end of the bank does not answer on the bus.
  #
  # 128 MB starting at the base of DRAM keeps everything low, in the region
  # sboot already loaded and ran the payload from. The stack lands at
  # 0x88000000 and the UEFI region at 0x84000000, both clear of the firmware
  # image (0x80080000..0x80880000) and of where sboot puts the ramdisk
  # (0x89000000) and the device tree (0x8A000000).
  #
  # The other DRAM banks are still described in the virtual memory map and can
  # be handed to an OS later; they are just not where the firmware lives.
  #
  # Fixed rather than dynamic: PeilessSec runs with BasePcdLibNull and can only
  # read PCDs that are resolved at build time.
  #
  #
  # Widening this for Ventoy did not boot at all, so it is back where it was.
  #
  # Two things changed at once in that attempt - the window grew and the volume
  # grew by 37 MB - which is exactly the mistake this file's history is full of.
  # The window is the half being put back: moving the top from 0x86000000 to
  # 0x8C000000 also moves the stack PeilessSec sets up from the top of it, and a
  # stack that lands somewhere the bus does not answer kills SEC before anything
  # can say so.
  #
  # Ventoy fits without it: see the compressed section in the FDF.
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000
  gArmTokenSpaceGuid.PcdSystemMemorySize|0x06000000
  gArmPlatformTokenSpaceGuid.PcdSystemMemoryUefiRegionSize|0x04000000

  #
  # The boot core is A53 cluster 1 core 0 (MPIDR 0x100), not 0x0 - see
  # Exynos8895Lib.c. Getting this wrong makes SEC treat the boot core as a
  # secondary and park it forever.
  #
  gArmTokenSpaceGuid.PcdArmPrimaryCore|0x100
  gArmTokenSpaceGuid.PcdArmPrimaryCoreMask|0xFFFF

  gArmPlatformTokenSpaceGuid.PcdCoreCount|8
  # Only consulted for secondary cores; PeilessSec derives the primary stack
  # from the top of the system memory window above.
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0x82000000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x4000

  gEfiMdeModulePkgTokenSpaceGuid.PcdMaxVariableSize|0x2000

  ## 0-PCANSI, 1-VT100, 2-VT00+, 3-UTF8, 4-TTYTERM
  gEfiMdePkgTokenSpaceGuid.PcdDefaultTerminalType|4
  gEfiMdeModulePkgTokenSpaceGuid.PcdResetOnMemoryTypeInformationChange|FALSE

  gEmbeddedTokenSpaceGuid.PcdPrePiCpuIoSize|36

  #
  # Architected timer: exynos8895.dtsi timer node, PPIs 13/14/11/10 ->
  # INTIDs 29/30/27/26.
  #
  # The frequency (26 MHz per the device tree) is not set here: current edk2
  # dropped PcdArmArchTimerFreqInHz and reads CNTFRQ_EL0 instead. sboot is
  # expected to have programmed that register; if the timer turns out to run
  # at the wrong rate on hardware, CNTFRQ_EL0 is the thing to check first.
  #
  gArmTokenSpaceGuid.PcdArmArchTimerSecIntrNum|29
  gArmTokenSpaceGuid.PcdArmArchTimerIntrNum|30
  gArmTokenSpaceGuid.PcdArmArchTimerVirtIntrNum|27
  gArmTokenSpaceGuid.PcdArmArchTimerHypIntrNum|26

  #
  # Framebuffer sboot leaves scanning out. Not a guess: sboot publishes it on
  # the kernel command line as s3cfb.bootloaderfb=0xcc000000, read off the
  # device running G950FXXUCDVG6. Geometry matches the panel and fb0 stride
  # (1440x2960, 5760 bytes per line).
  #
  # This overrides the value SimpleFbDxe reads from the IDMA registers, which
  # is kept as a fallback for firmware revisions that report something else.
  # Set to 0 to go back to pure detection.
  #
  gExynos8895TokenSpaceGuid.PcdFrameBufferBase|0xCC000000

  #
  # WinPE needs a linear framebuffer after firmware console services stop.
  # The zoomed console reports FrameBufferBase=0; use native geometry for
  # Windows handoff. This does not address the earlier StartImage error,
  # which was resolved independently by the GPT/FAT32 loader disk.
  #
  gExynos8895TokenSpaceGuid.PcdDisplayZoom|1

  #
  # Which application BDS opens as the firmware UI.
  #
  # The default names BootManagerMenuApp, which is not in this image - and a
  # menu that cannot be found is quietly not opened, so PlatformBootManagerLib
  # would set EFI_OS_INDICATIONS_BOOT_TO_FW_UI and nothing whatsoever would
  # happen. This is UiApp's file GUID, 462CAA21-7614-4503-836E-8AB6F4662331:
  # the front page carrying the device manager, the boot manager and the boot
  # maintenance manager. ArmVirtXen points it at the same file.
  #
  gEfiMdeModulePkgTokenSpaceGuid.PcdBootManagerMenuFile|{ 0x21, 0xaa, 0x2c, 0x46, 0x14, 0x76, 0x03, 0x45, 0x83, 0x6e, 0x8a, 0xb6, 0xf4, 0x66, 0x23, 0x31 }

  gEfiMdeModulePkgTokenSpaceGuid.PcdFirmwareVendor|L"Sexynos-WOA"
  gEfiMdeModulePkgTokenSpaceGuid.PcdFirmwareVersionString|L"0.1"

[PcdsPatchableInModule.common]
  #
  # Let the graphics console use the whole panel.
  #
  # The defaults are 80 and 25, which pins the console to that one mode and
  # centres it, leaving most of the screen unused. Zero means "take the largest
  # mode there is" for the active native framebuffer.
  #
  # Patchable rather than fixed because that is how MdeModulePkg.dec declares
  # them.
  #
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutColumn|0
  gEfiMdeModulePkgTokenSpaceGuid.PcdConOutRow|0

[PcdsDynamicDefault.common]
  gEfiMdePkgTokenSpaceGuid.PcdPlatformBootTimeOut|5

  #
  # GIC-400 (GICv2). exynos8895.dtsi interrupt-controller@10200000:
  # reg[0] distributor, reg[1] CPU interface.
  #
  gArmTokenSpaceGuid.PcdGicDistributorBase|0x10201000
  gArmTokenSpaceGuid.PcdGicInterruptInterfaceBase|0x10202000

################################################################################
#
# Components Section
#
################################################################################

[Components.common]
  #
  # SEC - PEI-less: straight from sboot into DXE.
  #
  #
  # The LZMA handler has to be linked into SEC, not just into DxeIpl.
  #
  # The flash description wraps FVMAIN in a GUIDED section with
  # EE4E5898-3914-4259-9D6E-DC7BD79403CF, which is LZMA. With no PEI phase it
  # is SEC that has to extract it, and ExtractGuidedSectionLib only knows the
  # handlers that have registered themselves - so without this the volume never
  # decompresses and the DXE core is never found. That matches the symptom
  # exactly: every SEC marker paints, including the one after the MMU comes up,
  # and nothing from the DXE phase ever does.
  #
  ArmPlatformPkg/PeilessSec/PeilessSec.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
  }

  #
  # DXE core and PCD
  #
  MdeModulePkg/Core/Dxe/DxeMain.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/DxeCrc32GuidedSectionExtractLib/DxeCrc32GuidedSectionExtractLib.inf
      DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  }
  MdeModulePkg/Universal/PCD/Dxe/Pcd.inf {
    <LibraryClasses>
      PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  }

  #
  # Architectural protocols
  #
  ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf
  MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf {
    <PcdsFixedAtBuild>
      gEfiMdeModulePkgTokenSpaceGuid.PcdEmuVariableNvModeEnable|TRUE
  }
  MdeModulePkg/Universal/MonotonicCounterRuntimeDxe/MonotonicCounterRuntimeDxe.inf
  MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf {
    <LibraryClasses>
      ResetSystemLib|Exynos8895Pkg/Library/Exynos8895ResetSystemLib/Exynos8895ResetSystemLib.inf
  }
  Exynos8895Pkg/Drivers/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf

  #
  # ACPI. Windows on AArch64 has no device tree support, so this is the only
  # way to tell it what the machine is.
  #
  MdeModulePkg/Universal/SmbiosDxe/SmbiosDxe.inf
  Exynos8895Pkg/Drivers/SmbiosPlatformDxe/SmbiosPlatformDxe.inf

  MdeModulePkg/Universal/Acpi/AcpiTableDxe/AcpiTableDxe.inf
  Exynos8895Pkg/Drivers/AcpiPlatformDxe/AcpiPlatformDxe.inf

  ArmPkg/Drivers/ArmGicDxe/ArmGicV2Dxe.inf
  ArmPkg/Drivers/TimerDxe/TimerDxe.inf
  MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf

  #
  # Console
  #
  #
  # Unicode Collation 2.
  #
  # Not optional, despite living under Universal/Disk. ShellCommandLib's
  # constructor looks this protocol up for the current PlatformLang and returns
  # EFI_DEVICE_ERROR when it is missing, which makes the Shell assert inside its
  # own constructor list before printing anything:
  #
  #   ASSERT [Shell] AutoGen.c(836): !(Status >= 0x8000000000000000)
  #
  # With the Shell's DebugPropertyMask the assert called CpuBreakpoint, which on
  # AArch64 is "svc #0xdbdb" - so the visible symptom was a synchronous
  # exception with ESR 0x5600DBDB, pointing at the breakpoint rather than at the
  # cause.
  #
  MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf

  MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf
  MdeModulePkg/Universal/Console/TerminalDxe/TerminalDxe.inf
!if $(SILENT_BRINGUP) == FALSE
  MdeModulePkg/Universal/SerialDxe/SerialDxe.inf
!endif

  #
  # Display: GOP over the framebuffer sboot left scanning out
  #
  Exynos8895Pkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf

  #
  # Input: the volume, power and Bixby keys as the console keyboard
  #
  Exynos8895Pkg/Drivers/GpioKeysDxe/GpioKeysDxe.inf

  #
  # USB.
  #
  # The controller is a stock Synopsys DWC3 that sboot leaves clocked and in
  # device mode, so the platform part is only the switch to host; everything
  # above it is edk2's own stack. FAT and the partition driver are here so a
  # stick can actually be booted from rather than just enumerated.
  #
  Exynos8895Pkg/Drivers/Dwc3HostDxe/Dwc3HostDxe.inf
  MdeModulePkg/Bus/Pci/NonDiscoverablePciDeviceDxe/NonDiscoverablePciDeviceDxe.inf
  MdeModulePkg/Bus/Pci/XhciDxe/XhciDxe.inf
  MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf
  MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf
  MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf
  MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf
  FatPkg/EnhancedFatDxe/Fat.inf

  #
  # Embedded Windows boot media and the internal UFS.
  #
  Exynos8895Pkg/Drivers/EmbeddedDiskDxe/EmbeddedDiskDxe.inf
  Exynos8895Pkg/Drivers/UfsDxe/UfsDxe.inf

  #
  # BDS
  #
  MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf {
    <LibraryClasses>
      DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
      PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  }
  MdeModulePkg/Universal/DisplayEngineDxe/DisplayEngineDxe.inf
  MdeModulePkg/Universal/SetupBrowserDxe/SetupBrowserDxe.inf
  MdeModulePkg/Universal/DriverHealthManagerDxe/DriverHealthManagerDxe.inf
  MdeModulePkg/Universal/BdsDxe/BdsDxe.inf
  MdeModulePkg/Logo/LogoDxe.inf
  MdeModulePkg/Application/UiApp/UiApp.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/DeviceManagerUiLib/DeviceManagerUiLib.inf
      NULL|MdeModulePkg/Library/BootManagerUiLib/BootManagerUiLib.inf
      NULL|MdeModulePkg/Library/BootMaintenanceManagerUiLib/BootMaintenanceManagerUiLib.inf
  }

  #
  # UEFI Shell - the goal of this milestone
  #
  ShellPkg/Application/Shell/Shell.inf {
    <LibraryClasses>
      ShellCommandLib|ShellPkg/Library/UefiShellCommandLib/UefiShellCommandLib.inf
      NULL|ShellPkg/Library/UefiShellLevel2CommandsLib/UefiShellLevel2CommandsLib.inf
      NULL|ShellPkg/Library/UefiShellLevel1CommandsLib/UefiShellLevel1CommandsLib.inf
      NULL|ShellPkg/Library/UefiShellLevel3CommandsLib/UefiShellLevel3CommandsLib.inf
      NULL|ShellPkg/Library/UefiShellDriver1CommandsLib/UefiShellDriver1CommandsLib.inf
      NULL|ShellPkg/Library/UefiShellDebug1CommandsLib/UefiShellDebug1CommandsLib.inf
      NULL|ShellPkg/Library/UefiShellInstall1CommandsLib/UefiShellInstall1CommandsLib.inf
      HandleParsingLib|ShellPkg/Library/UefiHandleParsingLib/UefiHandleParsingLib.inf
      PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
      BcfgCommandLib|ShellPkg/Library/UefiShellBcfgCommandLib/UefiShellBcfgCommandLib.inf
      ShellLib|ShellPkg/Library/UefiShellLib/UefiShellLib.inf

    <PcdsFixedAtBuild>
      #
      # The usual 0xFF for the Shell includes ASSERT_BREAKPOINT_ENABLED, and
      # CpuBreakpoint on AArch64 is "svc #0xdbdb". With no debugger attached
      # that is an unhandled exception, so an assert reported itself as a crash
      # at the breakpoint instead of naming its own condition. Match the rest of
      # the platform: print and carry on.
      #
      gEfiMdePkgTokenSpaceGuid.PcdDebugPropertyMask|0x0f
      gEfiShellPkgTokenSpaceGuid.PcdShellLibAutoInitialize|FALSE
      gEfiMdePkgTokenSpaceGuid.PcdUefiLibMaxPrintBufferSize|8000
  }
