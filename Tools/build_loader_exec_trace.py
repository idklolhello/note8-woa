#!/usr/bin/env python3
"""Build opt-in RAM-only ARM64 winload trace trampolines. Never patch a file."""
from pathlib import Path
import struct,subprocess,tempfile,json
root=Path(__file__).resolve().parents[1]
image=(root/'out/winpe-arm64/verified/Windows/System32/winload.efi').read_bytes()
sites=[(0x10634,0x9ACA092B,'conditional zero frequency fix'),
 (0xF2E8,0x7100069F,'EBS return'),
 (0xF3EC,0x710006BF,'VA map return'),
 (0x2436C,0x2A0003F4,'firmware setup return'),
 (0x243C4,0xAA1503E0,'before launch phase setup'),
 (0x243CC,0x2A0003F4,'after launch phase setup'),
 (0x243DC,0xF9407AA9,'before hotpatch revert'),
 (0x243F4,0x2A0003F4,'after hotpatch revert'),
 (0x24444,0x53001C08,'after debug transition query'),
 (0x2449C,0xF9474D08,'after debugger stop'),
 (0x244B4,0xD5033FDF,'after debug device DMA setup'),
 (0x244C0,0xAA1503E0,'before kernel transfer'),
 (0x1008,0x9100005F,'kernel transfer before stack switch and branch'),
 (0x28FF4,0x12800003,'before hypervisor setup'),
 (0x2900C,0xD5033FDF,'after hypervisor setup'),
 (0x2906C,0xD5033FDF,'before VSM setup'),
 (0x2908C,0xD5033FDF,'after VSM setup')]
post_sites={rva for rva,op,name in sites if rva!=0x10634}
stub_offsets=[];next_stub=512
for rva,op,name in sites:
 stub_offsets.append(next_stub);next_stub+=20+(28 if rva==0x10634 else 4 if rva in post_sites else 0)
trace_pages=sorted({rva&~0xFFF for rva,op,name in sites}|{0x1B6000})
pe=struct.unpack_from('<I',image,60)[0];count=struct.unpack_from('<H',image,pe+6)[0];table=pe+24+struct.unpack_from('<H',image,pe+20)[0]
loaded=bytearray(0x243000);loaded[:0x400]=image[:0x400]
for i in range(count):
 off=table+i*40;vs,va,rs,rp=struct.unpack_from('<IIII',image,off+8);loaded[va:va+rs]=image[rp:rp+rs]
for rva,op,name in sites:assert struct.unpack_from('<I',loaded,rva)[0]==op,(hex(rva),name)
assert loaded[0x1B6A00:0x1B7000]==bytes(0x600)
lines=['// SPDX-License-Identifier: BSD-2-Clause-Patent','.text','.global TraceCommon','TraceCommon:','sub sp, sp, #960']
for i in range(0,30,2):lines.append(f'stp x{i}, x{i+1}, [sp, #{i*8}]')
lines+=['str x30, [sp, #240]','mrs x9, nzcv','str x9, [sp, #248]']
for i in range(0,32,2):lines.append(f'stp q{i}, q{i+1}, [sp, #{256+i*16}]')
lines+=['mrs x9, fpcr','str x9, [sp, #896]','mrs x9, fpsr','str x9, [sp, #904]','add x0, sp, #831','and x0, x0, #-64','stp xzr, xzr, [x0]','mov w9, #0xA55A','strh w9, [x0]','ldr x9, [sp, #240]','str w9, [x0, #8]','ldr x9, [sp, #72]','str x9, [x0, #16]','ldr x9, [sp, #80]','str x9, [x0, #24]','ldr x9, [sp, #88]','str x9, [x0, #32]','ldr x9, [sp, #168]','str x9, [x0, #40]','mrs x12, daif','str x12, [sp, #912]','msr daifset, #15','mrs x12, par_el1','mov x17, #0x92000000','at s1e1w, x17','isb','mrs x13, par_el1','str x13, [x0, #48]','add x17, x17, #4, lsl #12','at s1e1w, x17','isb','mrs x13, par_el1','str x13, [x0, #56]','msr par_el1, x12','ldr x12, [sp, #912]','msr daif, x12','bl TraceGetTime','ldr x9, [sp, #896]','msr fpcr, x9','ldr x9, [sp, #904]','msr fpsr, x9']
for i in range(0,32,2):lines.append(f'ldp q{i}, q{i+1}, [sp, #{256+i*16}]')
lines+=['ldr x9, [sp, #248]','msr nzcv, x9']
for i in range(0,30,2):lines.append(f'ldp x{i}, x{i+1}, [sp, #{i*8}]')
lines+=['ldr x30, [sp, #240]','add sp, sp, #960','ret','.org 512']
for i,(rva,op,name) in enumerate(sites):
 lines += [f'// {name}',f'TraceSite{i}:','stp x16, x30, [sp, #-16]!']
 if rva in post_sites:lines += [f'mov x16, #{rva&0xFFFF}', 'bl TracePostCommon']
 else:lines += ['bl TraceCommon']
 lines += ['ldp x16, x30, [sp], #16']
 if rva==0x10634:
  lines += [f'cbnz x9, .Lfrequency_ready{i}','stp x12, x13, [sp, #-16]!','movz x9, #0xBA80','movk x9, #0x18C, lsl #16','ldr x12, [x8, #240]','str x9, [x12, #3808]','ldp x12, x13, [sp], #16',f'.Lfrequency_ready{i}:']
 lines += [f'.inst {op:#x}',f'b TraceResume{i}']
# No-call writer checks EL1 writable identity translation before any ring access.
# Safe skip if application context does not map the physical pstore address. No firmware call, pointer conversion or allocation.
# Preserve all used GP/flags; SIMD untouched. Append bounded fixed text to both
# existing ramoops rings and clean touched cache lines before returning.
template="\nWLPOST site=0000 status=0000000000000000 x1=0000000000000000 x2=0000000000000000\n"
lines += ['TracePostCommon:', 'sub sp, sp, #320']
for i in range(0,18,2):lines.append(f'stp x{i}, x{i+1}, [sp, #{i*8}]')
lines += ['str x30, [sp, #144]', 'mrs x9, nzcv','str x9, [sp, #152]','mrs x9, par_el1','str x9, [sp, #160]','mrs x9, daif','str x9, [sp, #168]','msr daifset, #15',
 'add x1, sp, #176','adr x2, PostTemplate',f'mov x3, #{len(template)}',
 '.Lcopy_post:', 'ldrb w4, [x2], #1','strb w4, [x1], #1',
 'subs x3, x3, #1','b.ne .Lcopy_post',
 'ldr x0, [sp, #128]',f'add x1, sp, #{176+template.index("0000")}', 'mov x2, #12','bl PostHex',
 'ldr x0, [sp]',f'add x1, sp, #{176+template.index("status=")+7}', 'mov x2, #60','bl PostHex',
 'ldr x0, [sp, #8]',f'add x1, sp, #{176+template.index("x1=")+3}', 'mov x2, #60','bl PostHex',
 'ldr x0, [sp, #16]',f'add x1, sp, #{176+template.index("x2=")+3}', 'mov x2, #60','bl PostHex',
 'mov x5, #0x92000000','mov x6, #2',
 '.Lpost_zone:', 'at s1e1w, x5','isb','mrs x14, par_el1','tbnz x14, #0, .Lpost_next','ubfx x14, x14, #12, #36','lsl x14, x14, #12','cmp x14, x5','b.ne .Lpost_next','ldr w7, [x5]', 'movz w8, #0x4244','movk w8, #0x4347, lsl #16',
 'cmp w7, w8','b.ne .Lpost_next',
 'ldr w7, [x5, #4]', 'ldr w8, [x5, #8]', 'mov w9, #16372',
 'cmp w7, w9','csel w7, w7, wzr, lo',
 'cmp w8, w9','csel w8, w8, w9, lo',
 'add x10, sp, #176',f'mov x11, #{len(template)}',
 '.Lpost_byte:', 'ldrb w12, [x10], #1','add x13, x5, #12','add x13, x13, x7',
 'strb w12, [x13]','dc cvac, x13','add w7, w7, #1',
 'cmp w7, w9','csel w7, w7, wzr, lo',
 'cmp w8, w9','cinc w8, w8, lo',
 'subs x11, x11, #1','b.ne .Lpost_byte',
 'str w7, [x5, #4]','str w8, [x5, #8]','dc cvac, x5','dsb sy',
 '.Lpost_next:', 'add x5, x5, #4, lsl #12','subs x6, x6, #1','b.ne .Lpost_zone',
 '.Lpost_restore:', 'ldr x9, [sp, #160]','msr par_el1, x9','ldr x9, [sp, #168]','msr daif, x9','ldr x9, [sp, #152]','msr nzcv, x9','ldr x30, [sp, #144]']
for i in range(0,18,2):lines.append(f'ldp x{i}, x{i+1}, [sp, #{i*8}]')
lines += ['add sp, sp, #320','ret',
 'PostHex:', 'lsrv x3, x0, x2','and w3, w3, #15','cmp w3, #10',
 'add w4, w3, #48','add w3, w3, #55','csel w3, w4, w3, lo',
 'strb w3, [x1], #1','subs x2, x2, #4','b.ge PostHex','ret',
 'PostTemplate:', '.ascii "\\nWLPOST site=0000 status=0000000000000000 x1=0000000000000000 x2=0000000000000000\\n"', '.balign 4']
source=root/'Tools/LoaderTrace/winload_trace.S';source.write_text('\n'.join(lines)+'\n')
with tempfile.TemporaryDirectory() as tmp:
 tmp=Path(tmp);subprocess.run(['aarch64-elf-as',str(source),'-o',str(tmp/'trace.o')],check=True)
 subprocess.run(['aarch64-elf-ld','--defsym=TraceGetTime=0x40DC8',*[f'--defsym=TraceResume{i}={rva+4:#x}' for i,(rva,op,name) in enumerate(sites)],'-Ttext=0x1B6A00','-e','TraceCommon',str(tmp/'trace.o'),'-o',str(tmp/'trace.elf')],check=True)
 subprocess.run(['aarch64-elf-objcopy','-O','binary','--only-section=.text',str(tmp/'trace.elf'),str(tmp/'trace.bin')],check=True)
 code=(tmp/'trace.bin').read_bytes();assert len(code)<=0x600
 (root/'out/winload_trace.bin').write_bytes(code)
 header='// Generated by Tools/build_loader_exec_trace.py; SPDX-License-Identifier: BSD-2-Clause-Patent\n'
 header+='#define WINLOAD_TRACE_HAS_FREQUENCY_WORKAROUND 1\n'
 header+='typedef struct { UINT32 Rva; UINT32 Original; UINT32 StubOffset; } WINLOAD_TRACE_SITE;\n'
 header+='STATIC CONST UINT32 mWinloadTracePages[] = { '+', '.join(hex(p) for p in trace_pages)+' };\n'
 header+='STATIC CONST WINLOAD_TRACE_SITE mWinloadTraceSites[] = {\n'+''.join(f'  {{ {rva:#x}, {op:#x}, {stub_offsets[i]} }},\n' for i,(rva,op,name) in enumerate(sites))+'};\n'
 header+='STATIC CONST UINT8 mWinloadTraceCode[] = {\n'+''.join('  '+', '.join(f'0x{x:02x}' for x in code[i:i+16])+',\n' for i in range(0,len(code),16))+'};\n'
 (root/'Exynos8895Pkg/Drivers/RealTimeClockRuntimeDxe/LoaderTraceCode.h').write_text(header)
 (root/'out/winload_trace_sites.json').write_text(json.dumps([{'rva':rva,'opcode':op,'stub':0x1B6A00+stub_offsets[i],'marker_rva':0x1B6A00+stub_offsets[i]+8,'post_ebs':rva in post_sites,'frequency_fix':rva==0x10634,'name':name} for i,(rva,op,name) in enumerate(sites)],indent=2)+'\n')
 print('Trace bytes',len(code),'inside executable zero padding; target instructions matched')
