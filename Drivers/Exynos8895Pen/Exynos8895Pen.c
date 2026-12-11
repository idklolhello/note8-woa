//
// Exynos 8895 Samsung W9018 (sec_epen) S-Pen digitizer HID minidriver.
//
// Port of the vendor sec_epen path (drivers/input/wacom) to the Windows HID
// digitizer model. Hardware facts are taken from this phone's own device tree
// (hsi2c@10490000/wacom@56, wacom_ldo_en, pinctrl states) - nothing guessed:
//
//   bus        HSI2C_10 at 0x10490000, USI2 mux at 0x10421008 == 0x3 (hsi2c0_hsi2c1)
//   pins       GPD2[2]=SDA GPD2[3]=SCL (function 2, hsi2c10-bus)
//   power      wacom_3.3v fixed regulator, enable = GPE7[2] active high
//   fwe        GPE7[4] (flash-mode latch, pulsed high->low before power on)
//   irq        GPA2[2], EINTW channel 2, DT SPI 18 -> INTID 50, level low
//   pdct       GPA2[1] (pen in silo)
//   slave      0x56 (boot address 0x09 only used for firmware download)
//   packet     13 bytes: [0] bit7 rdy, bit6 eraser, bit5 barrel, bit4 tip
//              [1..2] X hi/lo  [3..4] Y hi/lo  [5..6] pressure hi/lo
//              [7] height  [8] tilt Y  [9] tilt X  [12] bit7 softkey
//
// DT transform for the LCD: x_invert=1, y_invert=0, xy_switch=1, so portrait
// LCD x = raw_y (0..7020) and y = 14430 - raw_x (0..14430). The UEFI hands
// Windows a 1440x2960 framebuffer (PcdFrameBufferBase 0xCC000000, stride 5760),
// so the scale is exactly 7020/1440 = 14430/2960 = 4.875 = 39/8.
//
#include <ntddk.h>
#include <hidport.h>

#define PEN_POOL_TAG            'nePE'
#define PEN_REPORT_QUEUE_CAP    64U
#define PEN_REPORT_MAX          16U
#define PEN_WATCHDOG_MS         8

//
// HSI2C_10 (BAR 0: 0x10490000). Register map is shared with HSI2C_23.
//
#define HSI2C_CTL               0x000UL
#define HSI2C_FIFO_CTL          0x004UL
#define HSI2C_TRAILIG_CTL       0x008UL
#define HSI2C_INT_ENABLE        0x020UL
#define HSI2C_INT_STATUS        0x024UL
#define HSI2C_FIFO_STATUS       0x030UL
#define HSI2C_TX_DATA           0x034UL
#define HSI2C_RX_DATA           0x038UL
#define HSI2C_CONF              0x040UL
#define HSI2C_AUTO_CONF         0x044UL
#define HSI2C_TIMEOUT           0x048UL
#define HSI2C_TRANS_STATUS      0x050UL
#define HSI2C_TIMING_FS1        0x060UL
#define HSI2C_TIMING_FS2        0x064UL
#define HSI2C_TIMING_FS3        0x068UL
#define HSI2C_TIMING_SLA        0x06CUL
#define HSI2C_ADDR              0x070UL

#define HSI2C_MASTER            (1UL << 3)
#define HSI2C_RXCHON            (1UL << 6)
#define HSI2C_TXCHON            (1UL << 7)
#define HSI2C_SW_RST            (1UL << 31)
#define HSI2C_RXFIFO_EN         (1UL << 0)
#define HSI2C_TXFIFO_EN         (1UL << 1)
#define HSI2C_AUTO_MODE         (1UL << 31)
#define HSI2C_READ_WRITE        (1UL << 16)
#define HSI2C_STOP_AFTER_TRANS  (1UL << 17)
#define HSI2C_MASTER_RUN        (1UL << 31)

#define HSI2C_INT_TRANS_DONE    (1UL << 7)
#define HSI2C_INT_TRANS_ABORT   (1UL << 8)
#define HSI2C_INT_NO_DEV_ACK    (1UL << 9)
#define HSI2C_INT_NO_DEV        (1UL << 10)
#define HSI2C_INT_TIMEOUT       (1UL << 11)
#define HSI2C_INT_ALL           (HSI2C_INT_TRANS_DONE | HSI2C_INT_TRANS_ABORT | \
                                 HSI2C_INT_NO_DEV_ACK | HSI2C_INT_NO_DEV | HSI2C_INT_TIMEOUT)

#define HSI2C_TRANS_NO_ACK      (1UL << 2)
#define HSI2C_TRANS_NO_DEV      (1UL << 3)
#define HSI2C_TRANS_TIMEOUT     (1UL << 4)

#define HSI2C_TRAILING_COUNT    0x0FUL
#define HSI2C_ASSUMED_IPCLK     200000000UL
#define HSI2C_BUS_HZ            400000UL
#define HSI2C_TIMEOUT_US        50000UL
#define HSI2C_POLL_STEP_US      10UL

//
// SYSREG_PERIC0 USI2 SW_CONF (BAR 1: 0x10421000 + 0x08).
// greatlte.dt: usi@10421008 usi_mode = "hsi2c0_hsi2c1" -> 0x3.
//
#define USI2_SW_CONF_OFFSET     0x008UL
#define USI2_SW_CONF_MODE       0x00000003UL

//
// PINCTRL_PERIC0 (BAR 2: 0x104D0000). gpd2 at +0x040, gpe7 at +0x0A0.
//
#define GPD2_CON_OFF            0x040UL
#define GPD2_DAT_OFF            0x044UL
#define GPD2_PUD_OFF            0x048UL
#define GPE7_CON_OFF            0x0A0UL
#define GPE7_DAT_OFF            0x0A4UL
#define GPE7_PUD_OFF            0x0A8UL

#define PIN_FUNC_INPUT          0x0UL
#define PIN_FUNC_OUTPUT         0x1UL
#define PIN_FUNC_HSI2C          0x2UL
#define PIN_FUNC_EINT           0xFUL

#define GPD2_SDA_PIN            2U
#define GPD2_SCL_PIN            3U
#define GPE7_LDO_PIN            2U
#define GPE7_FWE_PIN            4U

//
// PINCTRL_ALIVE GPA2 (BAR 3: 0x164B0060) + WEINT_GPA2.
//
#define GPA2_CON_OFF            0x000UL
#define GPA2_DAT_OFF            0x004UL
#define GPA2_PUD_OFF            0x008UL

#define GPA2_PDCT_PIN           1U
#define GPA2_IRQ_PIN            2U
#define GPA2_IRQ_BIT            (1UL << GPA2_IRQ_PIN)
#define GPA2_PDCT_BIT           (1UL << GPA2_PDCT_PIN)

#define PEN_I2C_ADDR            0x56U
#define PEN_PACKET_LEN          13U
#define PEN_QUERY_LEN           29U
#define PEN_QUERY_POS           14U
#define PEN_QUERY_HEADER        0x0FU

#define PEN_RAW_MAX_X           14430UL
#define PEN_RAW_MAX_Y           7020UL
#define PEN_LOGICAL_MAX_X       1439U
#define PEN_LOGICAL_MAX_Y       2959UL

#define REPORT_ID_PEN           0x01U
#define REPORT_ID_MOUSE         0x02U
#define MOUSE_REPORT_LEN        3U
#define PEN_CLICK_MS            350ULL
#define PEN_TICKS_PER_MS        10000ULL
#define PEN_MOUSE_LEFT          0x01U
#define PEN_MOUSE_RIGHT         0x02U

//
// HID report descriptor: Digitizers/Pen with Tip Switch, Barrel Switch,
// Eraser, Invert, In Range, absolute X/Y, Tip Pressure and X/Y Tilt.
//
static const UCHAR gPenReportDescriptor[] = {
    0x05, 0x0D,                         // USAGE_PAGE (Digitizers)
    0x09, 0x02,                         // USAGE (Pen)
    0xA1, 0x01,                         // COLLECTION (Application)
    0x85, REPORT_ID_PEN,                //   REPORT_ID (1)
    0x09, 0x20,                         //   USAGE (Stylus)
    0xA1, 0x00,                         //   COLLECTION (Physical)
    0x05, 0x0D,                         //     USAGE_PAGE (Digitizers)
    0x09, 0x42,                         //     USAGE (Tip Switch)
    0x09, 0x44,                         //     USAGE (Barrel Switch)
    0x09, 0x45,                         //     USAGE (Eraser)
    0x09, 0x3C,                         //     USAGE (Invert)
    0x09, 0x32,                         //     USAGE (In Range)
    0x15, 0x00,                         //     LOGICAL_MINIMUM (0)
    0x25, 0x01,                         //     LOGICAL_MAXIMUM (1)
    0x75, 0x01,                         //     REPORT_SIZE (1)
    0x95, 0x05,                         //     REPORT_COUNT (5)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0x75, 0x03,                         //     REPORT_SIZE (3)
    0x95, 0x01,                         //     REPORT_COUNT (1)
    0x81, 0x03,                         //     INPUT (Cnst,Var,Abs)
    0x05, 0x01,                         //     USAGE_PAGE (Generic Desktop)
    0x09, 0x30,                         //     USAGE (X)
    0x15, 0x00,                         //     LOGICAL_MINIMUM (0)
    0x26, 0x9F, 0x05,                   //     LOGICAL_MAXIMUM (1439)
    0x75, 0x10,                         //     REPORT_SIZE (16)
    0x95, 0x01,                         //     REPORT_COUNT (1)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0x09, 0x31,                         //     USAGE (Y)
    0x15, 0x00,                         //     LOGICAL_MINIMUM (0)
    0x26, 0x8F, 0x0B,                   //     LOGICAL_MAXIMUM (2959)
    0x75, 0x10,                         //     REPORT_SIZE (16)
    0x95, 0x01,                         //     REPORT_COUNT (1)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0x05, 0x0D,                         //     USAGE_PAGE (Digitizers)
    0x09, 0x30,                         //     USAGE (Tip Pressure)
    0x15, 0x00,                         //     LOGICAL_MINIMUM (0)
    0x26, 0xFF, 0x0F,                   //     LOGICAL_MAXIMUM (4095)
    0x75, 0x10,                         //     REPORT_SIZE (16)
    0x95, 0x01,                         //     REPORT_COUNT (1)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0x09, 0x3D,                         //     USAGE (X Tilt)
    0x09, 0x3E,                         //     USAGE (Y Tilt)
    0x15, 0x81,                         //     LOGICAL_MINIMUM (-127)
    0x25, 0x7F,                         //     LOGICAL_MAXIMUM (127)
    0x75, 0x08,                         //     REPORT_SIZE (8)
    0x95, 0x02,                         //     REPORT_COUNT (2)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0xC0,                               //   END_COLLECTION
    0xC0,                               // END_COLLECTION

    // Second collection: a plain mouse with buttons only. The S Pen side
    // button is turned into clicks here - one press is a left click, two quick
    // presses are a right click. Windows maps the pen's own Barrel Switch the
    // way it likes, so the driver never sets that bit and sends these instead.
    0x05, 0x01,                         // USAGE_PAGE (Generic Desktop)
    0x09, 0x02,                         // USAGE (Mouse)
    0xA1, 0x01,                         // COLLECTION (Application)
    0x85, REPORT_ID_MOUSE,              //   REPORT_ID (2)
    0x09, 0x01,                         //   USAGE (Pointer)
    0xA1, 0x00,                         //   COLLECTION (Physical)
    0x05, 0x09,                         //     USAGE_PAGE (Button)
    0x19, 0x01,                         //     USAGE_MINIMUM (Button 1)
    0x29, 0x03,                         //     USAGE_MAXIMUM (Button 3)
    0x15, 0x00,                         //     LOGICAL_MINIMUM (0)
    0x25, 0x01,                         //     LOGICAL_MAXIMUM (1)
    0x95, 0x03,                         //     REPORT_COUNT (3)
    0x75, 0x01,                         //     REPORT_SIZE (1)
    0x81, 0x02,                         //     INPUT (Data,Var,Abs)
    0x95, 0x01,                         //     REPORT_COUNT (1)
    0x75, 0x05,                         //     REPORT_SIZE (5)
    0x81, 0x03,                         //     INPUT (Cnst,Var,Abs)
    0x05, 0x01,                         //     USAGE_PAGE (Generic Desktop)
    0x09, 0x30,                         //     USAGE (X)
    0x09, 0x31,                         //     USAGE (Y)
    0x15, 0x81,                         //     LOGICAL_MINIMUM (-127)
    0x25, 0x7F,                         //     LOGICAL_MAXIMUM (127)
    0x75, 0x08,                         //     REPORT_SIZE (8)
    0x95, 0x02,                         //     REPORT_COUNT (2)
    0x81, 0x06,                         //     INPUT (Data,Var,Rel)
    0xC0,                               //   END_COLLECTION
    0xC0                                // END_COLLECTION
};

#pragma pack(push, 1)
typedef struct _PEN_INPUT_REPORT {
    UCHAR  ReportId;
    UCHAR  Flags;       // bit0 Tip, bit1 Barrel, bit2 Eraser, bit3 Invert, bit4 In Range
    USHORT X;
    USHORT Y;
    USHORT Pressure;
    UCHAR  TiltX;
    UCHAR  TiltY;
} PEN_INPUT_REPORT;
#pragma pack(pop)

#define PEN_FLAG_TIP       0x01U
#define PEN_FLAG_BARREL    0x02U
#define PEN_FLAG_ERASER    0x04U
#define PEN_FLAG_INVERT    0x08U
#define PEN_FLAG_INRANGE   0x10U

typedef enum _WORK_STATE {
    WorkIdle = 0,
    WorkActive = 1,
    WorkRerun = 2
} WORK_STATE;

typedef struct _PEN_DEV_EXT {
    PDEVICE_OBJECT      Fdo;

    PUCHAR              Hsi2cBase;
    PUCHAR              SysRegBase;
    PUCHAR              PinctrlPeric0Base;
    PUCHAR              Gpa2Base;
    PUCHAR              WeintGpa2Con;
    PUCHAR              WeintGpa2Mask;
    PUCHAR              WeintGpa2Pend;
    PVOID               MappedBars[8];
    SIZE_T              BarLengths[8];
    ULONG               BarCount;

    PKINTERRUPT         InterruptObject;
    ULONG               InterruptConnectVersion;
    BOOLEAN             HwReady;
    volatile LONG       Stopping;

    KDPC                IsrDpc;
    KTIMER              WatchdogTimer;
    KDPC                WatchdogDpc;
    PIO_WORKITEM        WorkItem;
    KSPIN_LOCK          WorkStateLock;
    WORK_STATE          WorkState;
    KEVENT              WorkIdleEvent;

    FAST_MUTEX          I2cLock;

    KSPIN_LOCK          ReportLock;
    LIST_ENTRY          PendingReadIrps;
    UCHAR               QueuedData[PEN_REPORT_QUEUE_CAP][PEN_REPORT_MAX];
    UCHAR               QueuedLength[PEN_REPORT_QUEUE_CAP];
    ULONG               QueueHead;
    ULONG               QueueCount;

    // S Pen side button -> mouse clicks.
    BOOLEAN             ClickPending;
    ULONGLONG           ClickDeadline;
    ULONGLONG           DiagLeftClicks;
    ULONGLONG           DiagRightClicks;

    BOOLEAN             InRange;
    BOOLEAN             TipDown;
    BOOLEAN             BarrelDown;
    BOOLEAN             EraserDown;
    USHORT              LastX;
    USHORT              LastY;
    USHORT              LastPressure;
    UCHAR               LastTiltX;
    UCHAR               LastTiltY;

    ULONG               DiagIrqCount;
    ULONG               DiagWdgCount;
    ULONG               DiagWdgTicks;
    ULONG               DiagPackets;
    ULONG               DiagI2cErrors;
    ULONG               DiagReports;
    ULONG               DiagReadIrps;
    ULONG               DiagLastPacket;
    ULONG               DiagIdle;
    ULONG               DiagRdy;
    ULONG               DiagQuery;
    ULONG               DiagMasked;
    ULONG               DiagNoIrp;
    ULONG               DiagPend;
    ULONG               DiagBufSmall;
    ULONG               DiagSkipCancel;
    ULONG               DiagOutLen;
    ULONG               DiagUsrBuf;
    ULONG               DiagLastRdy;
    ULONG               DiagQuery0;
    ULONG               DiagQuery1;
    ULONG               DiagQuery2;
    ULONG               DiagQuery3;
    ULONG               DiagFwVersion;
    ULONG               DiagQueryOk;
    ULONG               DiagLastSavedSig;
    ULONGLONG           DiagLastSyncPc;
    BOOLEAN             DiagNeedSync;
    BOOLEAN             DiagDescSaved;
} PEN_DEV_EXT;

static UNICODE_STRING gRegistryPath;

static __inline ULONG
MmioRead32(
    _In_ CONST VOID *Base,
    _In_ ULONG Offset
    )
{
    return READ_REGISTER_ULONG((volatile ULONG *)((CONST UCHAR *)Base + Offset));
}

static __inline VOID
MmioWrite32(
    _In_ PUCHAR Base,
    _In_ ULONG Offset,
    _In_ ULONG Value
    )
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Base + Offset), Value);
}

static VOID
SleepMilliseconds(
    _In_ ULONG Milliseconds
    )
{
    LARGE_INTEGER Interval;
    Interval.QuadPart = -((LONGLONG)Milliseconds * 10000LL);
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
}

static VOID
SaveDiagDword(
    _In_ PCWSTR Name,
    _In_ ULONG Value
    )
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL &&
        gRegistryPath.Buffer != NULL && gRegistryPath.Length > 0) {
        RtlWriteRegistryValue(
            RTL_REGISTRY_ABSOLUTE,
            gRegistryPath.Buffer,
            Name,
            REG_DWORD,
            &Value,
            sizeof(Value)
            );
    }
}

static VOID
PenSetPinFunction(
    _In_ PUCHAR BankBase,
    _In_ ULONG Pin,
    _In_ ULONG Function
    )
{
    ULONG Shift = (Pin & 7U) * 4U;
    ULONG Con = MmioRead32(BankBase, 0);

    Con &= ~(0xFUL << Shift);
    Con |= (Function & 0xFUL) << Shift;
    MmioWrite32(BankBase, 0, Con);
}

static VOID
PenSetPinDirection(
    _In_ PUCHAR BankBase,
    _In_ ULONG Pin,
    _In_ BOOLEAN Output,
    _In_ BOOLEAN Value
    )
{
    ULONG Dat;

    PenSetPinFunction(BankBase, Pin, Output ? PIN_FUNC_OUTPUT : PIN_FUNC_INPUT);
    if (Output) {
        Dat = MmioRead32(BankBase, 0x04UL);
        if (Value) {
            Dat |= (1UL << Pin);
        } else {
            Dat &= ~(1UL << Pin);
        }
        MmioWrite32(BankBase, 0x04UL, Dat);
    }
}

static VOID
PenSetPinPull(
    _In_ PUCHAR BankBase,
    _In_ ULONG Pin,
    _In_ ULONG Pull
    )
{
    ULONG Pud = MmioRead32(BankBase, 0x08UL);
    ULONG Shift = (Pin & 7U) * 2U;

    Pud &= ~(0x3UL << Shift);
    Pud |= (Pull & 0x3UL) << Shift;
    MmioWrite32(BankBase, 0x08UL, Pud);
}

static VOID
PenPower(
    _In_ PEN_DEV_EXT *Ext,
    _In_ BOOLEAN On
    )
{
    PenSetPinDirection(Ext->PinctrlPeric0Base + GPE7_CON_OFF, GPE7_LDO_PIN, TRUE, On);
}

static NTSTATUS
Hsi2cWaitForTransfer(
    _In_ PEN_DEV_EXT *Ext
    )
{
    PUCHAR Base = Ext->Hsi2cBase;
    ULONG Elapsed;
    ULONG Status, TransferStatus;
    NTSTATUS Result;

    for (Elapsed = 0; Elapsed < HSI2C_TIMEOUT_US; Elapsed += HSI2C_POLL_STEP_US) {
        Status = MmioRead32(Base, HSI2C_INT_STATUS);
        if ((Status & HSI2C_INT_ALL) != 0) {
            MmioWrite32(Base, HSI2C_INT_STATUS, Status);
            TransferStatus = MmioRead32(Base, HSI2C_TRANS_STATUS);
            Result = STATUS_SUCCESS;
            if ((Status & (HSI2C_INT_ALL & ~HSI2C_INT_TRANS_DONE)) != 0) {
                if ((TransferStatus & (HSI2C_TRANS_NO_DEV | HSI2C_TRANS_NO_ACK)) != 0) {
                    Result = STATUS_NO_SUCH_DEVICE;
                } else if ((TransferStatus & HSI2C_TRANS_TIMEOUT) != 0) {
                    Result = STATUS_IO_TIMEOUT;
                } else {
                    Result = STATUS_IO_DEVICE_ERROR;
                }
            }
            return Result;
        }
        KeStallExecutionProcessor(HSI2C_POLL_STEP_US);
    }

    return STATUS_IO_TIMEOUT;
}

static BOOLEAN
Hsi2cResetAndInit(
    _In_ PEN_DEV_EXT *Ext
    )
{
    PUCHAR Base = Ext->Hsi2cBase;
    ULONG FilterCycles, Temp;
    ULONG ScHigh, ScLow, DataHold, DataSetup, ClkCycle, Div;

    MmioWrite32(Ext->SysRegBase, USI2_SW_CONF_OFFSET, USI2_SW_CONF_MODE);

    PenSetPinFunction(Ext->PinctrlPeric0Base + GPD2_CON_OFF, GPD2_SDA_PIN, PIN_FUNC_HSI2C);
    PenSetPinFunction(Ext->PinctrlPeric0Base + GPD2_CON_OFF, GPD2_SCL_PIN, PIN_FUNC_HSI2C);
    PenSetPinPull(Ext->PinctrlPeric0Base + GPD2_CON_OFF, GPD2_SDA_PIN, 0);
    PenSetPinPull(Ext->PinctrlPeric0Base + GPD2_CON_OFF, GPD2_SCL_PIN, 0);

    MmioWrite32(Base, HSI2C_CTL, HSI2C_SW_RST);
    KeStallExecutionProcessor(10);
    MmioWrite32(Base, HSI2C_CTL, 0);
    MmioWrite32(Base, HSI2C_CONF, 0);
    MmioWrite32(Base, HSI2C_TIMEOUT, 0);

    FilterCycles = (MmioRead32(Base, HSI2C_CONF) >> 16) & 0x7UL;
    Temp = (HSI2C_ASSUMED_IPCLK / HSI2C_BUS_HZ);
    if (Temp < 4) {
        Temp = 4;
    }
    Temp -= (FilterCycles + 3UL) * 2UL;

    Div = Temp / 8UL;
    if (Div == 0) {
        Div = 1;
    }
    ClkCycle = Temp / Div - 1UL;

    ScLow = (Temp - (Div * (ClkCycle + 1UL))) / 2UL;
    ScHigh = Temp - (Div * (ClkCycle + 1UL)) - ScLow;
    DataHold = (ScLow * 15UL) / 100UL;
    if (DataHold == 0) {
        DataHold = 1;
    }
    DataSetup = Div - 1UL;

    MmioWrite32(Base, HSI2C_TIMING_FS1, (ScLow << 24) | (ScLow << 16) | (ScLow << 8));
    MmioWrite32(Base, HSI2C_TIMING_FS2, (DataSetup << 24) | (ScLow << 8) | ScHigh);
    MmioWrite32(Base, HSI2C_TIMING_FS3, (Div << 16) | ClkCycle);
    MmioWrite32(Base, HSI2C_TIMING_SLA, DataHold);
    MmioWrite32(Base, HSI2C_TRAILIG_CTL, HSI2C_TRAILING_COUNT);
    MmioWrite32(Base, HSI2C_CTL, HSI2C_MASTER);
    MmioWrite32(Base, HSI2C_CONF, HSI2C_AUTO_MODE);
    MmioWrite32(Base, HSI2C_INT_ENABLE, HSI2C_INT_ALL);
    MmioWrite32(Base, HSI2C_INT_STATUS, HSI2C_INT_ALL);

    return (MmioRead32(Base, HSI2C_CTL) & HSI2C_MASTER) != 0;
}

static NTSTATUS
Hsi2cTransferBuffer(
    _In_ PEN_DEV_EXT *Ext,
    _In_ UCHAR SlaveAddress,
    _In_ BOOLEAN Read,
    _In_ BOOLEAN Stop,
    _Inout_updates_bytes_(Length) PUCHAR Data,
    _In_ ULONG Length
    )
{
    PUCHAR Base = Ext->Hsi2cBase;
    ULONG Control, AutoConf, Index;
    NTSTATUS Status;

    if (Data == NULL || Length == 0 || Length > 32 || SlaveAddress > 0x7FU) {
        return STATUS_INVALID_PARAMETER;
    }

    MmioWrite32(Base, HSI2C_INT_STATUS, HSI2C_INT_ALL);
    MmioWrite32(Base, HSI2C_ADDR, ((ULONG)SlaveAddress & 0x3FFUL) << 10);
    MmioWrite32(Base, HSI2C_FIFO_CTL, HSI2C_RXFIFO_EN | HSI2C_TXFIFO_EN);

    Control = MmioRead32(Base, HSI2C_CTL);
    Control &= ~(HSI2C_TXCHON | HSI2C_RXCHON);
    Control |= Read ? HSI2C_RXCHON : HSI2C_TXCHON;
    MmioWrite32(Base, HSI2C_CTL, Control);

    if (!Read) {
        for (Index = 0; Index < Length; Index++) {
            MmioWrite32(Base, HSI2C_TX_DATA, Data[Index]);
        }
    }

    AutoConf = Length | HSI2C_MASTER_RUN;
    if (Read) {
        AutoConf |= HSI2C_READ_WRITE;
    }
    if (Stop) {
        AutoConf |= HSI2C_STOP_AFTER_TRANS;
    }
    MmioWrite32(Base, HSI2C_AUTO_CONF, AutoConf);

    Status = Hsi2cWaitForTransfer(Ext);
    if (!NT_SUCCESS(Status)) {
        Hsi2cResetAndInit(Ext);
        return Status;
    }

    if (Read) {
        ULONG RxLevel = (MmioRead32(Base, HSI2C_FIFO_STATUS) >> 16) & 0x7FUL;
        if (RxLevel < Length) {
            return STATUS_IO_DEVICE_ERROR;
        }
        for (Index = 0; Index < Length; Index++) {
            Data[Index] = (UCHAR)MmioRead32(Base, HSI2C_RX_DATA);
        }
    }

    return STATUS_SUCCESS;
}

static NTSTATUS
PenI2cRecv(
    _In_ PEN_DEV_EXT *Ext,
    _Out_writes_bytes_(Length) PUCHAR Buf,
    _In_ ULONG Length
    )
{
    NTSTATUS Status;

    ExAcquireFastMutex(&Ext->I2cLock);
    Status = Hsi2cTransferBuffer(Ext, PEN_I2C_ADDR, TRUE, TRUE, Buf, Length);
    if (!NT_SUCCESS(Status)) {
        Ext->DiagI2cErrors++;
    }
    ExReleaseFastMutex(&Ext->I2cLock);
    return Status;
}

static NTSTATUS
PenI2cSend(
    _In_ PEN_DEV_EXT *Ext,
    _In_reads_bytes_(Length) const UCHAR *Data,
    _In_ ULONG Length
    )
{
    NTSTATUS Status;
    UCHAR Buf[8];

    if (Length == 0 || Length > sizeof(Buf)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(Buf, Data, Length);

    ExAcquireFastMutex(&Ext->I2cLock);
    Status = Hsi2cTransferBuffer(Ext, PEN_I2C_ADDR, FALSE, TRUE, Buf, Length);
    if (!NT_SUCCESS(Status)) {
        Ext->DiagI2cErrors++;
    }
    ExReleaseFastMutex(&Ext->I2cLock);
    return Status;
}

static DRIVER_CANCEL PenReadIrpCancel;
static VOID
PenReadIrpCancel(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)HidExt->MiniDeviceExtension;
    KIRQL OldIrql;

    IoReleaseCancelSpinLock(Irp->CancelIrql);

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
    InitializeListHead(&Irp->Tail.Overlay.ListEntry);
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    Irp->IoStatus.Status = STATUS_CANCELLED;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static VOID
PenSubmitRaw(
    _In_ PEN_DEV_EXT *Ext,
    _In_ const UCHAR *Data,
    _In_ UCHAR Length
    )
{
    KIRQL OldIrql;
    PIRP IrpToComplete = NULL;

    if (Data == NULL || Length == 0 || Length > PEN_REPORT_MAX) {
        return;
    }

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    while (!IsListEmpty(&Ext->PendingReadIrps)) {
        PLIST_ENTRY Entry = RemoveHeadList(&Ext->PendingReadIrps);
        PIRP Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(Irp, NULL) == NULL) {
            Ext->DiagSkipCancel++;
            InitializeListHead(&Irp->Tail.Overlay.ListEntry);
            continue;
        }
        IrpToComplete = Irp;
        break;
    }

    if (IrpToComplete == NULL) {
        Ext->DiagNoIrp++;
        ULONG Tail = (Ext->QueueHead + Ext->QueueCount) % PEN_REPORT_QUEUE_CAP;
        if (Ext->QueueCount == PEN_REPORT_QUEUE_CAP) {
            Ext->QueueHead = (Ext->QueueHead + 1U) % PEN_REPORT_QUEUE_CAP;
            Ext->QueueCount--;
        }
        RtlZeroMemory(Ext->QueuedData[Tail], PEN_REPORT_MAX);
        RtlCopyMemory(Ext->QueuedData[Tail], Data, Length);
        Ext->QueuedLength[Tail] = Length;
        Ext->QueueCount++;
    }
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    if (IrpToComplete != NULL) {
        PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(IrpToComplete);
        ULONG OutLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
        if (IrpToComplete->UserBuffer != NULL && OutLen >= Length) {
            RtlCopyMemory(IrpToComplete->UserBuffer, Data, Length);
            IrpToComplete->IoStatus.Status = STATUS_SUCCESS;
            IrpToComplete->IoStatus.Information = Length;
        } else {
            IrpToComplete->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            IrpToComplete->IoStatus.Information = 0;
        }
        Ext->DiagReports++;
        IoCompleteRequest(IrpToComplete, IO_NO_INCREMENT);
    }
}

static VOID
PenEmitReport(
    _In_ PEN_DEV_EXT *Ext
    )
{
    PEN_INPUT_REPORT Report;
    UCHAR Flags = 0;

    RtlZeroMemory(&Report, sizeof(Report));
    Report.ReportId = REPORT_ID_PEN;

    if (Ext->InRange) {
        Flags |= PEN_FLAG_INRANGE;
    }
    if (Ext->TipDown) {
        Flags |= PEN_FLAG_TIP;
    }
    //
    // The side button is reported through the mouse collection instead, so the
    // Barrel Switch bit stays clear and Windows does not add its own right
    // click on top of ours.
    //
    if (Ext->EraserDown) {
        Flags |= PEN_FLAG_ERASER | PEN_FLAG_INVERT;
    }

    Report.Flags = Flags;
    Report.X = Ext->LastX;
    Report.Y = Ext->LastY;
    Report.Pressure = Ext->TipDown ? Ext->LastPressure : 0;
    Report.TiltX = Ext->LastTiltX;
    Report.TiltY = Ext->LastTiltY;
    PenSubmitRaw(Ext, (const UCHAR *)&Report, (UCHAR)sizeof(Report));
}

//
// Emit one mouse click. The pen already moves the pointer, so a button-only
// report clicks wherever the cursor is.
//
static VOID
PenClick(
    _In_ PEN_DEV_EXT *Ext,
    _In_ UCHAR Buttons
    )
{
    UCHAR Report[MOUSE_REPORT_LEN];

    if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
        return;
    }
    if (Ext->TipDown) {
        // The tip is on the glass: the user is drawing, do not click.
        return;
    }

    RtlZeroMemory(Report, sizeof(Report));
    Report[0] = REPORT_ID_MOUSE;
    Report[1] = Buttons;
    PenSubmitRaw(Ext, Report, sizeof(Report));
    Report[1] = 0;
    PenSubmitRaw(Ext, Report, sizeof(Report));

    if (Buttons == PEN_MOUSE_RIGHT) {
        Ext->DiagRightClicks++;
    } else {
        Ext->DiagLeftClicks++;
    }
}

//
// Side button edges. One press waits PEN_CLICK_MS for a second press: if it
// comes, the pair is a right click, otherwise the single press is a left click.
//
static VOID
PenTrackBarrel(
    _In_ PEN_DEV_EXT *Ext,
    _In_ BOOLEAN Down
    )
{
    ULONGLONG Now = KeQueryInterruptTime();

    if (Down && !Ext->BarrelDown) {
        if (Ext->ClickPending) {
            Ext->ClickPending = FALSE;
            PenClick(Ext, PEN_MOUSE_RIGHT);
        } else {
            Ext->ClickPending = TRUE;
            Ext->ClickDeadline = Now + PEN_CLICK_MS * PEN_TICKS_PER_MS;
        }
    }

    Ext->BarrelDown = Down;
}

//
// Drain packets while the EINT line is asserted. The digitiser lowers GPA2[2]
// when a packet is ready and releases it once read.
//
static VOID
PenDrainPackets(
    _In_ PEN_DEV_EXT *Ext
    )
{
    UCHAR Data[PEN_PACKET_LEN];
    ULONG Iter;
    NTSTATUS Status;

    if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0 || !Ext->HwReady) {
        return;
    }

    for (Iter = 0; Iter < 64; Iter++) {
        BOOLEAN Rdy, InRange;
        ULONG RawX, RawY, Px, Py;
        USHORT X, Y, Pressure;
        UCHAR TiltX, TiltY;

        if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
            break;
        }

        if ((MmioRead32(Ext->Gpa2Base, GPA2_DAT_OFF) & GPA2_IRQ_BIT) != 0) {
            break;
        }

        RtlZeroMemory(Data, sizeof(Data));
        Status = PenI2cRecv(Ext, Data, sizeof(Data));
        if (!NT_SUCCESS(Status)) {
            break;
        }

        Ext->DiagPackets++;
        Ext->DiagLastPacket = ((ULONG)Data[0]) | ((ULONG)Data[1] << 8) |
                              ((ULONG)Data[2] << 16) | ((ULONG)Data[3] << 24);

        if (Data[0] == PEN_QUERY_HEADER) {
            Ext->DiagQuery++;
            continue;
        }
        if ((Data[12] & 0x80U) != 0) {
            Ext->DiagMasked++;
            Ext->DiagLastRdy = Ext->DiagLastPacket;
            continue;
        }

        Rdy = (Data[0] & 0x80U) != 0;
        InRange = Rdy;

        Ext->DiagLastRdy = Ext->DiagLastPacket;
        if (!Rdy) {
            Ext->DiagIdle++;
            if (!Ext->InRange) {
                continue;
            }
            Ext->InRange = FALSE;
            Ext->TipDown = FALSE;
            Ext->BarrelDown = FALSE;
            Ext->EraserDown = FALSE;
            Ext->LastPressure = 0;
            PenEmitReport(Ext);
            continue;
        }

        RawX = ((ULONG)Data[1] << 8) | Data[2];
        RawY = ((ULONG)Data[3] << 8) | Data[4];
        Pressure = (USHORT)(((ULONG)Data[5] << 8) | Data[6]);
        TiltX = Data[9];
        TiltY = (UCHAR)(-(signed char)Data[8]);

        // DT: x_invert=1, y_invert=0, xy_switch=1 -> portrait LCD coordinates.
        Px = RawY;
        if (RawX >= PEN_RAW_MAX_X) {
            Py = 0;
        } else {
            Py = PEN_RAW_MAX_X - RawX;
        }
        if (Px > PEN_RAW_MAX_Y) {
            Px = PEN_RAW_MAX_Y;
        }

        X = (USHORT)((Px * 8UL) / 39UL);
        Y = (USHORT)((Py * 8UL) / 39UL);
        if (X > PEN_LOGICAL_MAX_X) {
            X = PEN_LOGICAL_MAX_X;
        }
        if (Y > PEN_LOGICAL_MAX_Y) {
            Y = PEN_LOGICAL_MAX_Y;
        }
        if (Pressure > 4095) {
            Pressure = 4095;
        }

        Ext->DiagRdy++;
        Ext->InRange = InRange;
        Ext->TipDown = (Data[0] & 0x10U) != 0;
        PenTrackBarrel(Ext, (Data[0] & 0x20U) != 0);
        Ext->EraserDown = (Data[0] & 0x40U) != 0;
        Ext->LastX = X;
        Ext->LastY = Y;
        Ext->LastPressure = Pressure;
        Ext->LastTiltX = TiltX;
        Ext->LastTiltY = TiltY;
        PenEmitReport(Ext);
    }
}

static ULONG
PenDiagSignature(
    _In_ const PEN_DEV_EXT *Ext
    )
{
    return Ext->DiagIrqCount ^
           (Ext->DiagWdgCount << 6) ^
           (Ext->DiagPackets << 12) ^
           (Ext->DiagI2cErrors << 18) ^
           (Ext->DiagReports << 24);
}

static IO_WORKITEM_ROUTINE PenWorkItemRoutine;
static VOID
PenWorkItemRoutine(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context
    )
{
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)Context;
    KIRQL OldIrql;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (Ext == NULL) {
        return;
    }

    for (;;) {
        BOOLEAN ForceSync;
        ULONG Sig;
        LARGE_INTEGER Freq;
        LARGE_INTEGER Pc;
        BOOLEAN Periodic;

        if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
            KeAcquireSpinLock(&Ext->WorkStateLock, &OldIrql);
            Ext->WorkState = WorkIdle;
            KeSetEvent(&Ext->WorkIdleEvent, IO_NO_INCREMENT, FALSE);
            KeReleaseSpinLock(&Ext->WorkStateLock, OldIrql);
            break;
        }

        ForceSync = Ext->DiagNeedSync;
        Ext->DiagNeedSync = FALSE;
        PenDrainPackets(Ext);

        Pc = KeQueryPerformanceCounter(&Freq);
        Periodic = (Freq.QuadPart != 0 &&
                    ((ULONGLONG)Pc.QuadPart - Ext->DiagLastSyncPc) >= (ULONGLONG)Freq.QuadPart);
        Sig = PenDiagSignature(Ext);
        if (ForceSync || (Sig != Ext->DiagLastSavedSig &&
                          (Periodic || Ext->DiagLastSavedSig == 0 || Ext->DiagPackets == 1))) {
            Ext->DiagLastSyncPc = (ULONGLONG)Pc.QuadPart;
            Ext->DiagLastSavedSig = Sig;
            SaveDiagDword(L"StatsIrq", Ext->DiagIrqCount);
            SaveDiagDword(L"StatsWdg", Ext->DiagWdgCount);
            SaveDiagDword(L"StatsPkt", Ext->DiagPackets);
            SaveDiagDword(L"StatsI2cErr", Ext->DiagI2cErrors);
            SaveDiagDword(L"StatsRep", Ext->DiagReports);
            SaveDiagDword(L"StatsReadIrp", Ext->DiagReadIrps);
            SaveDiagDword(L"StatsLastPkt", Ext->DiagLastPacket);
            SaveDiagDword(L"StatsIdle", Ext->DiagIdle);
            SaveDiagDword(L"StatsRdy", Ext->DiagRdy);
            SaveDiagDword(L"StatsQuery", Ext->DiagQuery);
            SaveDiagDword(L"StatsMasked", Ext->DiagMasked);
            SaveDiagDword(L"StatsNoIrp", Ext->DiagNoIrp);
            SaveDiagDword(L"StatsPend", Ext->DiagPend);
            SaveDiagDword(L"StatsBufSmall", Ext->DiagBufSmall);
            SaveDiagDword(L"StatsSkipCancel", Ext->DiagSkipCancel);
            SaveDiagDword(L"StatsOutLen", Ext->DiagOutLen);
            SaveDiagDword(L"StatsUsrBuf", Ext->DiagUsrBuf);
            SaveDiagDword(L"StatsLastRdy", Ext->DiagLastRdy);
            SaveDiagDword(L"Gpa2Dat", MmioRead32(Ext->Gpa2Base, GPA2_DAT_OFF));
            SaveDiagDword(L"Weint2Con", MmioRead32(Ext->WeintGpa2Con, 0));
            SaveDiagDword(L"Weint2Mask", MmioRead32(Ext->WeintGpa2Mask, 0));
            SaveDiagDword(L"LastXY", ((ULONG)Ext->LastX) | ((ULONG)Ext->LastY << 16));
            SaveDiagDword(L"LastPrs", ((ULONG)Ext->LastPressure));
        }

        KeAcquireSpinLock(&Ext->WorkStateLock, &OldIrql);
        if (Ext->WorkState == WorkRerun && InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
            Ext->WorkState = WorkActive;
            KeReleaseSpinLock(&Ext->WorkStateLock, OldIrql);
            continue;
        }

        Ext->WorkState = WorkIdle;
        if (Ext->HwReady && Ext->WeintGpa2Pend != NULL && Ext->WeintGpa2Mask != NULL &&
            InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
            ULONG Mask;
            MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_IRQ_BIT);
            Mask = MmioRead32(Ext->WeintGpa2Mask, 0);
            MmioWrite32(Ext->WeintGpa2Mask, 0, Mask & ~GPA2_IRQ_BIT);
        }
        KeSetEvent(&Ext->WorkIdleEvent, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&Ext->WorkStateLock, OldIrql);
        break;
    }
}

static VOID
PenScheduleWorkAtDpc(
    _In_ PEN_DEV_EXT *Ext
    )
{
    BOOLEAN NeedQueue = FALSE;

    if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
        return;
    }

    KeAcquireSpinLockAtDpcLevel(&Ext->WorkStateLock);
    if (Ext->WorkState == WorkIdle) {
        Ext->WorkState = WorkActive;
        KeClearEvent(&Ext->WorkIdleEvent);
        NeedQueue = TRUE;
    } else {
        Ext->WorkState = WorkRerun;
    }
    KeReleaseSpinLockFromDpcLevel(&Ext->WorkStateLock);

    if (NeedQueue) {
        IoQueueWorkItem(Ext->WorkItem, PenWorkItemRoutine, DelayedWorkQueue, Ext);
    }
}

static KDEFERRED_ROUTINE PenIsrDpc;
static VOID
PenIsrDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
    )
{
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (Ext != NULL) {
        PenScheduleWorkAtDpc(Ext);
    }
}

static KDEFERRED_ROUTINE PenWatchdogDpc;
static VOID
PenWatchdogDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
    )
{
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (Ext == NULL || InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0 || !Ext->HwReady) {
        return;
    }

    Ext->DiagWdgTicks++;

    if (Ext->ClickPending && KeQueryInterruptTime() >= Ext->ClickDeadline) {
        Ext->ClickPending = FALSE;
        PenClick(Ext, PEN_MOUSE_LEFT);
    }

    if ((MmioRead32(Ext->Gpa2Base, GPA2_DAT_OFF) & GPA2_IRQ_BIT) == 0) {
        Ext->DiagWdgCount++;
        PenScheduleWorkAtDpc(Ext);
    } else if ((Ext->DiagWdgTicks % 500) == 0) {
        Ext->DiagNeedSync = TRUE;
        PenScheduleWorkAtDpc(Ext);
    }
}

static KSERVICE_ROUTINE PenIsr;
static BOOLEAN
PenIsr(
    _In_ PKINTERRUPT Interrupt,
    _In_ PVOID ServiceContext
    )
{
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)ServiceContext;
    ULONG Pend, Dat, Mask;

    UNREFERENCED_PARAMETER(Interrupt);

    if (Ext == NULL || Ext->Gpa2Base == NULL || Ext->WeintGpa2Pend == NULL ||
        Ext->WeintGpa2Mask == NULL ||
        InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
        return FALSE;
    }

    Pend = MmioRead32(Ext->WeintGpa2Pend, 0);
    Dat = MmioRead32(Ext->Gpa2Base, GPA2_DAT_OFF);
    if ((Pend & GPA2_IRQ_BIT) == 0 && (Dat & GPA2_IRQ_BIT) != 0) {
        return FALSE;
    }

    Mask = MmioRead32(Ext->WeintGpa2Mask, 0);
    MmioWrite32(Ext->WeintGpa2Mask, 0, Mask | GPA2_IRQ_BIT);
    MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_IRQ_BIT);
    KeMemoryBarrier();

    if (!Ext->HwReady) {
        return TRUE;
    }

    Ext->DiagIrqCount++;
    KeInsertQueueDpc(&Ext->IsrDpc, NULL, NULL);
    return TRUE;
}

static NTSTATUS
PenQuery(
    _In_ PEN_DEV_EXT *Ext
    )
{
    UCHAR Data[PEN_QUERY_LEN];
    ULONG Try;
    NTSTATUS Status = STATUS_IO_DEVICE_ERROR;

    for (Try = 0; Try < 3; Try++) {
        RtlZeroMemory(Data, sizeof(Data));
        Status = PenI2cRecv(Ext, Data, sizeof(Data));
        if (!NT_SUCCESS(Status)) {
            SleepMilliseconds(20);
            continue;
        }
        if (Data[PEN_QUERY_POS] == PEN_QUERY_HEADER) {
            Ext->DiagQuery0 = ((ULONG)Data[14]) | ((ULONG)Data[15] << 8) |
                              ((ULONG)Data[16] << 16) | ((ULONG)Data[17] << 24);
            Ext->DiagQuery1 = ((ULONG)Data[18]) | ((ULONG)Data[19] << 8) |
                              ((ULONG)Data[20] << 16) | ((ULONG)Data[21] << 24);
            Ext->DiagQuery2 = ((ULONG)Data[22]) | ((ULONG)Data[23] << 8) |
                              ((ULONG)Data[24] << 16) | ((ULONG)Data[25] << 24);
            Ext->DiagQuery3 = ((ULONG)Data[26]) | ((ULONG)Data[27] << 8) |
                              ((ULONG)Data[28] << 16);
            Ext->DiagFwVersion = ((ULONG)Data[21] << 8) | Data[22];
            Ext->DiagQueryOk = 1;
            return STATUS_SUCCESS;
        }
        SleepMilliseconds(20);
    }

    // Keep whatever came back for the next offline diag pass.
    Ext->DiagQuery0 = ((ULONG)Data[0]) | ((ULONG)Data[1] << 8) |
                      ((ULONG)Data[2] << 16) | ((ULONG)Data[3] << 24);
    Ext->DiagQuery1 = ((ULONG)Data[14]) | ((ULONG)Data[15] << 8) |
                      ((ULONG)Data[16] << 16) | ((ULONG)Data[17] << 24);
    Ext->DiagQueryOk = 0;
    return Status;
}

static NTSTATUS
PenHwStart(
    _In_ PEN_DEV_EXT *Ext
    )
{
    PUCHAR Peric0 = Ext->PinctrlPeric0Base;
    PUCHAR Gpe7 = Peric0 + GPE7_CON_OFF;
    ULONG GpaCon, GpaPud, WCon;
    LARGE_INTEGER DueTime;
    NTSTATUS Status;

    SaveDiagDword(L"StartStage", 0x0100UL);

    // Keep our EINT channel quiet while the pins and rails settle.
    WCon = MmioRead32(Ext->WeintGpa2Con, 0);
    WCon &= ~(0xFUL << (GPA2_IRQ_PIN * 4U));
    MmioWrite32(Ext->WeintGpa2Con, 0, WCon);
    MmioWrite32(Ext->WeintGpa2Mask, 0, MmioRead32(Ext->WeintGpa2Mask, 0) | GPA2_IRQ_BIT);
    MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_IRQ_BIT);

    // GPA2[1] = PDCT input, GPA2[2] = EINT (epen-int-active: function 0xF, no pull).
    GpaCon = MmioRead32(Ext->Gpa2Base, GPA2_CON_OFF);
    GpaCon &= ~(0xFUL << (GPA2_PDCT_PIN * 4U));
    GpaCon &= ~(0xFUL << (GPA2_IRQ_PIN * 4U));
    GpaCon |= PIN_FUNC_EINT << (GPA2_IRQ_PIN * 4U);
    MmioWrite32(Ext->Gpa2Base, GPA2_CON_OFF, GpaCon);

    GpaPud = MmioRead32(Ext->Gpa2Base, GPA2_PUD_OFF);
    GpaPud &= ~((0x3UL << (GPA2_PDCT_PIN * 2U)) | (0x3UL << (GPA2_IRQ_PIN * 2U)));
    MmioWrite32(Ext->Gpa2Base, GPA2_PUD_OFF, GpaPud);

    // Power sequence mirrors wacom_i2c_probe: FWE high->low, then vddo on.
    PenPower(Ext, FALSE);
    SleepMilliseconds(100);
    PenSetPinDirection(Gpe7, GPE7_FWE_PIN, TRUE, TRUE);
    SleepMilliseconds(5);
    PenSetPinDirection(Gpe7, GPE7_FWE_PIN, TRUE, FALSE);
    SleepMilliseconds(5);
    PenPower(Ext, TRUE);
    SleepMilliseconds(200);

    SaveDiagDword(L"StartStage", 0x0200UL);

    if (!Hsi2cResetAndInit(Ext)) {
        SaveDiagDword(L"StartStage", 0xE001UL);
        return STATUS_DEVICE_HARDWARE_ERROR;
    }

    Status = PenQuery(Ext);
    SaveDiagDword(L"QueryOk", Ext->DiagQueryOk);
    SaveDiagDword(L"FwVer", Ext->DiagFwVersion);
    SaveDiagDword(L"Query0", Ext->DiagQuery0);
    SaveDiagDword(L"Query1", Ext->DiagQuery1);
    SaveDiagDword(L"Query2", Ext->DiagQuery2);
    SaveDiagDword(L"Query3", Ext->DiagQuery3);
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"QueryStatus", (ULONG)Status);
        // Keep going: the packet path may still work, and a failed query is
        // exactly what an offline pass needs to see.
    }

    SaveDiagDword(L"StartStage", 0x0300UL);

    // Level-low EINT on channel 2, then unmask.
    WCon = MmioRead32(Ext->WeintGpa2Con, 0);
    WCon &= ~(0xFUL << (GPA2_IRQ_PIN * 4U));
    MmioWrite32(Ext->WeintGpa2Con, 0, WCon);
    MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_IRQ_BIT);
    MmioWrite32(Ext->WeintGpa2Mask, 0, MmioRead32(Ext->WeintGpa2Mask, 0) & ~GPA2_IRQ_BIT);

    Ext->HwReady = TRUE;
    DueTime.QuadPart = -((LONGLONG)PEN_WATCHDOG_MS * 10000LL);
    KeSetTimerEx(&Ext->WatchdogTimer, DueTime, PEN_WATCHDOG_MS, &Ext->WatchdogDpc);

    SaveDiagDword(L"StartStage", 0x0400UL);
    SaveDiagDword(L"Pdct", (MmioRead32(Ext->Gpa2Base, GPA2_DAT_OFF) & GPA2_PDCT_BIT) ? 1UL : 0UL);
    return STATUS_SUCCESS;
}

static VOID
PenHwStop(
    _In_ PEN_DEV_EXT *Ext
    )
{
    KIRQL OldIrql;
    ULONG Idx;

    InterlockedExchange(&Ext->Stopping, 1);
    KeCancelTimer(&Ext->WatchdogTimer);

    if (Ext->WeintGpa2Mask != NULL && Ext->WeintGpa2Pend != NULL) {
        ULONG WMask = MmioRead32(Ext->WeintGpa2Mask, 0);
        MmioWrite32(Ext->WeintGpa2Mask, 0, WMask | GPA2_IRQ_BIT);
        MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_IRQ_BIT);
    }

    if (Ext->InterruptObject != NULL) {
        IO_DISCONNECT_INTERRUPT_PARAMETERS DiscParams;
        RtlZeroMemory(&DiscParams, sizeof(DiscParams));
        DiscParams.Version = Ext->InterruptConnectVersion;
        DiscParams.ConnectionContext.InterruptObject = Ext->InterruptObject;
        IoDisconnectInterruptEx(&DiscParams);
        Ext->InterruptObject = NULL;
    }

    KeFlushQueuedDpcs();
    KeWaitForSingleObject(&Ext->WorkIdleEvent, Executive, KernelMode, FALSE, NULL);

    Ext->HwReady = FALSE;

    if (Ext->PinctrlPeric0Base != NULL) {
        PenPower(Ext, FALSE);
    }

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    while (!IsListEmpty(&Ext->PendingReadIrps)) {
        PLIST_ENTRY Entry = RemoveHeadList(&Ext->PendingReadIrps);
        PIRP Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(Irp, NULL) == NULL) {
            InitializeListHead(&Irp->Tail.Overlay.ListEntry);
            continue;
        }
        KeReleaseSpinLock(&Ext->ReportLock, OldIrql);
        Irp->IoStatus.Status = STATUS_CANCELLED;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    }
    Ext->QueueHead = 0;
    Ext->QueueCount = 0;
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    for (Idx = 0; Idx < Ext->BarCount; Idx++) {
        if (Ext->MappedBars[Idx] != NULL) {
            MmUnmapIoSpace(Ext->MappedBars[Idx], Ext->BarLengths[Idx]);
            Ext->MappedBars[Idx] = NULL;
        }
        Ext->BarLengths[Idx] = 0;
    }
    Ext->BarCount = 0;
    Ext->Hsi2cBase = NULL;
    Ext->SysRegBase = NULL;
    Ext->PinctrlPeric0Base = NULL;
    Ext->Gpa2Base = NULL;
    Ext->WeintGpa2Con = NULL;
    Ext->WeintGpa2Mask = NULL;
    Ext->WeintGpa2Pend = NULL;
}

static IO_COMPLETION_ROUTINE PenSyncCompletion;
static NTSTATUS
PenSyncCompletion(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp,
    _In_opt_ PVOID Context
    )
{
    PKEVENT Event = (PKEVENT)Context;
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Irp);
    if (Event != NULL) {
        KeSetEvent(Event, IO_NO_INCREMENT, FALSE);
    }
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS
PenForwardAndWait(
    _In_ PDEVICE_OBJECT NextDeviceObject,
    _In_ PIRP Irp
    )
{
    KEVENT Event;
    NTSTATUS Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, PenSyncCompletion, &Event, TRUE, TRUE, TRUE);
    Status = IoCallDriver(NextDeviceObject, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Irp->IoStatus.Status;
    }
    return Status;
}

static NTSTATUS
PenStartDevice(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)HidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(Irp);
    PCM_RESOURCE_LIST ResList = IrpSp->Parameters.StartDevice.AllocatedResourcesTranslated;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR IntDesc = NULL;
    ULONG MemIndex = 0;
    ULONG i;
    NTSTATUS Status;
    IO_CONNECT_INTERRUPT_PARAMETERS ConnParams;

    if (ResList == NULL || ResList->Count == 0) {
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    InterlockedExchange(&Ext->Stopping, 0);

    for (i = 0; i < ResList->List[0].PartialResourceList.Count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc =
            &ResList->List[0].PartialResourceList.PartialDescriptors[i];
        if (Desc->Type == CmResourceTypeMemory && Ext->BarCount < 8) {
            PVOID Mapped = MmMapIoSpaceEx(
                Desc->u.Memory.Start,
                Desc->u.Memory.Length,
                PAGE_READWRITE | PAGE_NOCACHE
                );
            if (Mapped == NULL) {
                PenHwStop(Ext);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            Ext->MappedBars[Ext->BarCount] = Mapped;
            Ext->BarLengths[Ext->BarCount] = Desc->u.Memory.Length;
            Ext->BarCount++;
            MemIndex++;
            switch (Desc->u.Memory.Start.QuadPart) {
                case 0x10490000ULL: Ext->Hsi2cBase = (PUCHAR)Mapped; break;
                case 0x10421000ULL: Ext->SysRegBase = (PUCHAR)Mapped; break;
                case 0x104D0000ULL: Ext->PinctrlPeric0Base = (PUCHAR)Mapped; break;
                case 0x10420000ULL: Ext->SysRegBase = (PUCHAR)Mapped; break;
                case 0x164B0000ULL:
                    Ext->Gpa2Base = (PUCHAR)Mapped + 0x060UL;
                    Ext->WeintGpa2Con = (PUCHAR)Mapped + 0x708UL;
                    Ext->WeintGpa2Mask = (PUCHAR)Mapped + 0x908UL;
                    Ext->WeintGpa2Pend = (PUCHAR)Mapped + 0xA08UL;
                    break;
                case 0x164B0060ULL: Ext->Gpa2Base = (PUCHAR)Mapped; break;
                case 0x164B0708ULL: Ext->WeintGpa2Con = (PUCHAR)Mapped; break;
                case 0x164B0908ULL: Ext->WeintGpa2Mask = (PUCHAR)Mapped; break;
                case 0x164B0A08ULL: Ext->WeintGpa2Pend = (PUCHAR)Mapped; break;
            }
        } else if (Desc->Type == CmResourceTypeInterrupt && IntDesc == NULL) {
            IntDesc = Desc;
        }
    }

    if (Ext->Hsi2cBase == NULL || Ext->SysRegBase == NULL ||
        Ext->PinctrlPeric0Base == NULL || Ext->Gpa2Base == NULL ||
        Ext->WeintGpa2Con == NULL || Ext->WeintGpa2Mask == NULL ||
        Ext->WeintGpa2Pend == NULL || IntDesc == NULL) {
        SaveDiagDword(L"StartStage", 0xE010UL | MemIndex);
        PenHwStop(Ext);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    RtlZeroMemory(&ConnParams, sizeof(ConnParams));
    ConnParams.Version = CONNECT_FULLY_SPECIFIED;
    ConnParams.FullySpecified.PhysicalDeviceObject = HidExt->PhysicalDeviceObject;
    ConnParams.FullySpecified.InterruptObject = &Ext->InterruptObject;
    ConnParams.FullySpecified.ServiceRoutine = PenIsr;
    ConnParams.FullySpecified.ServiceContext = Ext;
    ConnParams.FullySpecified.SpinLock = NULL;
    ConnParams.FullySpecified.SynchronizeIrql = (KIRQL)IntDesc->u.Interrupt.Level;
    ConnParams.FullySpecified.FloatingSave = FALSE;
    ConnParams.FullySpecified.ShareVector =
        (IntDesc->ShareDisposition == CmResourceShareShared) ? TRUE : FALSE;
    ConnParams.FullySpecified.Vector = IntDesc->u.Interrupt.Vector;
    ConnParams.FullySpecified.Irql = (KIRQL)IntDesc->u.Interrupt.Level;
    ConnParams.FullySpecified.InterruptMode =
        (IntDesc->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
    ConnParams.FullySpecified.ProcessorEnableMask = IntDesc->u.Interrupt.Affinity;
    ConnParams.FullySpecified.Group = 0;

    Status = IoConnectInterruptEx(&ConnParams);
    if (!NT_SUCCESS(Status)) {
        RtlZeroMemory(&ConnParams, sizeof(ConnParams));
        ConnParams.Version = CONNECT_LINE_BASED;
        ConnParams.LineBased.PhysicalDeviceObject = HidExt->PhysicalDeviceObject;
        ConnParams.LineBased.InterruptObject = &Ext->InterruptObject;
        ConnParams.LineBased.ServiceRoutine = PenIsr;
        ConnParams.LineBased.ServiceContext = Ext;
        ConnParams.LineBased.SpinLock = NULL;
        ConnParams.LineBased.SynchronizeIrql = 0;
        ConnParams.LineBased.FloatingSave = FALSE;
        Status = IoConnectInterruptEx(&ConnParams);
    }
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"StartStage", 0xE020UL);
        SaveDiagDword(L"IrqConnectStatus", (ULONG)Status);
        PenHwStop(Ext);
        return Status;
    }
    Ext->InterruptConnectVersion = ConnParams.Version;

    Status = PenHwStart(Ext);
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"StartStatus", (ULONG)Status);
        PenHwStop(Ext);
        return Status;
    }

    SaveDiagDword(L"StartStatus", 0);
    return STATUS_SUCCESS;
}

static DRIVER_ADD_DEVICE PenAddDevice;
static NTSTATUS
PenAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT FunctionalDeviceObject
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)FunctionalDeviceObject->DeviceExtension;
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)HidExt->MiniDeviceExtension;

    UNREFERENCED_PARAMETER(DriverObject);

    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->Fdo = FunctionalDeviceObject;
    ExInitializeFastMutex(&Ext->I2cLock);
    KeInitializeSpinLock(&Ext->ReportLock);
    KeInitializeSpinLock(&Ext->WorkStateLock);
    InitializeListHead(&Ext->PendingReadIrps);
    KeInitializeDpc(&Ext->IsrDpc, PenIsrDpc, Ext);
    KeInitializeTimer(&Ext->WatchdogTimer);
    KeInitializeDpc(&Ext->WatchdogDpc, PenWatchdogDpc, Ext);
    KeInitializeEvent(&Ext->WorkIdleEvent, NotificationEvent, TRUE);
    Ext->WorkItem = IoAllocateWorkItem(FunctionalDeviceObject);
    if (Ext->WorkItem == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    FunctionalDeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static DRIVER_DISPATCH PenDispatchPnp;
static NTSTATUS
PenDispatchPnp(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)HidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS Status;

    switch (IrpSp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            Status = PenForwardAndWait(HidExt->NextDeviceObject, Irp);
            if (NT_SUCCESS(Status)) {
                Status = PenStartDevice(Fdo, Irp);
            }
            Irp->IoStatus.Status = Status;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Status;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            PenHwStop(Ext);
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(HidExt->NextDeviceObject, Irp);

        case IRP_MN_REMOVE_DEVICE:
            PenHwStop(Ext);
            if (Ext->WorkItem != NULL) {
                IoFreeWorkItem(Ext->WorkItem);
                Ext->WorkItem = NULL;
            }
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(HidExt->NextDeviceObject, Irp);

        case IRP_MN_QUERY_STOP_DEVICE:
        case IRP_MN_CANCEL_STOP_DEVICE:
        case IRP_MN_QUERY_REMOVE_DEVICE:
        case IRP_MN_CANCEL_REMOVE_DEVICE:
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(HidExt->NextDeviceObject, Irp);

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(HidExt->NextDeviceObject, Irp);
    }
}

static DRIVER_DISPATCH PenDispatchPower;
static NTSTATUS
PenDispatchPower(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(HidExt->NextDeviceObject, Irp);
}

static DRIVER_DISPATCH PenDispatchSystemControl;
static NTSTATUS
PenDispatchSystemControl(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(HidExt->NextDeviceObject, Irp);
}

static NTSTATUS
PenHandleReadReport(
    _In_ PEN_DEV_EXT *Ext,
    _In_ PIRP Irp,
    _In_ PIO_STACK_LOCATION IrpSp
    )
{
    ULONG OutLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
    KIRQL OldIrql;
    UCHAR BufferedReport[PEN_REPORT_MAX];
    UCHAR BufferedLength = 0;
    BOOLEAN HaveBuffered = FALSE;

    Ext->DiagOutLen = OutLen;
    Ext->DiagUsrBuf = (Irp->UserBuffer != NULL) ? 1UL : 0UL;
    if (Irp->UserBuffer == NULL || OutLen < MOUSE_REPORT_LEN) {
        Ext->DiagBufSmall++;
        Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_BUFFER_TOO_SMALL;
    }

    Ext->DiagReadIrps++;

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    if (Ext->QueueCount > 0) {
        BufferedLength = Ext->QueuedLength[Ext->QueueHead];
        RtlZeroMemory(BufferedReport, sizeof(BufferedReport));
        RtlCopyMemory(BufferedReport, Ext->QueuedData[Ext->QueueHead], BufferedLength);
        Ext->QueueHead = (Ext->QueueHead + 1U) % PEN_REPORT_QUEUE_CAP;
        Ext->QueueCount--;
        HaveBuffered = TRUE;
    } else if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
        IoMarkIrpPending(Irp);
        IoSetCancelRoutine(Irp, PenReadIrpCancel);
        if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL) != NULL) {
            KeReleaseSpinLock(&Ext->ReportLock, OldIrql);
            Irp->IoStatus.Status = STATUS_CANCELLED;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_CANCELLED;
        }
        InsertTailList(&Ext->PendingReadIrps, &Irp->Tail.Overlay.ListEntry);
        Ext->DiagPend++;
        KeReleaseSpinLock(&Ext->ReportLock, OldIrql);
        return STATUS_PENDING;
    }
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    if (HaveBuffered) {
        if (BufferedLength > OutLen) {
            BufferedLength = (UCHAR)OutLen;
        }
        RtlCopyMemory(Irp->UserBuffer, BufferedReport, BufferedLength);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = BufferedLength;
        Ext->DiagReports++;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    Irp->IoStatus.Status = STATUS_DELETE_PENDING;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_DELETE_PENDING;
}

static DRIVER_DISPATCH PenInternalIoctl;
static NTSTATUS
PenInternalIoctl(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PEN_DEV_EXT *Ext = (PEN_DEV_EXT *)HidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(Irp);
    ULONG Ioctl = IrpSp->Parameters.DeviceIoControl.IoControlCode;
    ULONG OutLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS Status = STATUS_SUCCESS;
    ULONG BytesWritten = 0;

    switch (Ioctl) {
        case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        {
            HID_DESCRIPTOR Desc;
            if (Irp->UserBuffer == NULL || OutLen < sizeof(Desc)) {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlZeroMemory(&Desc, sizeof(Desc));
            Desc.bLength = sizeof(Desc);
            Desc.bDescriptorType = HID_HID_DESCRIPTOR_TYPE;
            Desc.bcdHID = 0x0100;
            Desc.bCountry = 0;
            Desc.bNumDescriptors = 1;
            Desc.DescriptorList[0].bReportType = HID_REPORT_DESCRIPTOR_TYPE;
            Desc.DescriptorList[0].wReportLength = sizeof(gPenReportDescriptor);
            RtlCopyMemory(Irp->UserBuffer, &Desc, sizeof(Desc));
            BytesWritten = sizeof(Desc);
            break;
        }

        case IOCTL_HID_GET_REPORT_DESCRIPTOR:
            if (Irp->UserBuffer == NULL || OutLen < sizeof(gPenReportDescriptor)) {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlCopyMemory(Irp->UserBuffer, gPenReportDescriptor, sizeof(gPenReportDescriptor));
            BytesWritten = sizeof(gPenReportDescriptor);
            if (!Ext->DiagDescSaved) {
                Ext->DiagDescSaved = TRUE;
                SaveDiagDword(L"DescQueried", 1);
            }
            break;

        case IOCTL_HID_GET_DEVICE_ATTRIBUTES:
        {
            HID_DEVICE_ATTRIBUTES Attrs;
            if (Irp->UserBuffer == NULL || OutLen < sizeof(Attrs)) {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlZeroMemory(&Attrs, sizeof(Attrs));
            Attrs.Size = sizeof(Attrs);
            Attrs.VendorID = 0x04E8;
            Attrs.ProductID = 0xE8B0;
            Attrs.VersionNumber = 0x0100;
            RtlCopyMemory(Irp->UserBuffer, &Attrs, sizeof(Attrs));
            BytesWritten = sizeof(Attrs);
            break;
        }

        case IOCTL_HID_READ_REPORT:
            return PenHandleReadReport(Ext, Irp, IrpSp);

        case IOCTL_HID_GET_STRING:
        {
            USHORT StringId = (USHORT)((ULONG_PTR)IrpSp->Parameters.DeviceIoControl.Type3InputBuffer & 0xFFFFUL);
            PCWSTR Str = NULL;
            ULONG StrBytes = 0;
            switch (StringId) {
                case HID_STRING_ID_IMANUFACTURER: Str = L"Samsung"; break;
                case HID_STRING_ID_IPRODUCT:      Str = L"Samsung W9018 S-Pen"; break;
                case HID_STRING_ID_ISERIALNUMBER: Str = L"0001"; break;
                default: Status = STATUS_INVALID_PARAMETER; break;
            }
            if (Str != NULL) {
                StrBytes = (ULONG)((wcslen(Str) + 1) * sizeof(WCHAR));
                if (Irp->UserBuffer == NULL || OutLen < StrBytes) {
                    Status = STATUS_BUFFER_TOO_SMALL;
                } else {
                    RtlCopyMemory(Irp->UserBuffer, Str, StrBytes);
                    BytesWritten = StrBytes;
                }
            }
            break;
        }

        case IOCTL_HID_GET_FEATURE:
            Status = STATUS_NOT_SUPPORTED;
            break;

        case IOCTL_HID_ACTIVATE_DEVICE:
        case IOCTL_HID_DEACTIVATE_DEVICE:
            Status = STATUS_SUCCESS;
            break;

        default:
            Status = STATUS_NOT_SUPPORTED;
            break;
    }

    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = BytesWritten;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

static DRIVER_UNLOAD PenDriverUnload;
static VOID
PenDriverUnload(
    _In_ PDRIVER_OBJECT DriverObject
    )
{
    UNREFERENCED_PARAMETER(DriverObject);
    if (gRegistryPath.Buffer != NULL) {
        ExFreePoolWithTag(gRegistryPath.Buffer, PEN_POOL_TAG);
        RtlZeroMemory(&gRegistryPath, sizeof(gRegistryPath));
    }
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    HID_MINIDRIVER_REGISTRATION Reg;
    NTSTATUS Status;

    RtlZeroMemory(&gRegistryPath, sizeof(gRegistryPath));
    if (RegistryPath != NULL && RegistryPath->Length > 0) {
        USHORT AllocLen = RegistryPath->Length + sizeof(WCHAR);
        gRegistryPath.Buffer = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, AllocLen, PEN_POOL_TAG);
        if (gRegistryPath.Buffer != NULL) {
            gRegistryPath.MaximumLength = AllocLen;
            RtlCopyUnicodeString(&gRegistryPath, RegistryPath);
            gRegistryPath.Buffer[gRegistryPath.Length / sizeof(WCHAR)] = L'\0';
        }
    }

    DriverObject->DriverExtension->AddDevice = PenAddDevice;
    DriverObject->DriverUnload = PenDriverUnload;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = PenInternalIoctl;
    DriverObject->MajorFunction[IRP_MJ_PNP] = PenDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = PenDispatchPower;
    DriverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = PenDispatchSystemControl;

    RtlZeroMemory(&Reg, sizeof(Reg));
    Reg.Revision = HID_REVISION;
    Reg.DriverObject = DriverObject;
    Reg.RegistryPath = RegistryPath;
    Reg.DeviceExtensionSize = sizeof(PEN_DEV_EXT);
    Reg.DevicesArePolled = FALSE;

    Status = HidRegisterMinidriver(&Reg);
    SaveDiagDword(L"DriverEntryStatus", (ULONG)Status);
    return Status;
}
