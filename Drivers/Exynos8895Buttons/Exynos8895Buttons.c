#include <ntddk.h>
#include <hidport.h>

#define BTNS_POOL_TAG 'ntBE'
#define BTNS_REPORT_QUEUE_CAP 32U
#define BTNS_POLL_MS 15

#define GPIO_CON_OFF 0x00UL
#define GPIO_DAT_OFF 0x04UL
#define GPIO_PUD_OFF 0x08UL

#define PIN_VOL_UP    3U   // GPA0[3], INTID 35
#define PIN_VOL_DOWN  4U   // GPA0[4], INTID 36
#define PIN_BIXBY     6U   // GPA0[6], INTID 38
#define PIN_POWER     4U   // GPA2[4], INTID 48 (shared)

#define GPA0_KEY_MASK ((1UL << PIN_VOL_UP) | (1UL << PIN_VOL_DOWN) | (1UL << PIN_BIXBY))
#define GPA2_KEY_MASK (1UL << PIN_POWER)

#define REPORT_ID_CONSUMER 1U
#define REPORT_ID_SYSTEM   2U
#define REPORT_ID_KEYBOARD 3U

#define BTN_BIT_VOL_UP   (1U << 0)
#define BTN_BIT_VOL_DOWN (1U << 1)
#define BTN_BIT_POWER    (1U << 2)
#define BTN_BIT_BIXBY    (1U << 3)

static const UCHAR gBtnsReportDescriptor[] = {
    // 1. Consumer Control: Volume Up (0xE9), Volume Down (0xEA)
    0x05, 0x0C,             // USAGE_PAGE (Consumer Devices)
    0x09, 0x01,             // USAGE (Consumer Control)
    0xA1, 0x01,             // COLLECTION (Application)
    0x85, REPORT_ID_CONSUMER,
    0x15, 0x00,             //   LOGICAL_MINIMUM (0)
    0x25, 0x01,             //   LOGICAL_MAXIMUM (1)
    0x75, 0x01,             //   REPORT_SIZE (1)
    0x95, 0x02,             //   REPORT_COUNT (2)
    0x09, 0xE9,             //   USAGE (Volume Increment)
    0x09, 0xEA,             //   USAGE (Volume Decrement)
    0x81, 0x02,             //   INPUT (Data,Var,Abs)
    0x95, 0x06,             //   REPORT_COUNT (6)
    0x81, 0x03,             //   INPUT (Const,Var,Abs)
    0xC0,                   // END_COLLECTION

    // 2. System Control: Power Button (System Power Down 0x81)
    0x05, 0x01,             // USAGE_PAGE (Generic Desktop)
    0x09, 0x80,             // USAGE (System Control)
    0xA1, 0x01,             // COLLECTION (Application)
    0x85, REPORT_ID_SYSTEM,
    0x15, 0x00,             //   LOGICAL_MINIMUM (0)
    0x25, 0x01,             //   LOGICAL_MAXIMUM (1)
    0x75, 0x01,             //   REPORT_SIZE (1)
    0x95, 0x01,             //   REPORT_COUNT (1)
    0x09, 0x81,             //   USAGE (System Power Down)
    0x81, 0x02,             //   INPUT (Data,Var,Abs)
    0x95, 0x07,             //   REPORT_COUNT (7)
    0x81, 0x03,             //   INPUT (Const,Var,Abs)
    0xC0,                   // END_COLLECTION

    // 3. Keyboard: Bixby key mapped to Left GUI (Windows Start key)
    0x05, 0x01,             // USAGE_PAGE (Generic Desktop)
    0x09, 0x06,             // USAGE (Keyboard)
    0xA1, 0x01,             // COLLECTION (Application)
    0x85, REPORT_ID_KEYBOARD,
    0x05, 0x07,             //   USAGE_PAGE (Keyboard/Keypad)
    0x19, 0xE0,             //   USAGE_MINIMUM (LeftControl)
    0x29, 0xE7,             //   USAGE_MAXIMUM (RightGUI)
    0x15, 0x00,             //   LOGICAL_MINIMUM (0)
    0x25, 0x01,             //   LOGICAL_MAXIMUM (1)
    0x75, 0x01,             //   REPORT_SIZE (1)
    0x95, 0x08,             //   REPORT_COUNT (8)
    0x81, 0x02,             //   INPUT (Data,Var,Abs)
    0x75, 0x08,             //   REPORT_SIZE (8)
    0x95, 0x01,             //   REPORT_COUNT (1)
    0x81, 0x03,             //   INPUT (Const,Var,Abs) ; Reserved
    0x19, 0x00,             //   USAGE_MINIMUM (0)
    0x29, 0x65,             //   USAGE_MAXIMUM (101)
    0x15, 0x00,
    0x25, 0x65,
    0x75, 0x08,
    0x95, 0x01,
    0x81, 0x00,             //   INPUT (Data,Array,Abs)
    0xC0                    // END_COLLECTION
};

typedef struct _BTN_QUEUED_REPORT {
    UCHAR Size;
    UCHAR Data[4];
} BTN_QUEUED_REPORT;

typedef struct _BTNS_DEV_EXT {
    PDEVICE_OBJECT      Fdo;

    PUCHAR              Gpa0Base;
    PUCHAR              Gpa2Base;
    PUCHAR              WeintGpa0Con;
    PUCHAR              WeintGpa2Con;
    PUCHAR              WeintGpa0Mask;
    PUCHAR              WeintGpa2Mask;
    PUCHAR              WeintGpa0Pend;
    PUCHAR              WeintGpa2Pend;
    PVOID               MappedBars[10];
    SIZE_T              BarLengths[10];
    ULONG               BarCount;

    PKINTERRUPT         InterruptObjects[4];
    ULONG               InterruptConnectVersions[4];
    ULONG               InterruptCount;

    BOOLEAN             HwReady;
    volatile LONG       Stopping;

    KSPIN_LOCK          ReportLock;
    LIST_ENTRY          PendingReadIrps;
    BTN_QUEUED_REPORT   Queue[BTNS_REPORT_QUEUE_CAP];
    ULONG               QueueHead;
    ULONG               QueueCount;

    ULONG               LastButtons;
    KDPC                SampleDpc;
    KTIMER              PollTimer;
    KDPC                PollDpc;

    // Offline diagnostics: the last state goes into the service key, so a TWRP
    // pass can read it from the hive without a screen or adb inside Windows.
    KSPIN_LOCK          DiagLock;
    PIO_WORKITEM        DiagWorkItem;
    BOOLEAN             DiagQueued;
    BOOLEAN             DiagChanged;
    ULONG               DiagTicks;
    ULONG               DiagGpa0Dat;
    ULONG               DiagGpa2Dat;
    ULONG               DiagCon0;
    ULONG               DiagCon2;
    ULONG               DiagMask0;
    ULONG               DiagMask2;
    ULONG               DiagPend0;
    ULONG               DiagPend2;
    ULONG               DiagButtons;
    ULONG               DiagReports;
    ULONG               DiagReads;
    ULONG               DiagSavedHash;
    BOOLEAN             DiagSavedOnce;
} BTNS_DEV_EXT;

static __inline ULONG MmioRead32(_In_ CONST VOID *Base, _In_ ULONG Offset)
{
    return READ_REGISTER_ULONG((volatile ULONG *)((CONST UCHAR *)Base + Offset));
}

static __inline VOID MmioWrite32(_In_ VOID *Base, _In_ ULONG Offset, _In_ ULONG Value)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)((UCHAR *)Base + Offset), Value);
}

static UNICODE_STRING gRegistryPath;

static VOID BtnsSaveDiag(_In_ PCWSTR Name, _In_ ULONG Value)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL &&
        gRegistryPath.Buffer != NULL && gRegistryPath.Length > 0) {
        RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, gRegistryPath.Buffer,
                              (PWSTR)Name, REG_DWORD, &Value, sizeof(Value));
    }
}

/* A hard power-off loses the registry writes: Windows keeps the hive pages in
   memory and only writes them on a clean shutdown. ZwFlushKey forces the hive
   to disk, so the values survive the long-press power-off that this device
   needs (the power key does not work in Windows). */
static VOID BtnsFlushDiag(VOID)
{
    OBJECT_ATTRIBUTES attributes;
    HANDLE key = NULL;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL ||
        gRegistryPath.Buffer == NULL || gRegistryPath.Length == 0) {
        return;
    }

    InitializeObjectAttributes(&attributes, &gRegistryPath,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
        (VOID)ZwFlushKey(key);
        ZwClose(key);
    }
}

static ULONG BtnsSampleRaw(_In_ BTNS_DEV_EXT *Ext)
{
    ULONG gpa0 = MmioRead32(Ext->Gpa0Base, GPIO_DAT_OFF);
    ULONG gpa2 = MmioRead32(Ext->Gpa2Base, GPIO_DAT_OFF);
    ULONG state = 0;

    if ((gpa0 & (1UL << PIN_VOL_UP)) == 0)   state |= BTN_BIT_VOL_UP;
    if ((gpa0 & (1UL << PIN_VOL_DOWN)) == 0) state |= BTN_BIT_VOL_DOWN;
    if ((gpa0 & (1UL << PIN_BIXBY)) == 0)    state |= BTN_BIT_BIXBY;
    if ((gpa2 & (1UL << PIN_POWER)) == 0)    state |= BTN_BIT_POWER;
    return state;
}

static VOID BtnsUpdatePolarityAndUnmask(_In_ BTNS_DEV_EXT *Ext, _In_ ULONG PressedMask)
{
    ULONG wcon0 = MmioRead32(Ext->WeintGpa0Con, 0);
    wcon0 &= ~((0xFUL << (PIN_VOL_UP * 4U)) | (0xFUL << (PIN_VOL_DOWN * 4U)) | (0xFUL << (PIN_BIXBY * 4U)));
    if (PressedMask & BTN_BIT_VOL_UP)   wcon0 |= (1UL << (PIN_VOL_UP * 4U));
    if (PressedMask & BTN_BIT_VOL_DOWN) wcon0 |= (1UL << (PIN_VOL_DOWN * 4U));
    if (PressedMask & BTN_BIT_BIXBY)    wcon0 |= (1UL << (PIN_BIXBY * 4U));
    MmioWrite32(Ext->WeintGpa0Con, 0, wcon0);

    ULONG wcon2 = MmioRead32(Ext->WeintGpa2Con, 0);
    wcon2 &= ~(0xFUL << (PIN_POWER * 4U));
    if (PressedMask & BTN_BIT_POWER) wcon2 |= (1UL << (PIN_POWER * 4U));
    MmioWrite32(Ext->WeintGpa2Con, 0, wcon2);

    MmioWrite32(Ext->WeintGpa0Pend, 0, GPA0_KEY_MASK);
    MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_KEY_MASK);
    KeMemoryBarrier();

    MmioWrite32(Ext->WeintGpa0Mask, 0, MmioRead32(Ext->WeintGpa0Mask, 0) & ~GPA0_KEY_MASK);
    MmioWrite32(Ext->WeintGpa2Mask, 0, MmioRead32(Ext->WeintGpa2Mask, 0) & ~GPA2_KEY_MASK);
}

static VOID BtnsSubmitReport(_In_ BTNS_DEV_EXT *Ext, _In_reads_bytes_(Size) const UCHAR *Data, _In_ UCHAR Size)
{
    KIRQL oldIrql;
    PIRP irpToComplete = NULL;

    KeAcquireSpinLock(&Ext->ReportLock, &oldIrql);
    while (!IsListEmpty(&Ext->PendingReadIrps)) {
        PLIST_ENTRY entry = RemoveHeadList(&Ext->PendingReadIrps);
        PIRP irp = CONTAINING_RECORD(entry, IRP, Tail.Overlay.ListEntry);
        PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(irp);
        if (IoSetCancelRoutine(irp, NULL) == NULL) {
            InitializeListHead(&irp->Tail.Overlay.ListEntry);
            continue;
        }
        if (irp->UserBuffer == NULL || irpSp->Parameters.DeviceIoControl.OutputBufferLength < Size) {
            KeReleaseSpinLock(&Ext->ReportLock, oldIrql);
            irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            irp->IoStatus.Information = 0;
            IoCompleteRequest(irp, IO_NO_INCREMENT);
            KeAcquireSpinLock(&Ext->ReportLock, &oldIrql);
            continue;
        }
        irpToComplete = irp;
        break;
    }

    if (irpToComplete == NULL) {
        if (Ext->QueueCount == BTNS_REPORT_QUEUE_CAP) {
            Ext->QueueHead = (Ext->QueueHead + 1U) % BTNS_REPORT_QUEUE_CAP;
            Ext->QueueCount--;
        }
        ULONG tail = (Ext->QueueHead + Ext->QueueCount) % BTNS_REPORT_QUEUE_CAP;
        Ext->Queue[tail].Size = Size;
        RtlCopyMemory(Ext->Queue[tail].Data, Data, Size);
        Ext->QueueCount++;
    }
    KeReleaseSpinLock(&Ext->ReportLock, oldIrql);

    if (irpToComplete != NULL) {
        RtlCopyMemory(irpToComplete->UserBuffer, Data, Size);
        irpToComplete->IoStatus.Status = STATUS_SUCCESS;
        irpToComplete->IoStatus.Information = Size;
        IoCompleteRequest(irpToComplete, IO_NO_INCREMENT);
    }

    Ext->DiagReports++;
}

static IO_WORKITEM_ROUTINE BtnsDiagWork;
static VOID BtnsDiagWork(
    _In_ PDEVICE_OBJECT DeviceObject,
    _In_opt_ PVOID Context
    )
{
    BTNS_DEV_EXT *Ext = (BTNS_DEV_EXT *)Context;
    KIRQL oldIrql;
    ULONG dat0, dat2, con0, con2, mask0, mask2, pend0, pend2, buttons, reports, reads;

    UNREFERENCED_PARAMETER(DeviceObject);
    if (Ext == NULL)
        return;

    KeAcquireSpinLock(&Ext->DiagLock, &oldIrql);
    dat0 = Ext->DiagGpa0Dat;
    dat2 = Ext->DiagGpa2Dat;
    con0 = Ext->DiagCon0;
    con2 = Ext->DiagCon2;
    mask0 = Ext->DiagMask0;
    mask2 = Ext->DiagMask2;
    pend0 = Ext->DiagPend0;
    pend2 = Ext->DiagPend2;
    buttons = Ext->DiagButtons;
    reports = Ext->DiagReports;
    reads = Ext->DiagReads;
    Ext->DiagQueued = FALSE;
    KeReleaseSpinLock(&Ext->DiagLock, oldIrql);

    ULONG hash = dat0 * 31U + dat2 * 17U + con0 * 13U + con2 * 7U +
                 mask0 * 5U + mask2 * 3U + pend0 * 11U + pend2 * 19U +
                 buttons * 23U + reads * 29U;
    if (Ext->DiagSavedOnce && hash == Ext->DiagSavedHash)
        return;
    Ext->DiagSavedHash = hash;
    Ext->DiagSavedOnce = TRUE;

    BtnsSaveDiag(L"DiagGpa0Dat", dat0);
    BtnsSaveDiag(L"DiagGpa2Dat", dat2);
    BtnsSaveDiag(L"DiagCon0", con0);
    BtnsSaveDiag(L"DiagCon2", con2);
    BtnsSaveDiag(L"DiagMask0", mask0);
    BtnsSaveDiag(L"DiagMask2", mask2);
    BtnsSaveDiag(L"DiagPend0", pend0);
    BtnsSaveDiag(L"DiagPend2", pend2);
    BtnsSaveDiag(L"DiagButtons", buttons);
    BtnsSaveDiag(L"DiagReports", reports);
    BtnsSaveDiag(L"DiagReads", reads);
    BtnsFlushDiag();
}

static VOID BtnsQueueDiag(_In_ BTNS_DEV_EXT *Ext)
{
    KIRQL oldIrql;
    BOOLEAN queue = FALSE;

    if (Ext == NULL || Ext->DiagWorkItem == NULL)
        return;
    if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0)
        return;

    KeAcquireSpinLockAtDpcLevel(&Ext->DiagLock);
    if (!Ext->DiagQueued) {
        Ext->DiagQueued = TRUE;
        Ext->DiagGpa0Dat = MmioRead32(Ext->Gpa0Base, GPIO_DAT_OFF);
        Ext->DiagGpa2Dat = MmioRead32(Ext->Gpa2Base, GPIO_DAT_OFF);
        Ext->DiagCon0 = MmioRead32(Ext->Gpa0Base, GPIO_CON_OFF);
        Ext->DiagCon2 = MmioRead32(Ext->Gpa2Base, GPIO_CON_OFF);
        Ext->DiagMask0 = MmioRead32(Ext->WeintGpa0Mask, 0);
        Ext->DiagMask2 = MmioRead32(Ext->WeintGpa2Mask, 0);
        Ext->DiagPend0 = MmioRead32(Ext->WeintGpa0Pend, 0);
        Ext->DiagPend2 = MmioRead32(Ext->WeintGpa2Pend, 0);
        Ext->DiagButtons = Ext->LastButtons;
        queue = TRUE;
    }
    KeReleaseSpinLockFromDpcLevel(&Ext->DiagLock);

    if (queue) {
        IoQueueWorkItem(Ext->DiagWorkItem, BtnsDiagWork, DelayedWorkQueue, Ext);
    }
}

static KDEFERRED_ROUTINE BtnsPollDpc;
static VOID BtnsPollDpc(
    _In_ PKDPC Dpc,
    _In_opt_ PVOID DeferredContext,
    _In_opt_ PVOID SystemArgument1,
    _In_opt_ PVOID SystemArgument2
    )
{
    BTNS_DEV_EXT *Ext = (BTNS_DEV_EXT *)DeferredContext;
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(SystemArgument1);
    UNREFERENCED_PARAMETER(SystemArgument2);

    if (Ext == NULL || !Ext->HwReady || InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0)
        return;

    ULONG cur = BtnsSampleRaw(Ext);
    ULONG prev = Ext->LastButtons;
    if (cur != prev) {
        Ext->LastButtons = cur;
        Ext->DiagChanged = TRUE;

        if ((cur & (BTN_BIT_VOL_UP | BTN_BIT_VOL_DOWN)) != (prev & (BTN_BIT_VOL_UP | BTN_BIT_VOL_DOWN))) {
            UCHAR rep[2] = { REPORT_ID_CONSUMER, (UCHAR)(cur & (BTN_BIT_VOL_UP | BTN_BIT_VOL_DOWN)) };
            BtnsSubmitReport(Ext, rep, sizeof(rep));
        }
        if ((cur & BTN_BIT_POWER) != (prev & BTN_BIT_POWER)) {
            UCHAR rep[2] = { REPORT_ID_SYSTEM, (cur & BTN_BIT_POWER) ? 1U : 0U };
            BtnsSubmitReport(Ext, rep, sizeof(rep));
        }
        if ((cur & BTN_BIT_BIXBY) != (prev & BTN_BIT_BIXBY)) {
            UCHAR rep[4] = { REPORT_ID_KEYBOARD, (cur & BTN_BIT_BIXBY) ? 0x08U : 0x00U, 0x00U, 0x00U };
            BtnsSubmitReport(Ext, rep, sizeof(rep));
        }
    }

    BtnsUpdatePolarityAndUnmask(Ext, cur);

    Ext->DiagTicks++;
    if (Ext->DiagChanged || (Ext->DiagTicks % 66U) == 0) {
        Ext->DiagChanged = FALSE;
        BtnsQueueDiag(Ext);
    }
}

static KSERVICE_ROUTINE BtnsIsr;
static BOOLEAN BtnsIsr(
    _In_ PKINTERRUPT Interrupt,
    _In_ PVOID ServiceContext
    )
{
    BTNS_DEV_EXT *Ext = (BTNS_DEV_EXT *)ServiceContext;
    UNREFERENCED_PARAMETER(Interrupt);

    if (Ext == NULL || !Ext->HwReady || InterlockedCompareExchange(&Ext->Stopping, 0, 0) != 0)
        return FALSE;

    ULONG pend0 = MmioRead32(Ext->WeintGpa0Pend, 0) & GPA0_KEY_MASK;
    ULONG pend2 = MmioRead32(Ext->WeintGpa2Pend, 0) & GPA2_KEY_MASK;
    if (pend0 == 0 && pend2 == 0)
        return FALSE;

    if (pend0 != 0) {
        MmioWrite32(Ext->WeintGpa0Mask, 0, MmioRead32(Ext->WeintGpa0Mask, 0) | GPA0_KEY_MASK);
        MmioWrite32(Ext->WeintGpa0Pend, 0, pend0);
    }
    if (pend2 != 0) {
        MmioWrite32(Ext->WeintGpa2Mask, 0, MmioRead32(Ext->WeintGpa2Mask, 0) | GPA2_KEY_MASK);
        MmioWrite32(Ext->WeintGpa2Pend, 0, pend2);
    }
    KeMemoryBarrier();

    KeInsertQueueDpc(&Ext->SampleDpc, NULL, NULL);
    return TRUE;
}

static DRIVER_CANCEL BtnsReadIrpCancel;
static VOID BtnsReadIrpCancel(_In_ PDEVICE_OBJECT DeviceObject, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    BTNS_DEV_EXT *ext = (BTNS_DEV_EXT *)hidExt->MiniDeviceExtension;
    KIRQL oldIrql;

    IoReleaseCancelSpinLock(Irp->CancelIrql);
    KeAcquireSpinLock(&ext->ReportLock, &oldIrql);
    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
    InitializeListHead(&Irp->Tail.Overlay.ListEntry);
    KeReleaseSpinLock(&ext->ReportLock, oldIrql);

    Irp->IoStatus.Status = STATUS_CANCELLED;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static VOID BtnsHwStop(_In_ BTNS_DEV_EXT *Ext)
{
    KIRQL oldIrql;

    InterlockedExchange(&Ext->Stopping, 1);
    KeCancelTimer(&Ext->PollTimer);

    if (Ext->WeintGpa0Mask != NULL && Ext->WeintGpa0Pend != NULL) {
        MmioWrite32(Ext->WeintGpa0Mask, 0, MmioRead32(Ext->WeintGpa0Mask, 0) | GPA0_KEY_MASK);
        MmioWrite32(Ext->WeintGpa0Pend, 0, GPA0_KEY_MASK);
    }
    if (Ext->WeintGpa2Mask != NULL && Ext->WeintGpa2Pend != NULL) {
        MmioWrite32(Ext->WeintGpa2Mask, 0, MmioRead32(Ext->WeintGpa2Mask, 0) | GPA2_KEY_MASK);
        MmioWrite32(Ext->WeintGpa2Pend, 0, GPA2_KEY_MASK);
    }
    Ext->HwReady = FALSE;

    for (ULONG i = 0; i < Ext->InterruptCount; i++) {
        if (Ext->InterruptObjects[i] != NULL) {
            IO_DISCONNECT_INTERRUPT_PARAMETERS disc;
            RtlZeroMemory(&disc, sizeof(disc));
            disc.Version = Ext->InterruptConnectVersions[i];
            disc.ConnectionContext.InterruptObject = Ext->InterruptObjects[i];
            IoDisconnectInterruptEx(&disc);
            Ext->InterruptObjects[i] = NULL;
        }
    }
    Ext->InterruptCount = 0;
    KeFlushQueuedDpcs();

    KeAcquireSpinLock(&Ext->ReportLock, &oldIrql);
    while (!IsListEmpty(&Ext->PendingReadIrps)) {
        PLIST_ENTRY entry = RemoveHeadList(&Ext->PendingReadIrps);
        PIRP irp = CONTAINING_RECORD(entry, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(irp, NULL) == NULL) {
            InitializeListHead(&irp->Tail.Overlay.ListEntry);
            continue;
        }
        KeReleaseSpinLock(&Ext->ReportLock, oldIrql);
        irp->IoStatus.Status = STATUS_CANCELLED;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        KeAcquireSpinLock(&Ext->ReportLock, &oldIrql);
    }
    Ext->QueueHead = 0;
    Ext->QueueCount = 0;
    KeReleaseSpinLock(&Ext->ReportLock, oldIrql);

    for (ULONG i = 0; i < Ext->BarCount; i++) {
        if (Ext->MappedBars[i] != NULL) {
            MmUnmapIoSpace(Ext->MappedBars[i], Ext->BarLengths[i]);
            Ext->MappedBars[i] = NULL;
        }
        Ext->BarLengths[i] = 0;
    }
    Ext->BarCount = 0;
    Ext->Gpa0Base = Ext->Gpa2Base = NULL;
    Ext->WeintGpa0Con = Ext->WeintGpa2Con = NULL;
    Ext->WeintGpa0Mask = Ext->WeintGpa2Mask = NULL;
    Ext->WeintGpa0Pend = Ext->WeintGpa2Pend = NULL;
}

static IO_COMPLETION_ROUTINE BtnsSyncCompletion;
static NTSTATUS BtnsSyncCompletion(_In_ PDEVICE_OBJECT DevObj, _In_ PIRP Irp, _In_opt_ PVOID Ctx)
{
    UNREFERENCED_PARAMETER(DevObj);
    UNREFERENCED_PARAMETER(Irp);
    if (Ctx != NULL) KeSetEvent((PKEVENT)Ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS BtnsForwardAndWait(_In_ PDEVICE_OBJECT Next, _In_ PIRP Irp)
{
    KEVENT ev;
    KeInitializeEvent(&ev, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, BtnsSyncCompletion, &ev, TRUE, TRUE, TRUE);
    NTSTATUS st = IoCallDriver(Next, Irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
        st = Irp->IoStatus.Status;
    }
    return st;
}

static NTSTATUS BtnsStartDevice(_In_ PDEVICE_OBJECT Fdo, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    BTNS_DEV_EXT *ext = (BTNS_DEV_EXT *)hidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    PCM_RESOURCE_LIST resList = irpSp->Parameters.StartDevice.AllocatedResourcesTranslated;

    if (resList == NULL || resList->Count == 0)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    InterlockedExchange(&ext->Stopping, 0);

    for (ULONG i = 0; i < resList->List[0].PartialResourceList.Count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &resList->List[0].PartialResourceList.PartialDescriptors[i];
        if (d->Type == CmResourceTypeMemory && ext->BarCount < 10) {
            PVOID mapped = MmMapIoSpaceEx(d->u.Memory.Start, d->u.Memory.Length, PAGE_READWRITE | PAGE_NOCACHE);
            if (mapped == NULL) {
                BtnsHwStop(ext);
                return STATUS_INSUFFICIENT_RESOURCES;
            }
            ext->MappedBars[ext->BarCount] = mapped;
            ext->BarLengths[ext->BarCount] = d->u.Memory.Length;
            ext->BarCount++;
            switch (d->u.Memory.Start.QuadPart) {
                case 0x164B0020ULL: ext->Gpa0Base = (PUCHAR)mapped; break;
                case 0x164B0060ULL: ext->Gpa2Base = (PUCHAR)mapped; break;
                case 0x164B0700ULL: ext->WeintGpa0Con = (PUCHAR)mapped; break;
                case 0x164B0708ULL: ext->WeintGpa2Con = (PUCHAR)mapped; break;
                case 0x164B0900ULL: ext->WeintGpa0Mask = (PUCHAR)mapped; break;
                case 0x164B0908ULL: ext->WeintGpa2Mask = (PUCHAR)mapped; break;
                case 0x164B0A00ULL: ext->WeintGpa0Pend = (PUCHAR)mapped; break;
                case 0x164B0A08ULL: ext->WeintGpa2Pend = (PUCHAR)mapped; break;
            }
        } else if (d->Type == CmResourceTypeInterrupt && ext->InterruptCount < 4) {
            IO_CONNECT_INTERRUPT_PARAMETERS cp;
            RtlZeroMemory(&cp, sizeof(cp));
            cp.Version = CONNECT_FULLY_SPECIFIED;
            cp.FullySpecified.PhysicalDeviceObject = hidExt->PhysicalDeviceObject;
            cp.FullySpecified.InterruptObject = &ext->InterruptObjects[ext->InterruptCount];
            cp.FullySpecified.ServiceRoutine = BtnsIsr;
            cp.FullySpecified.ServiceContext = ext;
            cp.FullySpecified.SynchronizeIrql = (KIRQL)d->u.Interrupt.Level;
            cp.FullySpecified.ShareVector = (d->ShareDisposition == CmResourceShareShared) ? TRUE : FALSE;
            cp.FullySpecified.Vector = d->u.Interrupt.Vector;
            cp.FullySpecified.Irql = (KIRQL)d->u.Interrupt.Level;
            cp.FullySpecified.InterruptMode = (d->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
            cp.FullySpecified.ProcessorEnableMask = d->u.Interrupt.Affinity;

            NTSTATUS st = IoConnectInterruptEx(&cp);
            if (NT_SUCCESS(st)) {
                ext->InterruptConnectVersions[ext->InterruptCount] = cp.Version;
                ext->InterruptCount++;
            }
        }
    }

    if (ext->Gpa0Base == NULL || ext->Gpa2Base == NULL ||
        ext->WeintGpa0Con == NULL || ext->WeintGpa2Con == NULL ||
        ext->WeintGpa0Mask == NULL || ext->WeintGpa2Mask == NULL ||
        ext->WeintGpa0Pend == NULL || ext->WeintGpa2Pend == NULL) {
        BtnsHwStop(ext);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    // Mask before reconfiguring pads as EINT with external pull-ups (pud = 0).
    MmioWrite32(ext->WeintGpa0Mask, 0, MmioRead32(ext->WeintGpa0Mask, 0) | GPA0_KEY_MASK);
    MmioWrite32(ext->WeintGpa2Mask, 0, MmioRead32(ext->WeintGpa2Mask, 0) | GPA2_KEY_MASK);

    ULONG pud0 = MmioRead32(ext->Gpa0Base, GPIO_PUD_OFF);
    pud0 &= ~((0x3UL << (PIN_VOL_UP * 2U)) | (0x3UL << (PIN_VOL_DOWN * 2U)) | (0x3UL << (PIN_BIXBY * 2U)));
    MmioWrite32(ext->Gpa0Base, GPIO_PUD_OFF, pud0);

    ULONG pud2 = MmioRead32(ext->Gpa2Base, GPIO_PUD_OFF);
    pud2 &= ~(0x3UL << (PIN_POWER * 2U));
    MmioWrite32(ext->Gpa2Base, GPIO_PUD_OFF, pud2);

    ULONG con0 = MmioRead32(ext->Gpa0Base, GPIO_CON_OFF);
    con0 |= ((0xFUL << (PIN_VOL_UP * 4U)) | (0xFUL << (PIN_VOL_DOWN * 4U)) | (0xFUL << (PIN_BIXBY * 4U)));
    MmioWrite32(ext->Gpa0Base, GPIO_CON_OFF, con0);

    ULONG con2 = MmioRead32(ext->Gpa2Base, GPIO_CON_OFF);
    con2 |= (0xFUL << (PIN_POWER * 4U));
    MmioWrite32(ext->Gpa2Base, GPIO_CON_OFF, con2);

    ext->LastButtons = BtnsSampleRaw(ext);
    ext->HwReady = TRUE;
    BtnsUpdatePolarityAndUnmask(ext, ext->LastButtons);

    BtnsSaveDiag(L"DiagIrqCount", ext->InterruptCount);
    BtnsSaveDiag(L"DiagCon0", MmioRead32(ext->Gpa0Base, GPIO_CON_OFF));
    BtnsSaveDiag(L"DiagCon2", MmioRead32(ext->Gpa2Base, GPIO_CON_OFF));
    BtnsSaveDiag(L"DiagPud0", MmioRead32(ext->Gpa0Base, GPIO_PUD_OFF));
    BtnsSaveDiag(L"DiagPud2", MmioRead32(ext->Gpa2Base, GPIO_PUD_OFF));
    BtnsSaveDiag(L"DiagStart", 1);
    BtnsFlushDiag();

    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)BTNS_POLL_MS * 10000LL;
    KeSetTimerEx(&ext->PollTimer, due, BTNS_POLL_MS, &ext->PollDpc);
    return STATUS_SUCCESS;
}

static DRIVER_ADD_DEVICE BtnsAddDevice;
static NTSTATUS BtnsAddDevice(_In_ PDRIVER_OBJECT DriverObject, _In_ PDEVICE_OBJECT Fdo)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    BTNS_DEV_EXT *ext = (BTNS_DEV_EXT *)hidExt->MiniDeviceExtension;

    UNREFERENCED_PARAMETER(DriverObject);
    RtlZeroMemory(ext, sizeof(*ext));
    ext->Fdo = Fdo;
    KeInitializeSpinLock(&ext->ReportLock);
    KeInitializeSpinLock(&ext->DiagLock);
    InitializeListHead(&ext->PendingReadIrps);
    KeInitializeDpc(&ext->SampleDpc, BtnsPollDpc, ext);
    KeInitializeTimer(&ext->PollTimer);
    KeInitializeDpc(&ext->PollDpc, BtnsPollDpc, ext);
    ext->DiagWorkItem = IoAllocateWorkItem(Fdo);
    Fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static DRIVER_DISPATCH BtnsDispatchPnp;
static NTSTATUS BtnsDispatchPnp(_In_ PDEVICE_OBJECT Fdo, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    BTNS_DEV_EXT *ext = (BTNS_DEV_EXT *)hidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS st;

    switch (irpSp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            st = BtnsForwardAndWait(hidExt->NextDeviceObject, Irp);
            if (NT_SUCCESS(st))
                st = BtnsStartDevice(Fdo, Irp);
            Irp->IoStatus.Status = st;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return st;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            BtnsHwStop(ext);
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(hidExt->NextDeviceObject, Irp);

        case IRP_MN_REMOVE_DEVICE:
            BtnsHwStop(ext);
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(hidExt->NextDeviceObject, Irp);

        case IRP_MN_QUERY_STOP_DEVICE:
        case IRP_MN_CANCEL_STOP_DEVICE:
        case IRP_MN_QUERY_REMOVE_DEVICE:
        case IRP_MN_CANCEL_REMOVE_DEVICE:
            Irp->IoStatus.Status = STATUS_SUCCESS;
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(hidExt->NextDeviceObject, Irp);

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(hidExt->NextDeviceObject, Irp);
    }
}

static DRIVER_DISPATCH BtnsDispatchPower;
static NTSTATUS BtnsDispatchPower(_In_ PDEVICE_OBJECT Fdo, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(hidExt->NextDeviceObject, Irp);
}

static DRIVER_DISPATCH BtnsDispatchSystemControl;
static NTSTATUS BtnsDispatchSystemControl(_In_ PDEVICE_OBJECT Fdo, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(hidExt->NextDeviceObject, Irp);
}

static NTSTATUS BtnsHandleReadReport(_In_ BTNS_DEV_EXT *Ext, _In_ PIRP Irp, _In_ PIO_STACK_LOCATION IrpSp)
{
    ULONG outLen = IrpSp->Parameters.DeviceIoControl.OutputBufferLength;
    KIRQL oldIrql;
    BTN_QUEUED_REPORT queued;
    BOOLEAN haveQueued = FALSE;

    Ext->DiagReads++;

    // The consumer and system collections are 2 bytes long, the keyboard one
    // is 4. An old check demanded 4 bytes for every read, so HIDClass could
    // never read the first two devices and those keys stayed dead.
    if (Irp->UserBuffer == NULL || outLen < 2U) {
        Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_BUFFER_TOO_SMALL;
    }

    KeAcquireSpinLock(&Ext->ReportLock, &oldIrql);
    if (Ext->QueueCount > 0) {
        queued = Ext->Queue[Ext->QueueHead];
        Ext->QueueHead = (Ext->QueueHead + 1U) % BTNS_REPORT_QUEUE_CAP;
        Ext->QueueCount--;
        haveQueued = TRUE;
    } else if (InterlockedCompareExchange(&Ext->Stopping, 0, 0) == 0) {
        IoMarkIrpPending(Irp);
        IoSetCancelRoutine(Irp, BtnsReadIrpCancel);
        if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL) != NULL) {
            KeReleaseSpinLock(&Ext->ReportLock, oldIrql);
            Irp->IoStatus.Status = STATUS_CANCELLED;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_CANCELLED;
        }
        InsertTailList(&Ext->PendingReadIrps, &Irp->Tail.Overlay.ListEntry);
        KeReleaseSpinLock(&Ext->ReportLock, oldIrql);
        return STATUS_PENDING;
    }
    KeReleaseSpinLock(&Ext->ReportLock, oldIrql);

    if (haveQueued) {
        if (outLen < queued.Size) {
            Irp->IoStatus.Status = STATUS_BUFFER_TOO_SMALL;
            Irp->IoStatus.Information = 0;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return STATUS_BUFFER_TOO_SMALL;
        }
        RtlCopyMemory(Irp->UserBuffer, queued.Data, queued.Size);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = queued.Size;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }

    Irp->IoStatus.Status = STATUS_DELETE_PENDING;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_DELETE_PENDING;
}

static DRIVER_DISPATCH BtnsInternalIoctl;
static NTSTATUS BtnsInternalIoctl(_In_ PDEVICE_OBJECT Fdo, _In_ PIRP Irp)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)Fdo->DeviceExtension;
    BTNS_DEV_EXT *ext = (BTNS_DEV_EXT *)hidExt->MiniDeviceExtension;
    PIO_STACK_LOCATION irpSp = IoGetCurrentIrpStackLocation(Irp);
    ULONG ioctl = irpSp->Parameters.DeviceIoControl.IoControlCode;
    ULONG outLen = irpSp->Parameters.DeviceIoControl.OutputBufferLength;
    NTSTATUS st = STATUS_SUCCESS;
    ULONG written = 0;

    switch (ioctl) {
        case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        {
            HID_DESCRIPTOR desc;
            if (Irp->UserBuffer == NULL || outLen < sizeof(desc)) {
                st = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlZeroMemory(&desc, sizeof(desc));
            desc.bLength = sizeof(desc);
            desc.bDescriptorType = HID_HID_DESCRIPTOR_TYPE;
            desc.bcdHID = 0x0100;
            desc.bNumDescriptors = 1;
            desc.DescriptorList[0].bReportType = HID_REPORT_DESCRIPTOR_TYPE;
            desc.DescriptorList[0].wReportLength = sizeof(gBtnsReportDescriptor);
            RtlCopyMemory(Irp->UserBuffer, &desc, sizeof(desc));
            written = sizeof(desc);
            break;
        }
        case IOCTL_HID_GET_REPORT_DESCRIPTOR:
            if (Irp->UserBuffer == NULL || outLen < sizeof(gBtnsReportDescriptor)) {
                st = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlCopyMemory(Irp->UserBuffer, gBtnsReportDescriptor, sizeof(gBtnsReportDescriptor));
            written = sizeof(gBtnsReportDescriptor);
            break;

        case IOCTL_HID_GET_DEVICE_ATTRIBUTES:
        {
            HID_DEVICE_ATTRIBUTES attrs;
            if (Irp->UserBuffer == NULL || outLen < sizeof(attrs)) {
                st = STATUS_BUFFER_TOO_SMALL;
                break;
            }
            RtlZeroMemory(&attrs, sizeof(attrs));
            attrs.Size = sizeof(attrs);
            attrs.VendorID = 0x04E8;
            attrs.ProductID = 0x889A;
            attrs.VersionNumber = 0x0100;
            RtlCopyMemory(Irp->UserBuffer, &attrs, sizeof(attrs));
            written = sizeof(attrs);
            break;
        }
        case IOCTL_HID_READ_REPORT:
            return BtnsHandleReadReport(ext, Irp, irpSp);

        case IOCTL_HID_GET_STRING:
        {
            USHORT sid = (USHORT)((ULONG_PTR)irpSp->Parameters.DeviceIoControl.Type3InputBuffer & 0xFFFFUL);
            PCWSTR s = NULL;
            switch (sid) {
                case HID_STRING_ID_IMANUFACTURER: s = L"Samsung"; break;
                case HID_STRING_ID_IPRODUCT:      s = L"Galaxy S8 Hardware Buttons"; break;
                case HID_STRING_ID_ISERIALNUMBER: s = L"0001"; break;
                default: st = STATUS_INVALID_PARAMETER; break;
            }
            if (s != NULL) {
                ULONG bytes = (ULONG)((wcslen(s) + 1) * sizeof(WCHAR));
                if (Irp->UserBuffer == NULL || outLen < bytes) {
                    st = STATUS_BUFFER_TOO_SMALL;
                } else {
                    RtlCopyMemory(Irp->UserBuffer, s, bytes);
                    written = bytes;
                }
            }
            break;
        }
        case IOCTL_HID_ACTIVATE_DEVICE:
        case IOCTL_HID_DEACTIVATE_DEVICE:
            st = STATUS_SUCCESS;
            break;

        default:
            st = STATUS_NOT_SUPPORTED;
            break;
    }

    Irp->IoStatus.Status = st;
    Irp->IoStatus.Information = written;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return st;
}

static DRIVER_UNLOAD BtnsDriverUnload;
static VOID BtnsDriverUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    HID_MINIDRIVER_REGISTRATION reg;

    if (RegistryPath != NULL && RegistryPath->Buffer != NULL && RegistryPath->Length > 0) {
        gRegistryPath.MaximumLength = RegistryPath->Length + sizeof(WCHAR);
        gRegistryPath.Buffer = ExAllocatePoolWithTag(PagedPool, gRegistryPath.MaximumLength, BTNS_POOL_TAG);
        if (gRegistryPath.Buffer != NULL) {
            RtlCopyMemory(gRegistryPath.Buffer, RegistryPath->Buffer, RegistryPath->Length);
            gRegistryPath.Length = RegistryPath->Length;
            gRegistryPath.Buffer[RegistryPath->Length / sizeof(WCHAR)] = 0;
        }
    }

    DriverObject->DriverExtension->AddDevice = BtnsAddDevice;
    DriverObject->DriverUnload = BtnsDriverUnload;
    DriverObject->MajorFunction[IRP_MJ_PNP] = BtnsDispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER] = BtnsDispatchPower;
    DriverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = BtnsDispatchSystemControl;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = BtnsInternalIoctl;

    RtlZeroMemory(&reg, sizeof(reg));
    reg.Revision = HID_REVISION;
    reg.DriverObject = DriverObject;
    reg.RegistryPath = RegistryPath;
    reg.DeviceExtensionSize = sizeof(BTNS_DEV_EXT);
    reg.DevicesArePolled = FALSE;

    return HidRegisterMinidriver(&reg);
}
