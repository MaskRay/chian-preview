#!/usr/bin/env python3
"""check-instructions.py EXPECTED DISASSEMBLY: that the bytes of instructions-test are the instructions it names.
DISASSEMBLY is from llvm-mc -show-inst."""
import re
import sys

numbers = {}
for n, names in enumerate(('RAX EAX AX AL', 'RCX ECX CX CL', 'RDX EDX DX DL', 'RBX EBX BX BL', 'RSP ESP SP SPL',
                           'RBP EBP BP BPL', 'RSI ESI SI SIL', 'RDI EDI DI DIL')):
    numbers |= dict.fromkeys(names.split(), n + 1)
for n in range(8, 16):
    numbers |= dict.fromkeys((f'R{n}', f'R{n}D', f'R{n}W', f'R{n}B'), n + 1)
for n in range(16):
    numbers[f'XMM{n}'] = n + 17

decoded = []
for line in open(sys.argv[2]):
    if m := re.search(r'<MCInst #\d+ (\w+)', line):
        decoded.append((m[1], []))
    if m := re.search(r'<MCOperand (?:Reg:(\w*)|Imm:(-?\d+))>', line):
        decoded[-1][1].append(f'i{m[2]}' if m[2] else f'r{numbers.get(m[1], 0)}')
decoded = iter(decoded)


def mnemonic(name):
    """Without what tells the forms of an instruction for some immediates apart, and names for the same one."""
    name = re.sub(r'^L(?=XADD|CMPXCHG)|_Int$|_alt$|^LOCK_', '', name)
    name = {'MOVDI2SSrr': 'MOVDI2PDIrr', 'MOV64toSDrr': 'MOV64toPQIrr', 'MOVSS2DIrr': 'MOVPDI2DIrr',
            'MOVSDto64rr': 'MOVPQIto64rr'}.get(name, name)
    name = re.sub(r'(?<=\d)i(8|16|32)$', 'ri', name)
    name = re.sub(r'(?<=XADD\d\d)rm$|(?<=XADD8)rm$|(?<=CMPXCHG\d\d)rm$|(?<=CMPXCHG8)rm$', '', name)
    return re.sub(r'(?<=[rm]i)(8|32)$|(?<=\d[rm])1$', lambda m: 'i' if m[0] == '1' else '', name)


def width(name, operands):
    if re.match(r'SH|SA|RO|BT|PS|SHUF|PSHUF|CMPS|CMPP|PCLMUL|DPP|MPSADBW|INSERTPS|AESKEY|PINSR|PEXTR|\w+8[rm]', name):
        return 8
    return 16 if '16' in name else 32 if '32' in name and '64' not in name else 64


errors = count = 0
for line in open(sys.argv[1]):
    text, data = line.rstrip('\n').split(' |')
    name, *operands = text.split()
    wanted = []
    for x in operands:
        if m := re.fullmatch(r'm(\d+)\+(\d+)\*(\d+)\+(-?\d+)', x):
            wanted += [f'r{m[1]}', f'i{m[3]}', f'r{m[2]}', f'i{m[4]}', 'r0']
        else:
            wanted.append(x)
    found, got = next(decoded)
    # Prefixes on their own, and what breaks the dependence on the old value of a register.
    while found.endswith('_PREFIX') or (found == 'XORPSrr' != name):
        found, got = next(decoded)
    # A lea of a plain register is a move.
    if name == 'LEA64r' and wanted[2:] == ['i1', 'r0', 'i0', 'r0']:
        name, wanted = 'MOV64rr', wanted[:2]
    if re.search(r'\di\d+$', found):
        got = ['r1'] * (len(wanted) - 1) + got
    if re.search(r'\d[rm]1$', found):
        got.append('i1')
    if found.endswith('_Int') and len(got) == len(wanted) + 1:
        del got[0]
    mask = (1 << width(name, wanted)) - 1
    for l in wanted, got:
        if l and l[-1][0] == 'i':
            l[-1] = f'i{int(l[-1][1:]) & mask}'
    count += 1
    if mnemonic(found) != mnemonic(name) or got != wanted:
        errors += 1
        print(f'{text}:{data} is {found} {got}')
if next(decoded, None):
    sys.exit('more instructions than expected')
if errors or not count:
    sys.exit(f'{errors} of {count} are wrong')
