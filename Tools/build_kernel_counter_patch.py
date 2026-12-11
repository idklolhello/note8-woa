#!/usr/bin/env python3
"""Generate exact22621.1 RAM-only CNTFRQ stubs and a transparent entry marker."""
from pathlib import Path
import struct,subprocess,tempfile,json
r=Path(__file__).resolve().parents[1];b=(r/'out/winpe-arm64/kernel-reference/ntoskrnl.exe').read_bytes()
pe=struct.unpack_from('<I',b,60)[0];assert pe==0x118
assert struct.unpack_from('<I',b,pe+8)[0]==0x86959503
assert struct.unpack_from('<I',b,pe+24+56)[0]==0x103D000
assert struct.unpack_from('<I',b,pe+24+64)[0]==0x9ABA98
loaded=bytearray(0x103D000);loaded[:0x800]=b[:0x800]
t=pe+24+struct.unpack_from('<H',b,pe+20)[0]
for i in range(struct.unpack_from('<H',b,pe+6)[0]):
 o=t+i*40;vs,va,rs,rp=struct.unpack_from('<IIII',b,o+8)
 if rs:loaded[va:va+rs]=b[rp:rp+rs]
sites=[0x44AE64,0x44B198,0x44B884];entry=0x99D340;cave=0x5A9C00
for a in sites:assert struct.unpack_from('<I',loaded,a)[0]==0xD53BE008
traces=[(entry,0xD503237F),(0xA22644,0xB940E2A0),(0xA22660,0x52800000),
 (0xA22674,0x4F00E410),(0x453D70,0xD503237F),(0x453F50,0x2A0C03E0),
 (0x4375A0,0x2A0003F4),(0x4383DC,0xAA0003F3),(0x4383F8,0xAA0003F3),
 (0x438524,0xF9049100),(0x492080,0xD2800005),(0x252850,0xD503237F)]
for a,op in traces:assert struct.unpack_from('<I',loaded,a)[0]==op
assert loaded[cave:0x5AA000]==bytes(0x400)
lines=['// Generated exact-version RAM stubs; SPDX-License-Identifier: BSD-2-Clause-Patent','.text','.global KernelEntryStub']
for i,a in enumerate(sites):lines += [f'Freq{i}:','stp x16, x30, [sp, #-16]!',f'mov x16, #{a&0xFFFF}','bl TracePostCommon','ldp x16, x30, [sp], #16','movz x8, #0xBA80','movk x8, #0x18C, lsl #16',f'b KernelResume{i}']
for i,(a,op) in enumerate(traces):
 lines += [f'KernelTrace{i}:','stp x16, x30, [sp, #-16]!',f'mov x16, #{a&0xFFFF}','bl TracePostCommon','ldp x16, x30, [sp], #16',f'.inst {op:#x}',f'b KernelTraceResume{i}']
lines += ['.set KernelEntryStub, KernelTrace0']
common=(r/'Tools/LoaderTrace/winload_trace.S').read_text().split('TracePostCommon:',1)[1]
common=common.replace('WLPOST','NTPOST').replace('#82','#142')
common=common.replace('mov x5, #0x92000000', 'ldr x0, [sp, #328]\nadd x1, sp, #261\nmov x2, #60\nbl PostHex\nldr x0, [sp, #24]\nadd x1, sp, #281\nmov x2, #60\nbl PostHex\nldr x0, [sp, #32]\nadd x1, sp, #301\nmov x2, #60\nbl PostHex\nmov x5, #0x92000000')
common=common.replace('x2=0000000000000000\\n', 'x2=0000000000000000 lr=0000000000000000 x3=0000000000000000 x4=0000000000000000\\n')
lines += ['TracePostCommon:'+common]
src=r/'Tools/LoaderTrace/kernel_counter_trace.S';src.write_text('\n'.join(lines))
with tempfile.TemporaryDirectory() as d:
 d=Path(d);subprocess.run(['aarch64-elf-as',str(src),'-o',str(d/'k.o')],check=True)
 subprocess.run(['aarch64-elf-ld',f'-Ttext={cave:#x}','-e','KernelEntryStub',*[f'--defsym=KernelResume{i}={a+4:#x}' for i,a in enumerate(sites)],*[f'--defsym=KernelTraceResume{i}={a+4:#x}' for i,(a,op) in enumerate(traces)],str(d/'k.o'),'-o',str(d/'k.elf')],check=True)
 subprocess.run(['aarch64-elf-objcopy','-O','binary','--only-section=.text',str(d/'k.elf'),str(d/'k.bin')],check=True)
 code=(d/'k.bin').read_bytes();assert len(code)<=0x400
 (r/'out/kernel_counter_trace.bin').write_bytes(code)
 h='// Generated exact22621.1 code; SPDX-License-Identifier: BSD-2-Clause-Patent\n'
 h+='#define KERNEL_IMAGE_SIZE 0x103D000U\n#define KERNEL_CAVE_RVA 0x5A9C00U\n#define KERNEL_ENTRY_RVA 0x99D340U\n'
 h+='#define KERNEL_FREQ_STUB_SIZE 28U\n'
 h+='typedef struct { UINT32 Rva; UINT32 Original; UINT32 StubOffset; } KERNEL_TRACE_SITE;\n'
 h+='STATIC CONST KERNEL_TRACE_SITE mKernelTraceSites[] = {\n'+''.join(f'  {{ {a:#x}, {op:#x}, {len(sites)*28+i*24} }},\n' for i,(a,op) in enumerate(traces))+'};\n'
 h+='STATIC CONST UINT32 mKernelFrequencySites[] = { '+', '.join(hex(a) for a in sites)+' };\n'
 pages=sorted({a&~0xFFF for a in sites+[a for a,op in traces]+[cave]})
 h+='STATIC CONST UINT32 mKernelPatchPages[] = { '+', '.join(hex(a) for a in pages)+' };\n'
 h+='STATIC CONST UINT8 mKernelPatchCode[] = {\n'+''.join('  '+', '.join(f'0x{x:02x}' for x in code[i:i+16])+',\n' for i in range(0,len(code),16))+'};\n'
 (r/'Exynos8895Pkg/Drivers/RealTimeClockRuntimeDxe/KernelPatchCode.h').write_text(h)
 (r/'out/kernel_counter_trace_sites.json').write_text(json.dumps([{'rva':a,'stub':cave+i*28,'opcode':0xD53BE008,'frequency':True} for i,a in enumerate(sites)]+[{'rva':a,'stub':cave+len(sites)*28+i*24,'opcode':op,'frequency':False} for i,(a,op) in enumerate(traces)],indent=2)+'\n')
 print('Verified kernel metadata/instructions/zero padding; RAM stub bytes',len(code))
