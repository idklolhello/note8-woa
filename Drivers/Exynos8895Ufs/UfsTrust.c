// SPDX-License-Identifier: BSD-2-Clause-Patent
// Add only this project's development certificate to ephemeral WinPE stores.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
static BYTE Cert[16384];
static void text(const char *s) {DWORD n=0,l=0;while(s[l])l++;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),s,l,&n,NULL);}
static void fail(void) {DWORD e=GetLastError(),i;char b[11]="00000000\r\n";for(i=0;i<8;i++)b[i]="0123456789ABCDEF"[(e>>((7-i)*4))&15];text("Trust setup failed: ");text(b);ExitProcess(1);}
void mainCRTStartup(void) {
 HANDLE f;DWORD n,size,i;const WCHAR *names[]={L"ROOT",L"TrustedPublisher"};
 f=CreateFileW(L"TestCert.cer",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
 if(f==INVALID_HANDLE_VALUE)fail();size=GetFileSize(f,NULL);
 if(size==0||size>sizeof(Cert)||!ReadFile(f,Cert,size,&n,NULL)||n!=size)fail();CloseHandle(f);
 for(i=0;i<2;i++) {HCERTSTORE s=CertOpenStore(CERT_STORE_PROV_SYSTEM_W,0,0,CERT_SYSTEM_STORE_LOCAL_MACHINE,names[i]);if(!s)fail();if(!CertAddEncodedCertificateToStore(s,X509_ASN_ENCODING,Cert,size,CERT_STORE_ADD_REPLACE_EXISTING,NULL))fail();CertCloseStore(s,0);}
 text("Development certificate trusted in this WinPE session.\r\n");ExitProcess(0);
}
