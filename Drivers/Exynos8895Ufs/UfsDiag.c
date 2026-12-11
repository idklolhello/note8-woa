// SPDX-License-Identifier: BSD-2-Clause-Patent
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <ntddscsi.h>
#include "Exynos8895UfsDiag.h"
#pragma pack(push,1)
static struct { SRB_IO_CONTROL Header; UFS_DIAGNOSTIC_DATA Data; } Packet;
static struct { SRB_IO_CONTROL Header; UFS_RAMOOPS_REQUEST Req; } RamoopsPacket;
#pragma pack(pop)
static UFS_DIAGNOSTIC_DATA AlignedData;
static void text(const char *s) { DWORD n=0,l=0;while(s[l])l++;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),s,l,&n,NULL); }
static void hexvalue(ULONGLONG v) { char b[19];int i;b[0]='0';b[1]='x';for(i=0;i<16;i++)b[2+i]="0123456789ABCDEF"[(v>>((15-i)*4))&15];b[18]=0;text(b); }
static void pair(const char *a,ULONGLONG x,const char *b,ULONGLONG y) {text(a);hexvalue(x);text("  ");text(b);hexvalue(y);text("\r\n");}
static void hex(const char *name,ULONGLONG v) {text(name);hexvalue(v);text("\r\n");}

static BOOL has_flag(const WCHAR *needle) {
 const WCHAR *cmd = GetCommandLineW();
 DWORD i;
 if (!cmd) return FALSE;
 for (; *cmd; cmd++) {
  for (i = 0; needle[i] && cmd[i] == needle[i]; i++) {}
  if (!needle[i]) return TRUE;
 }
 return FALSE;
}

static void append_str(const char *s, ULONG *pos) {
 while (*s && *pos < UFS_DIAG_RAMOOPS_MAX_BYTES) {
  RamoopsPacket.Req.Text[(*pos)++] = (UCHAR)*s++;
 }
}

static void append_file(const WCHAR *path, const char *label, ULONG *pos) {
 HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
 DWORD avail, got = 0;
 if (f == INVALID_HANDLE_VALUE) return;
 append_str(label, pos);
 if (*pos < UFS_DIAG_RAMOOPS_MAX_BYTES) {
  avail = UFS_DIAG_RAMOOPS_MAX_BYTES - *pos;
  if (ReadFile(f, &RamoopsPacket.Req.Text[*pos], avail, &got, NULL)) {
   *pos += got;
  }
 }
 append_str("\r\n", pos);
 CloseHandle(f);
}

static void append_display_modules(ULONG *pos) {
 typedef BOOL (WINAPI *ENUM_DRIVERS)(LPVOID *, DWORD, LPDWORD);
 typedef DWORD (WINAPI *DRIVER_NAME)(LPVOID, LPSTR, DWORD);
 static LPVOID bases[1024];
 static const char *const selected[] = {"dxgmms2.sys","dxgkrnl.sys","Exynos8895MaliWddm.sys","ntoskrnl.exe"};
 HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
 if (!kernel) return;
 ENUM_DRIVERS enumerate = (ENUM_DRIVERS)GetProcAddress(kernel,"K32EnumDeviceDrivers");
 DRIVER_NAME name_of = (DRIVER_NAME)GetProcAddress(kernel,"K32GetDeviceDriverBaseNameA");
 DWORD needed = 0;
 if (!enumerate || !name_of || !enumerate(bases,sizeof(bases),&needed) || needed > sizeof(bases))
  return;
 for (DWORD i = 0; i < needed / sizeof(bases[0]); i++) {
  char name[64], address[19];
  if (!bases[i] || !name_of(bases[i],name,sizeof(name))) continue;
  for (unsigned k = 0; k < sizeof(selected) / sizeof(selected[0]); k++) {
   if (lstrcmpiA(name,selected[k]) != 0) continue;
   ULONGLONG value = (ULONG_PTR)bases[i];
   address[0] = '0'; address[1] = 'x';
   for (unsigned nibble = 0; nibble < 16; nibble++)
    address[nibble + 2] = "0123456789ABCDEF"[(value >> ((15 - nibble) * 4)) & 15];
   address[18] = 0;
   append_str("MODULE ",pos); append_str(name,pos); append_str(" ",pos);
   append_str(address,pos); append_str("\r\n",pos);
   break;
  }
 }
}

static void init_srb_header(SRB_IO_CONTROL *h, ULONG code, ULONG len) {
 DWORD j;
 for (j = 0; j < sizeof(*h); j++) ((BYTE *)h)[j] = 0;
 h->HeaderLength = sizeof(SRB_IO_CONTROL);
 for (j = 0; j < 8; j++) h->Signature[j] = UFS_DIAG_SRB_SIGNATURE[j];
 h->Timeout = 10;
 h->ControlCode = code;
 h->Length = len;
}

void mainCRTStartup(void) {
 WCHAR path[]=L"\\\\.\\Scsi0:"; DWORD i,j,n; BOOL found=FALSE;
 BOOL reboot = has_flag(L"--ramoops-reboot");
 BOOL do_ramoops = reboot || has_flag(L"--ramoops-log");
 text("Exynos8895 UFS read-only diagnostics\r\n");
 for(i=0;i<10;i++) { HANDLE h;path[8]=(WCHAR)('0'+i);h=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL);if(h==INVALID_HANDLE_VALUE)continue;
 init_srb_header(&Packet.Header, UFS_DIAG_CONTROL_CODE, sizeof(Packet.Data));
 if(DeviceIoControl(h,IOCTL_SCSI_MINIPORT,&Packet,sizeof(Packet),&Packet,sizeof(Packet),&n,NULL)) { UFS_DIAGNOSTIC_DATA *d=&AlignedData;
 for(j=0;j<sizeof(AlignedData);j++)((BYTE*)&AlignedData)[j]=((BYTE*)&Packet.Data)[j];
 if(d->Signature==UFS_DIAG_DATA_SIGNATURE) {
 found=TRUE;
 if (do_ramoops) {
  ULONG pos = 0;
  for (j = 0; j < sizeof(RamoopsPacket); j++) ((BYTE *)&RamoopsPacket)[j] = 0;
  append_str("\n=== WINPE UFS70 LOG ===\n", &pos);
  append_display_modules(&pos);
  append_file(L"X:\\ufs-diag.txt", "--- ufs-diag.txt ---\n", &pos);
  append_file(L"X:\\ufs-disks.txt", "--- ufs-disks.txt ---\n", &pos);
  append_file(L"X:\\ufs-load.txt", "--- ufs-load.txt ---\n", &pos);
  append_file(L"X:\\ufs-pnp.txt", "--- ufs-pnp.txt ---\n", &pos);
  RamoopsPacket.Req.RebootToRecovery = reboot;
  RamoopsPacket.Req.TextLength = pos;
  init_srb_header(&RamoopsPacket.Header, UFS_DIAG_RAMOOPS_CONTROL_CODE, sizeof(RamoopsPacket.Req));
  text(reboot ? "Sending log to ramoops and rebooting to TWRP...\r\n" : "Sending log to ramoops...\r\n");
  BOOL sent = DeviceIoControl(h,IOCTL_SCSI_MINIPORT,&RamoopsPacket,sizeof(RamoopsPacket),&RamoopsPacket,sizeof(RamoopsPacket),&n,NULL);
  CloseHandle(h);
  ExitProcess(sent && RamoopsPacket.Header.ReturnCode == UFS_DIAG_RETURN_SUCCESS ? 0 : 1);
 }
 pair("Scsi=",i,"Stage=",d->Stage);
 pair("Retired=",d->CompletedCommands,"Failed=",d->FailedCommands);
 pair("Inherited link=",d->InheritedLinkValid,"Timeout=",d->TimeoutValid);
 hex("Failure mask=",d->FailureMask);
 text("FIRST COMMAND ERROR:\r\n");
 pair("Valid=",d->FirstFailureValid,"Cause=",d->FirstFailureCause);
 pair("Opcode=",d->FirstFailureOpcode,"OCS=",d->FirstFailureOcs);
 pair("Transaction=",d->FirstFailureTransactionCode,"Response=",d->FirstFailureResponse);
 pair("Lun=",d->FirstFailureLun,"Tag=",d->FirstFailureTaskTag);
 pair("SCSI status=",d->FirstFailureStatus,"Sense key=",d->FirstFailureSenseKey);
 pair("ASC=",d->FirstFailureAsc,"ASCQ=",d->FirstFailureAscq);
 pair("Requested=",d->FirstFailureDataLength,"Residual=",d->FirstFailureResidual);
 pair("IS=",d->FirstFailureInterruptStatus,"HCS=",d->FirstFailureHostStatus);
 text("CDB: ");
 for(unsigned k=0;k<16;k++){BYTE v=d->FirstFailureCdb[k];char b[4]={"0123456789ABCDEF"[v>>4],"0123456789ABCDEF"[v&15],' ',0};text(b);}text("\r\n");
 pair("Last opcode=",d->LastOpcode,"Reject=",d->LastExecuteReject);
 hex("Rejected Path/Target/Lun=",d->LastRejectedNexus);
 }
 } else hex("Query error=",GetLastError());CloseHandle(h);
 }
 if(!found)text("No8895 miniport endpoint found. Check drvload and ACPI enumeration.\r\n");ExitProcess(found?0:1);
}
