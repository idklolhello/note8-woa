#include <ntddk.h>
#include <hidport.h>

//
// Samsung S2MPS17 PMIC via SPEEDY (BAR 4: 0x15B50000)
//
#define SPEEDY_FIFO_CTRL                0x004UL
#define SPEEDY_INT_STATUS               0x008UL
#define SPEEDY_CMD                      0x008UL
#define SPEEDY_CTRL                     0x00CUL
#define SPEEDY_INT_EN                   0x010UL
#define SPEEDY_TX_DATA                  0x034UL
#define SPEEDY_RX_DATA                  0x038UL

#define S2MPS17_PMIC_SLAVE              1UL
#define S2MPS17_REG_LDO34               0x5FUL  // tsp_io   1.85V (0xC0 | 0x2E = 0xEE)
#define S2MPS17_REG_LDO35               0x60UL  // tsp_avdd 3.00V (0xC0 | 0x30 = 0xF0)
#define S2MPS17_LDO34_OFF_1V85          0x2EU
#define S2MPS17_LDO35_OFF_3V00          0x30U
#define S2MPS17_LDO34_ON_1V85           0xEEU
#define S2MPS17_LDO35_ON_3V00           0xF0U

//
// SYSREG_PERIC1 USI9 SW_CONF (BAR 1: 0x10821000 + 0x1C)
//
#define USI9_SW_CONF_OFFSET             0x01CUL
#define USI_SW_CONF_I2C0_1              0x00000003UL

//
// PINCTRL_PERIC1 GPE3 (BAR 2: 0x10980000 + 0x120)
//
#define GPE3_CON_OFFSET                 0x120UL
#define GPE3_DAT_OFFSET                 0x124UL
#define GPE3_PUD_OFFSET                 0x128UL

//
// PINCTRL_ALIVE GPA1 + WEINT_GPA1 (either split BARs 0x164B0040/704/904/A04 or full 0x164B0000)
//
#define GPA1_CON_OFF                    0x000UL
#define GPA1_DAT_OFF                    0x004UL
#define GPA1_PUD_OFF                    0x008UL

//
// HSI2C_23 (BAR 0: 0x108E0000)
//
#define HSI2C_CTL                       0x000UL
#define HSI2C_FIFO_CTL                  0x004UL
#define HSI2C_TRAILIG_CTL               0x008UL
#define HSI2C_INT_ENABLE                0x020UL
#define HSI2C_INT_STATUS                0x024UL
#define HSI2C_FIFO_STATUS               0x030UL
#define HSI2C_TX_DATA                   0x034UL
#define HSI2C_RX_DATA                   0x038UL
#define HSI2C_CONF                      0x040UL
#define HSI2C_AUTO_CONF                 0x044UL
#define HSI2C_TIMEOUT                   0x048UL
#define HSI2C_TRANS_STATUS              0x050UL
#define HSI2C_TIMING_FS1                0x060UL
#define HSI2C_TIMING_FS2                0x064UL
#define HSI2C_TIMING_FS3                0x068UL
#define HSI2C_TIMING_SLA                0x06CUL
#define HSI2C_ADDR                      0x070UL

#define HSI2C_MASTER                    (1UL << 3)
#define HSI2C_RXCHON                    (1UL << 6)
#define HSI2C_TXCHON                    (1UL << 7)
#define HSI2C_SW_RST                    (1UL << 31)
#define HSI2C_RXFIFO_EN                 (1UL << 0)
#define HSI2C_TXFIFO_EN                 (1UL << 1)
#define HSI2C_AUTO_MODE                 (1UL << 31)
#define HSI2C_READ_WRITE                (1UL << 16)
#define HSI2C_STOP_AFTER_TRANS          (1UL << 17)
#define HSI2C_MASTER_RUN                (1UL << 31)

#define HSI2C_INT_TRANS_DONE            (1UL << 7)
#define HSI2C_INT_TRANS_ABORT           (1UL << 8)
#define HSI2C_INT_NO_DEV_ACK            (1UL << 9)
#define HSI2C_INT_NO_DEV                (1UL << 10)
#define HSI2C_INT_TIMEOUT               (1UL << 11)
#define HSI2C_INT_ALL                   (HSI2C_INT_TRANS_DONE | HSI2C_INT_TRANS_ABORT | \
                                         HSI2C_INT_NO_DEV_ACK | HSI2C_INT_NO_DEV | HSI2C_INT_TIMEOUT)

#define HSI2C_TRANS_NO_ACK              (1UL << 2)
#define HSI2C_TRANS_NO_DEV              (1UL << 3)
#define HSI2C_TRANS_TIMEOUT             (1UL << 4)

#define HSI2C_TRAILING_COUNT            0x0FUL
#define HSI2C_ASSUMED_IPCLK             200000000UL
#define HSI2C_BUS_HZ                    100000UL
#define HSI2C_TIMEOUT_US                50000UL
#define HSI2C_POLL_STEP_US              10UL

//
// Samsung sec_ts controller (Y761 on Galaxy S8)
//
#define SEC_TS_I2C_ADDR                 0x48U
#define SEC_TS_CMD_SENSE_ON             0x10U
#define SEC_TS_CMD_SENSE_OFF            0x11U
#define SEC_TS_READ_FW_INTEGRITY        0x21U
#define SEC_TS_READ_DEVICE_ID           0x22U
#define SEC_TS_READ_PANEL_INFO          0x23U
#define SEC_TS_CMD_TOUCH_FUNCTIONS      0x30U
#define SEC_TS_READ_BOOT_STATUS         0x55U
#define SEC_TS_READ_ONE_EVENT           0x60U
#define SEC_TS_READ_ALL_EVENT           0x61U
#define SEC_TS_CMD_CLEAR_EVENT_STACK    0x62U
#define SEC_TS_READ_TS_STATUS           0xAFU

#define SEC_TS_EVENT_ID_COORD           0x00U
#define SEC_TS_EVENT_ID_STATUS          0x01U
#define SEC_TS_EVENT_ID_GESTURE         0x02U

#define SEC_TS_COORD_ACTION_NONE        0x00U
#define SEC_TS_COORD_ACTION_PRESS       0x01U
#define SEC_TS_COORD_ACTION_MOVE        0x02U
#define SEC_TS_COORD_ACTION_RELEASE     0x03U

#define SEC_TS_STATUS_ACK               0x02U
#define SEC_TS_ACK_BOOT_COMPLETE        0x00U

#define MAX_TOUCH_CONTACTS              10U
#define REPORT_ID_TOUCH                 0x01U
#define REPORT_ID_MAX_COUNT             0x02U
#define REPORT_QUEUE_CAP                16U
#define TOUCH_LOGICAL_MAX               4095U
#define TOUCH_POOL_TAG                  'hcoT'

//
// HID Report Descriptor for 10-finger Windows Touch Screen (0x0D / 0x04).
// Each finger logical collection is 6 bytes:
//   [0]: Flags (bit0 = Tip Switch, bit1 = Confidence, bits2..7 = padding)
//   [1]: Contact Identifier (0..127)
//   [2..3]: X (0..4095 -> 0..62.7 mm)
//   [4..5]: Y (0..4095 -> 0..128.9 mm)
// Tail of Input Report ID 1:
//   [+0..1]: Scan Time (16-bit, 100 us units)
//   [+2]:    Contact Count (0..10)
// Feature Report ID 2:
//   [0]=2, [1]=10 (Contact Count Maximum)
//
#define FINGER_COLLECTION_BYTES \
    0x05, 0x0D,             /* USAGE_PAGE (Digitizers) */ \
    0x09, 0x22,             /* USAGE (Finger) */ \
    0xA1, 0x02,             /* COLLECTION (Logical) */ \
        0x35, 0x00,         /*   PHYSICAL_MINIMUM (0) */ \
        0x45, 0x00,         /*   PHYSICAL_MAXIMUM (0) */ \
        0x55, 0x00,         /*   UNIT_EXPONENT (0) */ \
        0x65, 0x00,         /*   UNIT (None) */ \
        0x09, 0x42,         /*   USAGE (Tip Switch) */ \
        0x15, 0x00,         /*   LOGICAL_MINIMUM (0) */ \
        0x25, 0x01,         /*   LOGICAL_MAXIMUM (1) */ \
        0x75, 0x01,         /*   REPORT_SIZE (1) */ \
        0x95, 0x01,         /*   REPORT_COUNT (1) */ \
        0x81, 0x02,         /*   INPUT (Data,Var,Abs) */ \
        0x09, 0x47,         /*   USAGE (Confidence) */ \
        0x81, 0x02,         /*   INPUT (Data,Var,Abs) */ \
        0x95, 0x06,         /*   REPORT_COUNT (6) */ \
        0x81, 0x03,         /*   INPUT (Cnst,Var,Abs) */ \
        0x75, 0x08,         /*   REPORT_SIZE (8) */ \
        0x09, 0x51,         /*   USAGE (Contact Identifier) */ \
        0x25, 0x7F,         /*   LOGICAL_MAXIMUM (127) */ \
        0x95, 0x01,         /*   REPORT_COUNT (1) */ \
        0x81, 0x02,         /*   INPUT (Data,Var,Abs) */ \
        0x05, 0x01,         /*   USAGE_PAGE (Generic Desktop) */ \
        0x26, 0xFF, 0x0F,   /*   LOGICAL_MAXIMUM (4095) */ \
        0x75, 0x10,         /*   REPORT_SIZE (16) */ \
        0x55, 0x0E,         /*   UNIT_EXPONENT (-2) ; 0.1 mm */ \
        0x65, 0x11,         /*   UNIT (SI Lin:Distance cm) */ \
        0x09, 0x30,         /*   USAGE (X) */ \
        0x35, 0x00,         /*   PHYSICAL_MINIMUM (0) */ \
        0x46, 0x73, 0x02,   /*   PHYSICAL_MAXIMUM (627) */ \
        0x81, 0x02,         /*   INPUT (Data,Var,Abs) */ \
        0x09, 0x31,         /*   USAGE (Y) */ \
        0x46, 0x09, 0x05,   /*   PHYSICAL_MAXIMUM (1289) */ \
        0x81, 0x02,         /*   INPUT (Data,Var,Abs) */ \
    0xC0                    /* END_COLLECTION */

static const UCHAR gTouchReportDescriptor[] = {
    0x05, 0x0D,             // USAGE_PAGE (Digitizers)
    0x09, 0x04,             // USAGE (Touch Screen)
    0xA1, 0x01,             // COLLECTION (Application)
    0x85, REPORT_ID_TOUCH,  //   REPORT_ID (1)
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    FINGER_COLLECTION_BYTES,
    0x05, 0x0D,                         // USAGE_PAGE (Digitizers)
    0x55, 0x0C,                         // UNIT_EXPONENT (-4) ; 100 us
    0x66, 0x01, 0x10,                   // UNIT (Seconds)
    0x35, 0x00,                         // PHYSICAL_MINIMUM (0)
    0x47, 0xFF, 0xFF, 0x00, 0x00,       // PHYSICAL_MAXIMUM (65535)
    0x15, 0x00,                         // LOGICAL_MINIMUM (0)
    0x27, 0xFF, 0xFF, 0x00, 0x00,       // LOGICAL_MAXIMUM (65535)
    0x75, 0x10,                         // REPORT_SIZE (16)
    0x95, 0x01,                         // REPORT_COUNT (1)
    0x09, 0x56,                         // USAGE (Scan Time)
    0x81, 0x02,                         // INPUT (Data,Var,Abs)
    0x35, 0x00,                         // PHYSICAL_MINIMUM (0)
    0x45, 0x00,                         // PHYSICAL_MAXIMUM (0)
    0x55, 0x00,                         // UNIT_EXPONENT (0)
    0x65, 0x00,                         // UNIT (None)
    0x09, 0x54,                         // USAGE (Contact Count)
    0x15, 0x00,                         // LOGICAL_MINIMUM (0)
    0x25, 0x0A,                         // LOGICAL_MAXIMUM (10)
    0x75, 0x08,                         // REPORT_SIZE (8)
    0x95, 0x01,                         // REPORT_COUNT (1)
    0x81, 0x02,                         // INPUT (Data,Var,Abs)
    0x85, REPORT_ID_MAX_COUNT,          // REPORT_ID (2)
    0x09, 0x55,                         // USAGE (Contact Count Maximum)
    0x15, 0x00,                         // LOGICAL_MINIMUM (0)
    0x25, 0x0A,                         // LOGICAL_MAXIMUM (10)
    0x75, 0x08,                         // REPORT_SIZE (8)
    0x95, 0x01,                         // REPORT_COUNT (1)
    0xB1, 0x02,                         // FEATURE (Data,Var,Abs)
    0xC0                                // END_COLLECTION
};

#pragma pack(push, 1)
typedef struct _TOUCH_CONTACT {
    UCHAR   Flags;      // bit0=TipSwitch, bit1=Confidence
    UCHAR   ContactId;
    USHORT  X;
    USHORT  Y;
} TOUCH_CONTACT;

typedef struct _TOUCH_INPUT_REPORT {
    UCHAR           ReportId;
    TOUCH_CONTACT   Contacts[MAX_TOUCH_CONTACTS];
    USHORT          ScanTime;
    UCHAR           ContactCount;
} TOUCH_INPUT_REPORT;

typedef struct _TOUCH_FEATURE_MAX_COUNT {
    UCHAR   ReportId;
    UCHAR   MaxCount;
} TOUCH_FEATURE_MAX_COUNT;
#pragma pack(pop)

C_ASSERT(sizeof(TOUCH_CONTACT) == 6);
C_ASSERT(sizeof(TOUCH_INPUT_REPORT) == 64);

typedef struct _TOUCH_SLOT {
    BOOLEAN Active;
    BOOLEAN TipDown;
    USHORT  X;
    USHORT  Y;
} TOUCH_SLOT;

typedef enum _WORK_STATE {
    WorkIdle = 0,
    WorkActive = 1,
    WorkRerun = 2
} WORK_STATE;

typedef struct _TOUCH_DEV_EXT {
    PDEVICE_OBJECT      Fdo;

    PUCHAR              Hsi2cBase;
    PUCHAR              SysRegBase;
    PUCHAR              PinctrlPeric1Base;
    PUCHAR              Gpa1Base;
    PUCHAR              WeintGpa1Con;
    PUCHAR              WeintGpa1Mask;
    PUCHAR              WeintGpa1Pend;
    PUCHAR              SpeedyBase;
    PVOID               MappedBars[10];
    SIZE_T              BarLengths[10];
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
    TOUCH_INPUT_REPORT  QueuedReports[REPORT_QUEUE_CAP];
    ULONG               QueueHead;
    ULONG               QueueCount;

    TOUCH_SLOT          Slots[MAX_TOUCH_CONTACTS];

    ULONG               DiagIrqCount;
    ULONG               DiagWdgCount;
    ULONG               DiagWdgTicks;
    ULONG               DiagEventCount;
    ULONG               DiagStatusCount;
    ULONG               DiagCoordCount;
    ULONG               DiagReportCount;
    ULONG               DiagReadIrpCount;
    ULONG               DiagFeatCount;
    ULONG               DiagI2cErrors;
    ULONG               DiagStopCount;
    ULONG               DiagLastEvt;
    ULONG               DiagLastCoord;
    ULONGLONG           DiagLastSyncPc;
    ULONG               DiagLastSavedSig;
    BOOLEAN             DiagDescSaved;
    BOOLEAN             DiagReadSaved;
    BOOLEAN             DiagFeatSaved;
    BOOLEAN             DiagNeedSync;
    UCHAR               DevId[5];
} TOUCH_DEV_EXT, *PTOUCH_DEV_EXT;

static UNICODE_STRING gRegistryPath;

static __inline ULONG
MmioRead32(
    _In_ PUCHAR Base,
    _In_ ULONG Offset
    )
{
    return READ_REGISTER_ULONG((volatile ULONG *)(Base + Offset));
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

static LONG
SpeedyXfer(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ ULONG Slave,
    _In_ ULONG Reg,
    _In_ BOOLEAN Write,
    _In_ UCHAR Val
    )
{
    PUCHAR Base = Ext->SpeedyBase;
    ULONG Try;

    if (Base == NULL) {
        return -1;
    }

    MmioWrite32(Base, SPEEDY_FIFO_CTRL, (1UL << 31));
    KeStallExecutionProcessor(10);
    MmioWrite32(Base, SPEEDY_FIFO_CTRL, (1UL << 8) | 1UL);
    MmioWrite32(Base, SPEEDY_CTRL, Write ? 0x80300011UL : 0x80070301UL);
    MmioWrite32(Base, SPEEDY_INT_EN, 0xFFFFFFFFUL);
    MmioWrite32(
        Base,
        SPEEDY_CMD,
        (1UL << 19) | (Write ? (1UL << 20) : 0UL) |
        ((Slave & 0xFUL) << 15) | ((Reg & 0xFFUL) << 7)
        );
    if (Write) {
        MmioWrite32(Base, SPEEDY_TX_DATA, Val);
    }

    for (Try = 0; Try < 1000; Try++) {
        if ((MmioRead32(Base, SPEEDY_INT_EN) & 1UL) != 0) {
            MmioWrite32(Base, SPEEDY_INT_EN, 0xFFFFFFFFUL);
            return Write ? 0 : (LONG)(MmioRead32(Base, SPEEDY_RX_DATA) & 0xFFUL);
        }
        KeStallExecutionProcessor(10);
    }
    return -1;
}

static BOOLEAN
Hsi2cResetAndInit(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    PUCHAR Base = Ext->Hsi2cBase;
    ULONG Con, Pud;
    ULONG FilterCycles, Temp, Div, ClkCycle, ScLow, ScHigh, DataSetup, DataHold;

    MmioWrite32(Ext->SysRegBase, USI9_SW_CONF_OFFSET, USI_SW_CONF_I2C0_1);

    Con = MmioRead32(Ext->PinctrlPeric1Base, GPE3_CON_OFFSET);
    Con = (Con & ~0xFFUL) | 0x22UL;
    MmioWrite32(Ext->PinctrlPeric1Base, GPE3_CON_OFFSET, Con);

    Pud = MmioRead32(Ext->PinctrlPeric1Base, GPE3_PUD_OFFSET);
    MmioWrite32(Ext->PinctrlPeric1Base, GPE3_PUD_OFFSET, Pud & ~0xFUL);

    MmioWrite32(Base, HSI2C_CTL, HSI2C_SW_RST);
    KeStallExecutionProcessor(100);
    MmioWrite32(Base, HSI2C_CTL, 0);

    MmioWrite32(Base, HSI2C_CONF, 0);
    MmioWrite32(Base, HSI2C_TIMEOUT, 0);

    FilterCycles = (MmioRead32(Base, HSI2C_CONF) >> 16) & 0x7UL;
    Temp = (HSI2C_ASSUMED_IPCLK / HSI2C_BUS_HZ) - (FilterCycles + 3UL) * 2UL;
    Div = Temp / 512UL;
    ClkCycle = (Temp + ((FilterCycles + 3UL) % (Div + 1UL)) * 2UL) / (Div + 1UL) - 2UL;
    ScLow = (ClkCycle * 535UL) / 1000UL;
    if (ScLow > 0xFFUL) {
        ScLow = 0xFFUL;
    }
    ScHigh = ClkCycle - ScLow;
    DataSetup = ScLow / 2UL;
    DataHold = ScLow / 2UL;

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
Hsi2cWaitForTransfer(
    _In_ TOUCH_DEV_EXT *Ext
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
            if (!NT_SUCCESS(Result)) {
                Hsi2cResetAndInit(Ext);
                return Result;
            }
            return STATUS_SUCCESS;
        }
        KeStallExecutionProcessor(HSI2C_POLL_STEP_US);
    }

    Hsi2cResetAndInit(Ext);
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS
Hsi2cTransferBuffer(
    _In_ TOUCH_DEV_EXT *Ext,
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

    if (Data == NULL || Length == 0 || Length > 16 || SlaveAddress > 0x7FU) {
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
SecTsReadBlock(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ UCHAR Reg,
    _Out_writes_bytes_(Length) PUCHAR Buf,
    _In_ ULONG Length
    )
{
    NTSTATUS Status;
    UCHAR Cmd = Reg;

    ExAcquireFastMutex(&Ext->I2cLock);
    Status = Hsi2cTransferBuffer(Ext, SEC_TS_I2C_ADDR, FALSE, FALSE, &Cmd, 1);
    if (NT_SUCCESS(Status)) {
        Status = Hsi2cTransferBuffer(Ext, SEC_TS_I2C_ADDR, TRUE, TRUE, Buf, Length);
    }
    if (!NT_SUCCESS(Status)) {
        Ext->DiagI2cErrors++;
    }
    ExReleaseFastMutex(&Ext->I2cLock);
    return Status;
}

static NTSTATUS
SecTsWriteBlock(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ UCHAR Reg,
    _In_reads_bytes_opt_(Length) const UCHAR *Data,
    _In_ ULONG Length
    )
{
    NTSTATUS Status;
    UCHAR Buf[16];
    ULONG Idx;

    if (Length > 15 || (Length > 0 && Data == NULL)) {
        return STATUS_INVALID_PARAMETER;
    }

    Buf[0] = Reg;
    for (Idx = 0; Idx < Length; Idx++) {
        Buf[1 + Idx] = Data[Idx];
    }

    ExAcquireFastMutex(&Ext->I2cLock);
    Status = Hsi2cTransferBuffer(Ext, SEC_TS_I2C_ADDR, FALSE, TRUE, Buf, 1U + Length);
    if (!NT_SUCCESS(Status)) {
        Ext->DiagI2cErrors++;
    }
    ExReleaseFastMutex(&Ext->I2cLock);
    return Status;
}

static NTSTATUS
SecTsWriteCmd(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ UCHAR Cmd
    )
{
    return SecTsWriteBlock(Ext, Cmd, NULL, 0);
}

static ULONG
TouchReadPackedStatus(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    UCHAR Boot = 0;
    UCHAR Ts[4] = {0};
    UCHAR Fn[2] = {0};

    SecTsReadBlock(Ext, SEC_TS_READ_BOOT_STATUS, &Boot, 1);
    SecTsReadBlock(Ext, SEC_TS_READ_TS_STATUS, Ts, sizeof(Ts));
    SecTsReadBlock(Ext, SEC_TS_CMD_TOUCH_FUNCTIONS, Fn, sizeof(Fn));
    return ((ULONG)Boot) | ((ULONG)Ts[0] << 8) | ((ULONG)Fn[0] << 16) | ((ULONG)Fn[1] << 24);
}

static ULONG
TouchReadGpaState(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    ULONG Dat = MmioRead32(Ext->Gpa1Base, GPA1_DAT_OFF) & 1UL;
    ULONG Pend = MmioRead32(Ext->WeintGpa1Pend, 0) & 1UL;
    ULONG Mask = MmioRead32(Ext->WeintGpa1Mask, 0) & 1UL;
    ULONG WCon = MmioRead32(Ext->WeintGpa1Con, 0) & 0xFUL;
    ULONG GCon = MmioRead32(Ext->Gpa1Base, GPA1_CON_OFF) & 0xFUL;
    return Dat | (Pend << 4) | (Mask << 8) | (WCon << 12) | (GCon << 16);
}

static BOOLEAN
SecTsWaitForReady(
    _In_ TOUCH_DEV_EXT *Ext,
    _Out_ PULONG OutBootEvt,
    _Out_ PULONG OutTries
    )
{
    UCHAR Evt[8];
    ULONG Try;

    *OutBootEvt = 0;
    *OutTries = 0;

    for (Try = 1; Try <= 80; Try++) {
        NTSTATUS Status;
        RtlZeroMemory(Evt, sizeof(Evt));
        Status = SecTsReadBlock(Ext, SEC_TS_READ_ONE_EVENT, Evt, sizeof(Evt));
        if (NT_SUCCESS(Status) && Evt[0] != 0) {
            ULONG Packed = ((ULONG)Evt[0]) | ((ULONG)Evt[1] << 8) |
                           ((ULONG)Evt[2] << 16) | ((ULONG)Evt[3] << 24);
            *OutBootEvt = Packed;
            if ((Evt[0] & 0x03U) == SEC_TS_EVENT_ID_STATUS &&
                (((Evt[0] >> 2) & 0x0FU) == SEC_TS_STATUS_ACK) &&
                Evt[1] == SEC_TS_ACK_BOOT_COMPLETE) {
                *OutTries = Try;
                return TRUE;
            }
        }
        SleepMilliseconds(20);
    }

    *OutTries = 80;
    return FALSE;
}

static DRIVER_CANCEL TouchReadIrpCancel;
static VOID
TouchReadIrpCancel(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)HidExt->MiniDeviceExtension;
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
TouchSubmitReport(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ const TOUCH_INPUT_REPORT *Report
    )
{
    KIRQL OldIrql;
    PIRP IrpToComplete = NULL;

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    while (!IsListEmpty(&Ext->PendingReadIrps)) {
        PLIST_ENTRY Entry = RemoveHeadList(&Ext->PendingReadIrps);
        PIRP Irp = CONTAINING_RECORD(Entry, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(Irp, NULL) == NULL) {
            // Cancel routine will soon run or is running; keep entry valid for RemoveEntryList.
            InitializeListHead(&Irp->Tail.Overlay.ListEntry);
            continue;
        }
        IrpToComplete = Irp;
        break;
    }

    if (IrpToComplete == NULL) {
        ULONG Tail = (Ext->QueueHead + Ext->QueueCount) % REPORT_QUEUE_CAP;
        if (Ext->QueueCount == REPORT_QUEUE_CAP) {
            Ext->QueueHead = (Ext->QueueHead + 1U) % REPORT_QUEUE_CAP;
            Ext->QueueCount--;
        }
        RtlCopyMemory(&Ext->QueuedReports[Tail], Report, sizeof(*Report));
        Ext->QueueCount++;
    }
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    if (IrpToComplete != NULL) {
        PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(IrpToComplete);
        ULONG OutLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
        if (IrpToComplete->UserBuffer != NULL && OutLen >= sizeof(*Report)) {
            RtlCopyMemory(IrpToComplete->UserBuffer, Report, sizeof(*Report));
            IrpToComplete->IoStatus.Status = STATUS_SUCCESS;
            IrpToComplete->IoStatus.Information = sizeof(*Report);
        } else {
            IrpToComplete->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            IrpToComplete->IoStatus.Information = 0;
        }
        Ext->DiagReportCount++;
        IoCompleteRequest(IrpToComplete, IO_NO_INCREMENT);
    }
}

static VOID
TouchEmitSnapshot(
    _In_ TOUCH_DEV_EXT *Ext,
    _Inout_ PULONG ReleaseMask
    )
{
    TOUCH_INPUT_REPORT Report;
    ULONG Idx;
    UCHAR Count = 0;
    LARGE_INTEGER Freq;
    LARGE_INTEGER Pc = KeQueryPerformanceCounter(&Freq);
    ULONGLONG Units100Us = (Freq.QuadPart != 0) ? ((ULONGLONG)Pc.QuadPart * 10000ULL) / (ULONGLONG)Freq.QuadPart : 0ULL;

    RtlZeroMemory(&Report, sizeof(Report));
    Report.ReportId = REPORT_ID_TOUCH;
    Report.ScanTime = (USHORT)(Units100Us & 0xFFFFULL);

    for (Idx = 0; Idx < MAX_TOUCH_CONTACTS; Idx++) {
        if (Ext->Slots[Idx].Active) {
            Report.Contacts[Count].Flags = (Ext->Slots[Idx].TipDown ? 0x01U : 0x00U) | 0x02U;
            Report.Contacts[Count].ContactId = (UCHAR)Idx;
            Report.Contacts[Count].X = Ext->Slots[Idx].X;
            Report.Contacts[Count].Y = Ext->Slots[Idx].Y;
            Count++;

            if (((*ReleaseMask) & (1UL << Idx)) != 0) {
                Ext->Slots[Idx].Active = FALSE;
                Ext->Slots[Idx].TipDown = FALSE;
            }
        }
    }

    *ReleaseMask = 0;
    if (Count == 0) {
        return;
    }
    Report.ContactCount = Count;
    TouchSubmitReport(Ext, &Report);
}

static VOID
TouchDrainEvents(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    UCHAR Evt[8];
    ULONG Iter;
    ULONG PendingMask = 0;
    ULONG ReleaseMask = 0;
    BOOLEAN Dirty = FALSE;

    if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0 || !Ext->HwReady) {
        return;
    }

    for (Iter = 0; Iter < 48; Iter++) {
        NTSTATUS Status;
        ULONG Tid;
        UCHAR Action;
        ULONG Packed;

        if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
            break;
        }

        RtlZeroMemory(Evt, sizeof(Evt));
        Status = SecTsReadBlock(Ext, SEC_TS_READ_ONE_EVENT, Evt, sizeof(Evt));
        if (!NT_SUCCESS(Status) || Evt[0] == 0) {
            break;
        }

        Ext->DiagEventCount++;
        Packed = ((ULONG)Evt[0]) | ((ULONG)Evt[1] << 8) | ((ULONG)Evt[2] << 16) | ((ULONG)Evt[3] << 24);
        Ext->DiagLastEvt = Packed;

        Action = (Evt[0] >> 6) & 0x03U;
        {
            ULONG Tid1Based = ((ULONG)Evt[0] >> 2) & 0x0FUL;
            UCHAR Eid = Evt[0] & 0x03U;

            if (Eid != SEC_TS_EVENT_ID_COORD) {
                Ext->DiagStatusCount++;
                continue;
            }

            if (Tid1Based >= 1UL && (Tid1Based - 1UL) < MAX_TOUCH_CONTACTS &&
                (Action == SEC_TS_COORD_ACTION_PRESS ||
                 Action == SEC_TS_COORD_ACTION_MOVE ||
                 Action == SEC_TS_COORD_ACTION_RELEASE)) {
                USHORT X = (USHORT)((((ULONG)Evt[1]) << 4) | (((ULONG)Evt[3] >> 4) & 0x0FUL));
                USHORT Y = (USHORT)((((ULONG)Evt[2]) << 4) | ((ULONG)Evt[3] & 0x0FUL));

                Tid = Tid1Based - 1UL;
                Ext->DiagCoordCount++;
                Ext->DiagLastCoord = Packed;

                if (X > TOUCH_LOGICAL_MAX) {
                    X = TOUCH_LOGICAL_MAX;
                }
                if (Y > TOUCH_LOGICAL_MAX) {
                    Y = TOUCH_LOGICAL_MAX;
                }

                // Avoid overwriting an uncommitted update for the same finger in one batch.
                if (Dirty && ((PendingMask & (1UL << Tid)) != 0)) {
                    TouchEmitSnapshot(Ext, &ReleaseMask);
                    PendingMask = 0;
                    Dirty = FALSE;
                }

                if (Action == SEC_TS_COORD_ACTION_PRESS || Action == SEC_TS_COORD_ACTION_MOVE) {
                    Ext->Slots[Tid].Active = TRUE;
                    Ext->Slots[Tid].TipDown = TRUE;
                    Ext->Slots[Tid].X = X;
                    Ext->Slots[Tid].Y = Y;
                    PendingMask |= (1UL << Tid);
                    Dirty = TRUE;
                } else {
                    Ext->Slots[Tid].Active = TRUE;
                    Ext->Slots[Tid].TipDown = FALSE;
                    Ext->Slots[Tid].X = X;
                    Ext->Slots[Tid].Y = Y;
                    PendingMask |= (1UL << Tid);
                    ReleaseMask |= (1UL << Tid);
                    Dirty = TRUE;
                }
            }
        }
    }

    if (Dirty) {
        TouchEmitSnapshot(Ext, &ReleaseMask);
    }
}

static ULONG
TouchDiagSignature(
    _In_ const TOUCH_DEV_EXT *Ext
    )
{
    return Ext->DiagIrqCount ^
           (Ext->DiagWdgCount << 6) ^
           (Ext->DiagEventCount << 12) ^
           (Ext->DiagCoordCount << 18) ^
           (Ext->DiagReportCount << 24) ^
           (Ext->DiagReadIrpCount << 28) ^
           (Ext->DiagI2cErrors << 3) ^
           (Ext->DiagFeatCount << 15);
}

static IO_WORKITEM_ROUTINE TouchWorkItemRoutine;
static VOID
TouchWorkItemRoutine(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context
    )
{
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)Context;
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
        TouchDrainEvents(Ext);

        Pc = KeQueryPerformanceCounter(&Freq);
        Periodic = (Freq.QuadPart != 0 && ((ULONGLONG)Pc.QuadPart - Ext->DiagLastSyncPc) >= (ULONGLONG)Freq.QuadPart);
        Sig = TouchDiagSignature(Ext);
        if (ForceSync || (Sig != Ext->DiagLastSavedSig && (Periodic || Ext->DiagLastSavedSig == 0 || Ext->DiagCoordCount == 1))) {
            Ext->DiagLastSyncPc = (ULONGLONG)Pc.QuadPart;
            Ext->DiagLastSavedSig = Sig;
            SaveDiagDword(L"StatsIrq", Ext->DiagIrqCount);
            SaveDiagDword(L"StatsWdg", Ext->DiagWdgCount);
            SaveDiagDword(L"StatsI2cErr", Ext->DiagI2cErrors);
            SaveDiagDword(L"StatsEvt", Ext->DiagEventCount);
            SaveDiagDword(L"StatsStatus", Ext->DiagStatusCount);
            SaveDiagDword(L"StatsCoord", Ext->DiagCoordCount);
            SaveDiagDword(L"StatsRep", Ext->DiagReportCount);
            SaveDiagDword(L"StatsReadIrp", Ext->DiagReadIrpCount);
            SaveDiagDword(L"StatsFeat", Ext->DiagFeatCount);
            SaveDiagDword(L"StatsLastEvt", Ext->DiagLastEvt);
            SaveDiagDword(L"StatsLastCoord", Ext->DiagLastCoord);
            SaveDiagDword(L"GpaState", TouchReadGpaState(Ext));
            if (ForceSync) {
                SaveDiagDword(L"LiveTsStatus", TouchReadPackedStatus(Ext));
            }
        }

        KeAcquireSpinLock(&Ext->WorkStateLock, &OldIrql);
        if (Ext->WorkState == WorkRerun && InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
            Ext->WorkState = WorkActive;
            KeReleaseSpinLock(&Ext->WorkStateLock, OldIrql);
            continue;
        }

        Ext->WorkState = WorkIdle;
        if (Ext->HwReady && Ext->WeintGpa1Pend != NULL && Ext->WeintGpa1Mask != NULL &&
            InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
            ULONG Mask;
            MmioWrite32(Ext->WeintGpa1Pend, 0, 1UL);
            Mask = MmioRead32(Ext->WeintGpa1Mask, 0);
            MmioWrite32(Ext->WeintGpa1Mask, 0, Mask & ~1UL);
        }
        KeSetEvent(&Ext->WorkIdleEvent, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&Ext->WorkStateLock, OldIrql);
        break;
    }
}

static VOID
TouchScheduleWorkAtDpc(
    _In_ TOUCH_DEV_EXT *Ext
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
        IoQueueWorkItem(Ext->WorkItem, TouchWorkItemRoutine, DelayedWorkQueue, Ext);
    }
}

static KDEFERRED_ROUTINE TouchIsrDpc;
static VOID
TouchIsrDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
    )
{
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (Ext != NULL) {
        TouchScheduleWorkAtDpc(Ext);
    }
}

static KDEFERRED_ROUTINE TouchWatchdogDpc;
static VOID
TouchWatchdogDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
    )
{
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (Ext == NULL || InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0 || !Ext->HwReady) {
        return;
    }

    Ext->DiagWdgTicks++;

    if ((MmioRead32(Ext->Gpa1Base, GPA1_DAT_OFF) & 1UL) == 0) {
        Ext->DiagWdgCount++;
        TouchScheduleWorkAtDpc(Ext);
    } else if ((Ext->DiagWdgTicks <= 600 && (Ext->DiagWdgTicks % 40) == 0) ||
               ((Ext->DiagWdgTicks % 200) == 0 && TouchDiagSignature(Ext) != Ext->DiagLastSavedSig)) {
        Ext->DiagNeedSync = TRUE;
        TouchScheduleWorkAtDpc(Ext);
    }
}

static KSERVICE_ROUTINE TouchIsr;
static BOOLEAN
TouchIsr(
    _In_ PKINTERRUPT Interrupt,
    _In_ PVOID ServiceContext
    )
{
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)ServiceContext;
    ULONG Pend, Dat, Mask;

    UNREFERENCED_PARAMETER(Interrupt);

    if (Ext == NULL || Ext->Gpa1Base == NULL || Ext->WeintGpa1Pend == NULL || Ext->WeintGpa1Mask == NULL ||
        InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0) {
        return FALSE;
    }

    Pend = MmioRead32(Ext->WeintGpa1Pend, 0);
    Dat = MmioRead32(Ext->Gpa1Base, GPA1_DAT_OFF);
    if ((Pend & 1UL) == 0 && (Dat & 1UL) != 0) {
        return FALSE;
    }

    Mask = MmioRead32(Ext->WeintGpa1Mask, 0);
    MmioWrite32(Ext->WeintGpa1Mask, 0, Mask | 1UL);
    MmioWrite32(Ext->WeintGpa1Pend, 0, 1UL);
    KeMemoryBarrier();

    if (!Ext->HwReady) {
        return TRUE;
    }

    Ext->DiagIrqCount++;
    KeInsertQueueDpc(&Ext->IsrDpc, NULL, NULL);
    return TRUE;
}

static NTSTATUS
TouchHwStart(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    UCHAR Buf[12];
    UCHAR Fn[2];
    NTSTATUS Status = STATUS_SUCCESS;
    NTSTATUS FnWriteStatus = STATUS_SUCCESS;
    ULONG Try;
    ULONG GpaCon, GpaPud, WCon, WMask;
    ULONG BootEvt = 0, BootTries = 0;
    BOOLEAN BootReady;
    LARGE_INTEGER DueTime;

    WMask = MmioRead32(Ext->WeintGpa1Mask, 0);
    MmioWrite32(Ext->WeintGpa1Mask, 0, WMask | 1UL);

    // Clean power-on reset so sec_ts runs its full MCU startup sequence.
    SpeedyXfer(Ext, S2MPS17_PMIC_SLAVE, S2MPS17_REG_LDO34, TRUE, S2MPS17_LDO34_OFF_1V85);
    SpeedyXfer(Ext, S2MPS17_PMIC_SLAVE, S2MPS17_REG_LDO35, TRUE, S2MPS17_LDO35_OFF_3V00);
    SleepMilliseconds(20);
    SpeedyXfer(Ext, S2MPS17_PMIC_SLAVE, S2MPS17_REG_LDO35, TRUE, S2MPS17_LDO35_ON_3V00);
    SleepMilliseconds(2);
    SpeedyXfer(Ext, S2MPS17_PMIC_SLAVE, S2MPS17_REG_LDO34, TRUE, S2MPS17_LDO34_ON_1V85);
    SleepMilliseconds(70);

    if (!Hsi2cResetAndInit(Ext)) {
        SaveDiagDword(L"InitStage", 0xE001UL);
        return STATUS_DEVICE_HARDWARE_ERROR;
    }

    BootReady = SecTsWaitForReady(Ext, &BootEvt, &BootTries);
    SaveDiagDword(L"BootReady", BootReady ? 1UL : 0UL);
    SaveDiagDword(L"BootEvt", BootEvt);
    SaveDiagDword(L"BootTries", BootTries);

    for (Try = 0; Try < 3; Try++) {
        RtlZeroMemory(Ext->DevId, sizeof(Ext->DevId));
        Status = SecTsReadBlock(Ext, SEC_TS_READ_DEVICE_ID, Ext->DevId, sizeof(Ext->DevId));
        if (NT_SUCCESS(Status)) {
            break;
        }
        SleepMilliseconds(20);
    }
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"InitStage", 0xE002UL);
        return Status;
    }

    SaveDiagDword(
        L"DevId",
        ((ULONG)Ext->DevId[0]) |
        ((ULONG)Ext->DevId[1] << 8) |
        ((ULONG)Ext->DevId[2] << 16) |
        ((ULONG)Ext->DevId[3] << 24)
        );

    RtlZeroMemory(Buf, sizeof(Buf));
    if (NT_SUCCESS(SecTsReadBlock(Ext, SEC_TS_READ_PANEL_INFO, Buf, 11))) {
        ULONG PanelPacked = ((ULONG)Buf[0] << 24) | ((ULONG)Buf[1] << 16) |
                            ((ULONG)Buf[2] << 8) | (ULONG)Buf[3];
        SaveDiagDword(L"PanelRes", PanelPacked);
    }

    // Mirror stock sec_ts_probe/sec_ts_start_device: ensure mutual+palm+wet enabled (0x61).
    RtlZeroMemory(Fn, sizeof(Fn));
    if (NT_SUCCESS(SecTsReadBlock(Ext, SEC_TS_CMD_TOUCH_FUNCTIONS, Fn, sizeof(Fn)))) {
        SaveDiagDword(L"PreTouchFn", ((ULONG)Fn[0]) | ((ULONG)Fn[1] << 8));
    }
    Fn[0] |= 0x61U;
    FnWriteStatus = SecTsWriteBlock(Ext, SEC_TS_CMD_TOUCH_FUNCTIONS, Fn, sizeof(Fn));
    SaveDiagDword(L"TouchFnWriteStatus", (ULONG)FnWriteStatus);
    SleepMilliseconds(20);

    SecTsWriteCmd(Ext, SEC_TS_CMD_CLEAR_EVENT_STACK);
    SleepMilliseconds(20);
    Status = SecTsWriteCmd(Ext, SEC_TS_CMD_SENSE_ON);
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"InitStage", 0xE003UL);
        return Status;
    }
    SleepMilliseconds(20);

    // Drain any pre-existing startup/ACK events before unmasking EINT.
    for (Try = 0; Try < 16; Try++) {
        RtlZeroMemory(Buf, 8);
        if (!NT_SUCCESS(SecTsReadBlock(Ext, SEC_TS_READ_ONE_EVENT, Buf, 8)) || Buf[0] == 0) {
            break;
        }
    }

    SaveDiagDword(L"HwStatus", TouchReadPackedStatus(Ext));

    // Configure Level-Low trigger on GPA1[0] EINT mux and clear pending before unmask.
    GpaPud = MmioRead32(Ext->Gpa1Base, GPA1_PUD_OFF);
    MmioWrite32(Ext->Gpa1Base, GPA1_PUD_OFF, GpaPud & ~0x3UL);

    WCon = MmioRead32(Ext->WeintGpa1Con, 0);
    MmioWrite32(Ext->WeintGpa1Con, 0, WCon & ~0xFUL);

    GpaCon = MmioRead32(Ext->Gpa1Base, GPA1_CON_OFF);
    MmioWrite32(Ext->Gpa1Base, GPA1_CON_OFF, (GpaCon & ~0xFUL) | 0xFUL);

    MmioWrite32(Ext->WeintGpa1Pend, 0, 1UL);
    KeMemoryBarrier();

    Ext->HwReady = TRUE;
    MmioWrite32(Ext->WeintGpa1Mask, 0, (WMask & ~1UL));
    SaveDiagDword(L"ArmGpaState", TouchReadGpaState(Ext));

    DueTime.QuadPart = -500000LL; // 50 ms watchdog + fallback diagnostic sync
    KeSetTimerEx(&Ext->WatchdogTimer, DueTime, 50, &Ext->WatchdogDpc);

    SaveDiagDword(L"InitStage", 0x1000UL);
    return STATUS_SUCCESS;
}

static VOID
TouchHwStop(
    _In_ TOUCH_DEV_EXT *Ext
    )
{
    KIRQL OldIrql;
    ULONG Idx;

    Ext->DiagStopCount++;
    SaveDiagDword(L"StatsStop", Ext->DiagStopCount);

    InterlockedExchange(&Ext->Stopping, 1);
    KeCancelTimer(&Ext->WatchdogTimer);

    if (Ext->WeintGpa1Mask != NULL && Ext->WeintGpa1Pend != NULL) {
        ULONG WMask = MmioRead32(Ext->WeintGpa1Mask, 0);
        MmioWrite32(Ext->WeintGpa1Mask, 0, WMask | 1UL);
        MmioWrite32(Ext->WeintGpa1Pend, 0, 1UL);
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

    if (Ext->HwReady && Ext->Hsi2cBase != NULL) {
        SecTsWriteCmd(Ext, SEC_TS_CMD_SENSE_OFF);
    }
    Ext->HwReady = FALSE;

    // Cancel any waiting HID read IRPs.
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
    Ext->PinctrlPeric1Base = NULL;
    Ext->Gpa1Base = NULL;
    Ext->WeintGpa1Con = NULL;
    Ext->WeintGpa1Mask = NULL;
    Ext->WeintGpa1Pend = NULL;
    Ext->SpeedyBase = NULL;
}

static IO_COMPLETION_ROUTINE TouchSyncCompletion;
static NTSTATUS
TouchSyncCompletion(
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
TouchForwardAndWait(
    _In_ PDEVICE_OBJECT NextDeviceObject,
    _In_ PIRP Irp
    )
{
    KEVENT Event;
    NTSTATUS Status;

    KeInitializeEvent(&Event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, TouchSyncCompletion, &Event, TRUE, TRUE, TRUE);
    Status = IoCallDriver(NextDeviceObject, Irp);
    if (Status == STATUS_PENDING) {
        KeWaitForSingleObject(&Event, Executive, KernelMode, FALSE, NULL);
        Status = Irp->IoStatus.Status;
    }
    return Status;
}

static NTSTATUS
TouchStartDevice(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)HidExt->MiniDeviceExtension;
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
        if (Desc->Type == CmResourceTypeMemory && Ext->BarCount < 10) {
            PVOID Mapped = MmMapIoSpaceEx(
                Desc->u.Memory.Start,
                Desc->u.Memory.Length,
                PAGE_READWRITE | PAGE_NOCACHE
                );
            if (Mapped == NULL) {
                TouchHwStop(Ext);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            Ext->MappedBars[Ext->BarCount] = Mapped;
            Ext->BarLengths[Ext->BarCount] = Desc->u.Memory.Length;
            Ext->BarCount++;
            MemIndex++;
            switch (Desc->u.Memory.Start.QuadPart) {
                case 0x108E0000ULL: Ext->Hsi2cBase = (PUCHAR)Mapped; break;
                case 0x10821000ULL: Ext->SysRegBase = (PUCHAR)Mapped; break;
                case 0x10980000ULL: Ext->PinctrlPeric1Base = (PUCHAR)Mapped; break;
                case 0x164B0000ULL:
                    Ext->Gpa1Base = (PUCHAR)Mapped + 0x040UL;
                    Ext->WeintGpa1Con = (PUCHAR)Mapped + 0x704UL;
                    Ext->WeintGpa1Mask = (PUCHAR)Mapped + 0x904UL;
                    Ext->WeintGpa1Pend = (PUCHAR)Mapped + 0xA04UL;
                    break;
                case 0x164B0040ULL: Ext->Gpa1Base = (PUCHAR)Mapped; break;
                case 0x164B0704ULL: Ext->WeintGpa1Con = (PUCHAR)Mapped; break;
                case 0x164B0904ULL: Ext->WeintGpa1Mask = (PUCHAR)Mapped; break;
                case 0x164B0A04ULL: Ext->WeintGpa1Pend = (PUCHAR)Mapped; break;
                case 0x15B50000ULL: Ext->SpeedyBase = (PUCHAR)Mapped; break;
            }
        } else if (Desc->Type == CmResourceTypeInterrupt && IntDesc == NULL) {
            IntDesc = Desc;
        }
    }

    if (Ext->Hsi2cBase == NULL || Ext->SysRegBase == NULL ||
        Ext->PinctrlPeric1Base == NULL || Ext->Gpa1Base == NULL ||
        Ext->WeintGpa1Con == NULL || Ext->WeintGpa1Mask == NULL ||
        Ext->WeintGpa1Pend == NULL || Ext->SpeedyBase == NULL ||
        IntDesc == NULL) {
        SaveDiagDword(L"InitStage", 0xE010UL | MemIndex);
        TouchHwStop(Ext);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    RtlZeroMemory(&ConnParams, sizeof(ConnParams));
    ConnParams.Version = CONNECT_FULLY_SPECIFIED;
    ConnParams.FullySpecified.PhysicalDeviceObject = HidExt->PhysicalDeviceObject;
    ConnParams.FullySpecified.InterruptObject = &Ext->InterruptObject;
    ConnParams.FullySpecified.ServiceRoutine = TouchIsr;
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
        ConnParams.LineBased.ServiceRoutine = TouchIsr;
        ConnParams.LineBased.ServiceContext = Ext;
        ConnParams.LineBased.SpinLock = NULL;
        ConnParams.LineBased.SynchronizeIrql = 0;
        ConnParams.LineBased.FloatingSave = FALSE;
        Status = IoConnectInterruptEx(&ConnParams);
    }
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"InitStage", 0xE020UL);
        SaveDiagDword(L"IrqConnectStatus", (ULONG)Status);
        TouchHwStop(Ext);
        return Status;
    }
    Ext->InterruptConnectVersion = ConnParams.Version;

    Status = TouchHwStart(Ext);
    if (!NT_SUCCESS(Status)) {
        SaveDiagDword(L"StartStatus", (ULONG)Status);
        TouchHwStop(Ext);
        return Status;
    }

    SaveDiagDword(L"StartStatus", 0);
    return STATUS_SUCCESS;
}

static DRIVER_ADD_DEVICE TouchAddDevice;
static NTSTATUS
TouchAddDevice(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PDEVICE_OBJECT FunctionalDeviceObject
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)FunctionalDeviceObject->DeviceExtension;
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)HidExt->MiniDeviceExtension;

    UNREFERENCED_PARAMETER(DriverObject);

    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->Fdo = FunctionalDeviceObject;
    ExInitializeFastMutex(&Ext->I2cLock);
    KeInitializeSpinLock(&Ext->ReportLock);
    KeInitializeSpinLock(&Ext->WorkStateLock);
    InitializeListHead(&Ext->PendingReadIrps);
    KeInitializeDpc(&Ext->IsrDpc, TouchIsrDpc, Ext);
    KeInitializeTimer(&Ext->WatchdogTimer);
    KeInitializeDpc(&Ext->WatchdogDpc, TouchWatchdogDpc, Ext);
    KeInitializeEvent(&Ext->WorkIdleEvent, NotificationEvent, TRUE);
    Ext->WorkItem = IoAllocateWorkItem(FunctionalDeviceObject);
    if (Ext->WorkItem == NULL) {
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    FunctionalDeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static DRIVER_DISPATCH TouchDispatchPnp;
static NTSTATUS
TouchDispatchPnp(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)HidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS Status;

    switch (IrpSp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            Status = TouchForwardAndWait(HidExt->NextDeviceObject, Irp);
            if (NT_SUCCESS(Status)) {
                Status = TouchStartDevice(Fdo, Irp);
            }
            Irp->IoStatus.Status = Status;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return Status;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            TouchHwStop(Ext);
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(HidExt->NextDeviceObject, Irp);

        case IRP_MN_REMOVE_DEVICE:
            TouchHwStop(Ext);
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

static DRIVER_DISPATCH TouchDispatchPower;
static NTSTATUS
TouchDispatchPower(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(HidExt->NextDeviceObject, Irp);
}

static DRIVER_DISPATCH TouchDispatchSystemControl;
static NTSTATUS
TouchDispatchSystemControl(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(HidExt->NextDeviceObject, Irp);
}

static NTSTATUS
TouchHandleReadReport(
    _In_ TOUCH_DEV_EXT *Ext,
    _In_ PIRP Irp,
    _In_ PIO_STACK_LOCATION IrpSp
    )
{
    ULONG OutLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
    KIRQL OldIrql;
    TOUCH_INPUT_REPORT BufferedReport;
    BOOLEAN HaveBuffered = FALSE;

    if (Irp->UserBuffer == NULL || OutLen < sizeof(TOUCH_INPUT_REPORT)) {
        Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_BUFFER_TOO_SMALL;
    }

    Ext->DiagReadIrpCount++;
    if (!Ext->DiagReadSaved) {
        Ext->DiagReadSaved = TRUE;
        SaveDiagDword(L"ReadReportSeen", 1);
    }

    KeAcquireSpinLock(&Ext->ReportLock, &OldIrql);
    if (Ext->QueueCount > 0) {
        RtlCopyMemory(&BufferedReport, &Ext->QueuedReports[Ext->QueueHead], sizeof(BufferedReport));
        Ext->QueueHead = (Ext->QueueHead + 1U) % REPORT_QUEUE_CAP;
        Ext->QueueCount--;
        HaveBuffered = TRUE;
    } else if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
        IoMarkIrpPending(Irp);
        IoSetCancelRoutine(Irp, TouchReadIrpCancel);
        if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL) != NULL) {
            KeReleaseSpinLock(&Ext->ReportLock, OldIrql);
            Irp->IoStatus.Status = STATUS_CANCELLED;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_CANCELLED;
        }
        InsertTailList(&Ext->PendingReadIrps, &Irp->Tail.Overlay.ListEntry);
        KeReleaseSpinLock(&Ext->ReportLock, OldIrql);
        return STATUS_PENDING;
    }
    KeReleaseSpinLock(&Ext->ReportLock, OldIrql);

    if (HaveBuffered) {
        RtlCopyMemory(Irp->UserBuffer, &BufferedReport, sizeof(BufferedReport));
        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = sizeof(BufferedReport);
        Ext->DiagReportCount++;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    Irp->IoStatus.Status = STATUS_DELETE_PENDING;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_DELETE_PENDING;
}

static DRIVER_DISPATCH TouchInternalIoctl;
static NTSTATUS
TouchInternalIoctl(
    _In_ PDEVICE_OBJECT Fdo,
    _In_ PIRP Irp
    )
{
    PHID_DEVICE_EXTENSION HidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    TOUCH_DEV_EXT *Ext = (TOUCH_DEV_EXT *)HidExt->MiniDeviceExtension;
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
            Desc.DescriptorList[0].wReportLength = sizeof(gTouchReportDescriptor);
            RtlCopyMemory(Irp->UserBuffer, &Desc, sizeof(Desc));
            BytesWritten = sizeof(Desc);
            break;
        }

        case IOCTL_HID_GET_REPORT_DESCRIPTOR:
            if (Irp->UserBuffer == NULL || OutLen < sizeof(gTouchReportDescriptor)) {
                Status = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlCopyMemory(Irp->UserBuffer, gTouchReportDescriptor, sizeof(gTouchReportDescriptor));
            BytesWritten = sizeof(gTouchReportDescriptor);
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
            Attrs.ProductID = 0x7610;
            Attrs.VersionNumber = 0x0100;
            RtlCopyMemory(Irp->UserBuffer, &Attrs, sizeof(Attrs));
            BytesWritten = sizeof(Attrs);
            break;
        }

        case IOCTL_HID_READ_REPORT:
            return TouchHandleReadReport(Ext, Irp, IrpSp);

        case IOCTL_HID_GET_FEATURE:
        {
            PHID_XFER_PACKET Packet = (PHID_XFER_PACKET)Irp->UserBuffer;
            Ext->DiagFeatCount++;
            if (Packet == NULL) {
                Status = STATUS_INVALID_PARAMETER;
                break;
            }
            if (!Ext->DiagFeatSaved) {
                Ext->DiagFeatSaved = TRUE;
                SaveDiagDword(L"FeatureSeen", (ULONG)Packet->reportId);
            }
            if (Packet->reportId == REPORT_ID_MAX_COUNT) {
                if (Packet->reportBuffer == NULL ||
                    Packet->reportBufferLen < sizeof(TOUCH_FEATURE_MAX_COUNT)) {
                    Status = STATUS_BUFFER_TOO_SMALL;
                    break;
                }
                ((TOUCH_FEATURE_MAX_COUNT *)Packet->reportBuffer)->ReportId = REPORT_ID_MAX_COUNT;
                ((TOUCH_FEATURE_MAX_COUNT *)Packet->reportBuffer)->MaxCount = MAX_TOUCH_CONTACTS;
                BytesWritten = sizeof(TOUCH_FEATURE_MAX_COUNT);
            } else {
                Status = STATUS_NOT_SUPPORTED;
            }
            break;
        }

        case IOCTL_HID_GET_STRING:
        {
            USHORT StringId = (USHORT)((ULONG_PTR)IrpSp->Parameters.DeviceIoControl.Type3InputBuffer & 0xFFFFUL);
            PCWSTR Str = NULL;
            ULONG StrBytes = 0;
            switch (StringId) {
                case HID_STRING_ID_IMANUFACTURER: Str = L"Samsung"; break;
                case HID_STRING_ID_IPRODUCT:      Str = L"Samsung Y761 Touchscreen"; break;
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

static DRIVER_UNLOAD TouchDriverUnload;
static VOID
TouchDriverUnload(
    _In_ PDRIVER_OBJECT DriverObject
    )
{
    UNREFERENCED_PARAMETER(DriverObject);
    if (gRegistryPath.Buffer != NULL) {
        ExFreePoolWithTag(gRegistryPath.Buffer, TOUCH_POOL_TAG);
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
        gRegistryPath.Buffer = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, AllocLen, TOUCH_POOL_TAG);
        if (gRegistryPath.Buffer != NULL) {
            gRegistryPath.MaximumLength = AllocLen;
            RtlCopyUnicodeString(&gRegistryPath, RegistryPath);
            gRegistryPath.Buffer[gRegistryPath.Length / sizeof(WCHAR)] = L'\0';
        }
    }

    DriverObject->DriverExtension->AddDevice = TouchAddDevice;
    DriverObject->DriverUnload = TouchDriverUnload;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = TouchInternalIoctl;
    DriverObject->MajorFunction[IRP_MJ_PNP] = TouchDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = TouchDispatchPower;
    DriverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = TouchDispatchSystemControl;

    RtlZeroMemory(&Reg, sizeof(Reg));
    Reg.Revision = HID_REVISION;
    Reg.DriverObject = DriverObject;
    Reg.RegistryPath = RegistryPath;
    Reg.DeviceExtensionSize = sizeof(TOUCH_DEV_EXT);
    Reg.DevicesArePolled = FALSE;

    Status = HidRegisterMinidriver(&Reg);
    SaveDiagDword(L"DriverEntryStatus", (ULONG)Status);
    return Status;
}
