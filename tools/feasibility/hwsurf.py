#!/usr/bin/env python3
"""Count functions that touch DS hardware (I/O registers, palette, VRAM, OAM), per module.
Input: a full dsd disassembly (dsd dis -c decomp/config/arm9/config.yaml -a <dir>); keep it outside the repo.
Usage: python3 tools/feasibility/hwsurf.py [asm_dir]   (default ~/dos-mister/feas-asm)"""
import re,glob,collections,os,sys
ASM=os.path.expanduser(sys.argv[1] if len(sys.argv) > 1 else '~/dos-mister/feas-asm')
def cat(v):
    if 0x4000000<=v<0x4000060 or 0x4000064<=v<0x4000070: return '2D engine A'
    if 0x4001000<=v<0x4001070: return '2D engine B'
    if v==0x4000060 or 0x4000320<=v<0x40006A4: return '3D engine'
    if 0x40000B0<=v<0x40000F0: return 'DMA'
    if 0x4000100<=v<0x4000110: return 'timers'
    if 0x4000130<=v<0x4000138: return 'keypad'
    if 0x4000180<=v<0x4000190 or 0x4100000<=v<0x4100004: return 'IPC (ARM7: sound, touch, save)'
    if 0x40001A0<=v<0x40001C0 or 0x4100010<=v<0x4100014: return 'cartridge'
    if 0x4000204<=v<0x4000220 or v==0x4000300 or v==0x4000304: return 'system (IRQ, power, memctl)'
    if 0x4000240<=v<0x4000250: return 'VRAM/WRAM banks'
    if 0x4000280<=v<0x40002C0: return 'div/sqrt unit'
    if 0x4000000<=v<0x5000000: return 'other I/O'
    if 0x5000000<=v<0x6000000: return 'palette RAM'
    if 0x6000000<=v<0x7000000: return 'VRAM'
    if 0x7000000<=v<0x8000000: return 'OAM'
    return None
fstart=re.compile(r'^\s*(arm|thumb)_func_start\s+(\S+)')
word=re.compile(r'\.word\s+(0x[0-9a-fA-F]+)')
imm=re.compile(r'#(0x[0-9a-fA-F]+)')
per_mod=collections.OrderedDict(); main_addr=[]
for f in sorted(glob.glob(ASM+'/*.s')):
    mod=re.search(r'@(\w+?)_\d+\.s$',f).group(1)
    funcs=collections.OrderedDict(); cur=None
    for line in open(f,errors='replace'):
        m=fstart.match(line)
        if m: cur=m.group(2); funcs[cur]=set(); continue
        if cur is None: continue
        for v in word.findall(line)+[x for x in imm.findall(line) if 'mov' in line]:
            c=cat(int(v,16))
            if c: funcs[cur].add(c)
    if not funcs: continue
    per_mod[mod]=funcs
tot=collections.Counter(); allf=0; hwf=0
print('%-6s %6s %6s  %s'%('module','funcs','hw','categories (functions touching each)'))
for mod,funcs in per_mod.items():
    c=collections.Counter(x for s in funcs.values() for x in s)
    n=len(funcs); h=sum(1 for s in funcs.values() if s); allf+=n; hwf+=h; tot.update(c)
    print('%-6s %6d %6d  %s'%(mod,n,h,', '.join('%s %d'%kv for kv in c.most_common())))
    if mod=='main':
        for name,s in funcs.items():
            if s:
                m=re.search(r'([0-9a-fA-F]{8})',name); 
                if m: main_addr.append(int(m.group(1),16))
print('TOTAL functions %d, touching hardware %d (%.1f%%)'%(allf,hwf,100*hwf/allf))
for k,v in tot.most_common(): print('  %-34s %d'%(k,v))
main_addr.sort()
if main_addr:
    print('main: hw-touching functions by 64 KiB block:')
    b=collections.Counter(a>>16 for a in main_addr)
    for k in sorted(b): print('  0x%04X0000 %d'%(k,b[k]))
