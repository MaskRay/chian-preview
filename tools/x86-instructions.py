#!/usr/bin/env python3
"""Writes lib/Target/X86/X86Instructions.inc from the output of
    llvm-tblgen -dump-json -I llvm/include -I llvm/lib/Target/X86 llvm/lib/Target/X86/X86.td
for the opcodes of lib/Target/X86/X86Opcodes.def:
    tools/x86-instructions.py X86.json > lib/Target/X86/X86Instructions.inc
"""
import json, os, re, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
opcodes = subprocess.run(
    [os.environ.get('CXX', 'c++'), '-E', '-P', f'-I{root}/lib', '-xc++', '-'],
    input='#define X86OP(N) @N@\n#define LAMVILOP(N) @+N@\n#include "Target/X86/X86Opcodes.def"\n',
    text=True, capture_output=True, check=True).stdout
opcodes = re.findall(r'@\s*(\+?)\s*(\w+)\s*@', opcodes)
records = json.load(open(sys.argv[1]))

REG64 = {'A': 'RAX', 'B': 'RBX', 'C': 'RCX', 'D': 'RDX'}
FIXED = {'EFLAGS': ('EFLAGS', 0), 'RSI': ('RSI', 0), 'RDI': ('RDI', 0), 'XMM0': ('XMM0', 0)}
for letter, reg in REG64.items():
    FIXED[f'{letter}L'], FIXED[f'{letter}X'] = (reg, 'sub_8bit'), (reg, 'sub_16bit')
    FIXED[f'E{letter}X'], FIXED[f'R{letter}X'] = (reg, 'sub_32bit'), (reg, 0)
# The floating-point environment is not modeled.
UNMODELED = {'MXCSR', 'RSP', 'SSP'}
CLASSES = {'GR8', 'GR16', 'GR32', 'GR64', 'GR64_TC', 'FR32', 'FR64', 'VR128'}

# The immediates that may be the address of a symbol.
SYMBOLIC = {'MOV32ri', 'MOV64ri', 'MOV64ri32', 'MOV32mi', 'MOV64mi32', 'ADD64ri32', 'ADD64mi32', 'SUB64ri32',
            'SUB64mi32', 'AND64ri32', 'OR64ri32', 'XOR64ri32', 'CMP64ri32', 'CMP64mi32', 'TEST64ri32'}

# The instructions whose last register source allocation may read from memory
# instead. Conversions between floating-point types and square roots are
# missing: from memory they depend on what the register held before. So are
# divisions, which have a state of their own.
FOLDED = '''POPCNT32rr POPCNT64rr LZCNT32rr LZCNT64rr TZCNT32rr TZCNT64rr ANDN32rr ANDN64rr ADD32rr ADD64rr SUB32rr SUB64rr AND8rr OR8rr XOR8rr ADC32rr ADC64rr SBB32rr SBB64rr AND32rr AND64rr OR32rr
OR64rr XOR32rr XOR64rr IMUL32rr IMUL32rri IMUL64rr IMUL64rri32 MUL32r MUL64r IMUL32r IMUL64r CMOV32rr CMOV64rr
MOVSX32rr8 MOVSX32rr16 MOVSX64rr8 MOVSX64rr16 MOVSX64rr32 MOVZX32rr8 MOVZX32rr16 CMP8rr CMP16rr CMP32rr CMP64rr CMP8ri
CMP16ri CMP32ri CMP64ri32 TEST8ri TEST16ri TEST32ri TEST64ri32 ADDSSrr ADDSDrr SUBSSrr SUBSDrr MULSSrr MULSDrr DIVSSrr
DIVSDrr MINSSrr MINSDrr MAXSSrr MAXSDrr UCOMISSrr UCOMISDrr CVTSI2SSrr CVTSI2SDrr CVTSI642SSrr CVTSI642SDrr CVTTSS2SIrr
CVTTSD2SIrr CVTTSS2SI64rr CVTTSD2SI64rr CVTSS2SIrr CVTSD2SIrr CVTSS2SI64rr CVTSD2SI64rr ANDPSrr ANDNPSrr ORPSrr XORPSrr
UNPCKLPSrr UNPCKHPDrr SHUFPSrri SHUFPDrri CMPPSrri CMPPDrri RCPPSr RSQRTPSr'''.split()
FOLDED += [n for _, n in opcodes if re.fullmatch(
    r'(ADD|SUB|MUL|DIV|MIN|MAX)P[SD]rr|P(ADD|SUB|CMP|MUL|MADD|MIN|MAX|ACK|UNPCK)\w+rr|PSHUF\w+ri|CVTT?(DQ2P|P[SD]2)\w+rr|VFN?M\w+r|VPS\w+V[DQ]rr', n)]


def memoryForm(name):
    m = re.fullmatch(r'(.*?)(rr|r|)(ri|r|)(\d*)', name)
    for old, new in (('rri', 'rmi'), ('rr', 'rm'), ('ri', 'mi'), ('r', 'm')):
        m = re.fullmatch(rf'(.*){old}(\d*)', name)
        if m:
            return m[1] + new + m[2]


def field(r, name):
    x = r.get(name)
    return x.get('def') if isinstance(x, dict) else x


def bits(r, name):
    return sum(b << i for i, b in enumerate(r[name]))


class Builder:
    """What an operation reads and writes, in the order of its operands."""

    def __init__(self):
        self.specs, self.fields, self.reads, self.writes = [], [], 0, 0

    def spec(self, kind, index='-1', reg='0', sub='0', fixed='false', tied=-1, prop=-1, operand=-1):
        self.specs.append([kind, fixed, str(index), str(reg), str(sub), tied, prop, operand])
        return self.specs[-1]

    def read(self, kind, **args):
        self.reads += 1
        return self.spec(kind, index=self.reads - 1, **args)

    def write(self, kind, **args):
        self.writes += 1
        return self.spec(kind, index=self.writes - 1, **args)

    def prop(self, kind, prop, operand, cls='0'):
        self.fields.append((prop, cls))
        return self.spec(kind, prop=len(self.fields) - 1, operand=operand)


def fixedReg(reg):
    r, sub = FIXED[reg]
    return dict(reg=f'X86::{r}', sub=sub if sub else '0', fixed='true')


def describe(name):
    base = name.removesuffix('_INVOKE')
    r = records[base]
    form = field(r, 'Form')
    outs, ins = ([(a[0]['def'].removesuffix('orGR64'), a[1]) for a in r[l]['args']]
                 for l in ('OutOperandList', 'InOperandList'))
    uses, defs = ([a['def'] for a in r[l] if a['def'] not in UNMODELED] for l in ('Uses', 'Defs'))

    is_call = base.startswith(('CALL64', 'TLS_addr'))
    is_tail = base.startswith('TCRETURN')
    has_mem = any('mem' in t for t, _ in ins) and not base.startswith('LEA')
    stores_only = re.match(r'MOV(SS|SD|APS|UPS|HPD|\d+)?m[ri]|SETCCm|VASTART', base)
    loads_only = 'SrcMem' in form or re.match(r'(CMP|TEST|MUL|IMUL|DIV|IDIV)\d+m|TCRETURN', base)
    exchanges = base.startswith(('XCHG', 'LXADD', 'LCMPXCHG', 'LOCK_')) and has_mem
    load = has_mem and (exchanges or not stores_only)
    store = has_mem and (exchanges or not loads_only)
    effects = bool(re.match(r'I?DIV\d|TCRETURN|TRAP|INT3|MFENCE|PAUSE|VASTART', base))
    if base.startswith(('TRAP', 'INT3', 'MFENCE', 'PAUSE')):
        load = store = True
    if base == 'TRAP':
        store = False
    if is_call:
        load = store = base.startswith('CALL')
        uses, defs = [], ['RAX'] if base.startswith('TLS') else []
    if is_tail:
        store, uses, defs = False, [], []
    # Both results of a byte division are in AX, and the low byte of a byte
    # product is part of the product there.
    if 'AH' in defs:
        defs = ['AX' if d == 'AL' else d for d in defs if d != 'AH']
    if 'AL' in defs and 'AX' in defs:
        defs.remove('AL')

    b = Builder()
    if load or store or effects:
        b.read('ReadState')
    for reg in uses:
        b.read('ReadRegister', **fixedReg(reg))
    # A constraint names the two operands in either order.
    tied = {}
    for constraint in filter(None, r['Constraints'].split(',')):
        x, y = (side.strip() for side in constraint.split('='))
        tied[x], tied[y] = y, x
    index_of, addresses = {}, []
    targets = 0
    for i, (t, operand) in enumerate(ins, len(outs)):
        if t in CLASSES:
            index_of['$' + operand] = b.read('ReadRegister', reg=f'X86::{t}', operand=i)[2]
        elif 'mem' in t:
            b.prop('Address', 'Address', i, 'X86::GR64_TC' if t.endswith('_TC') else 'X86::GR64')
            addresses.append(b.specs.pop())
        elif t == 'ccode':
            b.prop('ConditionCode', 'ConditionCode', i)
        elif 'brtarget' in t:
            if is_call or is_tail:
                b.prop('CallTarget', 'ConstantAddress', i)
            else:
                b.spec('BranchTarget', operand=i)
                targets += 1
        elif 'imm' in t:
            # The bytes that a tail call removes are none.
            if not is_tail:
                b.prop('Immediate', 'IntOrConstantAddress' if name in SYMBOLIC else 'Int', i)
        elif t not in ('unknown', 'variable_ops'):
            raise SystemExit(f'{name}: operand {t}')
    b.specs += addresses
    if store or effects:
        b.write('WriteState')
    elif load:
        b.write('AntiDependencyState')
    for i, (t, operand) in enumerate(outs):
        b.write('WriteRegister', reg=f'X86::{t}', operand=i, tied=int(index_of.get(tied.get('$' + operand), -1)))
    for reg in defs:
        b.write('WriteRegister', **fixedReg(reg))
    if is_call:
        b.fields.append(('Clobbers', '0'))

    shape = 'None'
    if name != base:
        shape = 'Invoke'
    elif base == 'TRAP':
        shape = 'NoReturn'
    elif base == 'RET' or is_tail:
        shape = 'Exit'
    elif base == 'JMP64r':
        shape = 'Indirect'
    elif targets:
        shape = 'Conditional' if base == 'JCC_1' else 'Jump'
    is_extension = any(re.match(r'(Use|Has)(SSE3|SSSE3|SSE41|SSE42|AES|PCLMUL|SHA|CRC32)$', p['def'])
                       for p in r.get('Predicates', []))
    traits = [t for t, has in (
        ('Terminator', shape != 'None'), ('Clobbers', is_call), ('Call', is_call),
        ('Rematerializable', r['isReMaterializable']), ('AsCheapAsMove', r['isAsCheapAsAMove']),
        ('SideEffects', effects), ('MayLoad', load), ('MayStore', store), ('Extension', is_extension)) if has]
    return b, traits, shape


def encoding(name):
    r = records[name.removesuffix('_INVOKE')]
    form, ext = field(r, 'Form'), 0
    if form == 'MRM6X':
        form, ext = 'Digit', 6
    elif m := re.fullmatch(r'MRM(\d)([rm])', form):
        form, ext = 'DigitMem' if m[2] == 'm' else 'Digit', int(m[1])
    # The operand that only a VEX prefix has a place for.
    vex = 'NoVex'
    if field(r, 'OpEnc') == 'EncVEX':
        vex = 'VexMask' if field(r, 'ImmT') == 'Imm8Reg' else 'VexLast' if form.endswith('4VOp3') else 'VexFirst' if r['hasVEX_4V'] else 'VexNone'
        form = form.removesuffix('4VOp3')
    # The form of AVX that differs in the prefix and maybe in a register that it reads instead of the result.
    if (v := records.get('V' + name)) and field(v, 'OpEnc') == 'EncVEX' and field(r, 'Form') == field(v, 'Form'):
        same = all(field(r, f) == field(v, f) for f in ('OpMap', 'ImmT')) and bits(r, 'Opcode') == bits(v, 'Opcode')
        if same and r['hasREX_W'] == v['hasREX_W'] and field(r, 'OpPrefix').replace('NoPrfx', 'PS') == field(v, 'OpPrefix'):
            vex = 'AvxFirst' if v['hasVEX_4V'] else 'AvxNone'
    form = {'MRMDestReg': 'DestReg', 'MRMDestMem': 'DestMem', 'MRMSrcReg': 'SrcReg', 'MRMSrcMem': 'SrcMem',
            'MRMSrcRegCC': 'SrcReg', 'MRMSrcMemCC': 'SrcMem', 'MRMXrCC': 'Digit', 'MRMXmCC': 'DigitMem',
            'AddRegFrm': 'AddReg', 'RawFrm': 'Raw'}.get(form, form)
    if form in ('Pseudo', 'AddCCFrm') or 'BranchTarget' in str(describe(name)[0].specs) or name.startswith('CALL64pc'):
        return '{}'
    imm = {'NoImm': 0, 'Imm8Reg': 0, 'Imm8': 1, 'Imm16': 2, 'Imm32': 4, 'Imm32S': 4, 'Imm64': 8}[field(r, 'ImmT')]
    prefix = {'NoPrfx': 0, 'PS': 0, 'PD': 0x66, 'XS': 0xf3, 'XD': 0xf2}[field(r, 'OpPrefix')]
    data16 = ''
    if field(r, 'OpSize') == 'OpSize16':
        if prefix:
            data16 = ', 1'
        else:
            prefix = 0x66
    op_map = {'OB': 0, 'TB': 1, 'T8': 2, 'TA': 3}[field(r, 'OpMap')]
    return (f'{{Encoding::{form}, 0x{prefix:02x}, {op_map}, 0x{bits(r, "Opcode"):02x}, {ext}, '
            f'{r["hasREX_W"] and 1 or 0}, {r["hasLockPrefix"] and 1 or 0}, {imm}{data16 or (vex != "NoVex" and ", 0" or "")}'
            f'{vex != "NoVex" and ", Encoding::" + vex or ""}}}')


# What LLVM does not have.
def ownOperation(name):
    b = Builder()
    if name == 'SETCC32r':
        # The byte of a condition in a register whose other bits are zero.
        b.read('ReadRegister', reg='X86::GR32')
        b.read('ReadRegister', **fixedReg('EFLAGS'))
        b.prop('ConditionCode', 'ConditionCode', -1)
        b.write('WriteRegister', reg='X86::GR32', tied=0)
        return b, [], 'None'
    if name == 'INLINE_ASM':
        b.read('ReadState')
        b.prop('Address', 'Address', 0, 'X86::GR64')
        b.prop('Immediate', 'Int', 1)
        b.write('WriteState')
        b.fields.append(('Clobbers', '0'))
        return b, ['Clobbers', 'Call', 'ReadsAfterClobbers', 'SideEffects', 'MayLoad', 'MayStore'], 'None'
    if name == 'UNREACHABLE':
        b.read('ReadState')
        b.write('WriteState')
        return b, ['Terminator', 'NoCode', 'SideEffects', 'MayLoad'], 'NoReturn'
    return None


lists = {'OperandSpec': [], 'PropertyField': []}


def place(kind, items):
    """The slice of the array of `kind` that has the items."""
    if not items:
        return '{}'
    array, n = lists[kind], len(items)
    for i in range(len(array) - n + 1):
        if array[i:i + n] == items:
            break
    else:
        i = len(array)
        array += items
    return f'{{{"specs" if kind == "OperandSpec" else "fields"} + {i}, {n}}}'


rows = []
names = {name for _, name in opcodes}
for own, name in opcodes:
    if own and not name.endswith('_INVOKE'):
        described = ownOperation(name)
    else:
        described = describe(name) if records[name.removesuffix('_INVOKE')].get('Form') and not name.startswith(
            ('ADJCALLSTACK', 'LIFETIME')) else None
    if not described:
        rows.append(f'    {{.name = "{name}", .opcode = MOpcode::{name}}},')
        continue
    b, traits, shape = described
    specs = [f'{{OperandSpec::{k}, {fixed}, {index}, {reg}, {sub}, {tied}, {prop}, {operand}}}'
             for k, fixed, index, reg, sub, tied, prop, operand in b.specs]
    fields = [f'{{PropertyKind::{k}, {cls}}}' for k, cls in b.fields]
    fold = memoryForm(name) if name in FOLDED else 'NONE'
    assert fold in names, fold
    rows.append(f'    {{"{name}", MOpcode::{name}, {" | ".join("Trait::" + t for t in traits) or 0}, '
                f'ControlFlow::{shape}, {place("OperandSpec", specs)}, {place("PropertyField", fields)}, '
                f'MOpcode::{fold}, {"{}" if own else encoding(name)}}},')

print('// Written by tools/x86-instructions.py.')
print('constexpr OperandSpec specs[] = {')
print('\n'.join(f'    {s},' for s in lists['OperandSpec']))
print('};\nconstexpr PropertyField fields[] = {')
print('\n'.join(f'    {s},' for s in lists['PropertyField']))
print('};\n// The caller ends the table.\nconstexpr OperationName operations[] = {')
print('\n'.join(rows))
