//===- X86ABI.cpp - The calling convention of the psABI -------------------===//
#include "Target/X86/X86ABI.h"
#include "CodeGen/ABI.h"

namespace lamvil {
Signature ABITable::computeX86Signature(TypeId result, const ABIInfo &abi) {
  Signature s;
  s.first = abi_parts.size();
  s.is_known = true;
  s.unsupported = abi.unsupported;
  s.convention = abi.convention;
  const bool preserves_none = abi.convention == CallConv::PreserveNone;
  if (preserves_none && abi.is_vararg)
    s.unsupported = "variadic preserve_none";
  const bool is_ms = abi.convention == CallConv::MS;
  // The caller reserves places for the arguments in registers.
  if (is_ms)
    s.stack_size = 32;
  const std::span<const Reg> gp = preserves_none ? std::span<const Reg>(preserve_none_arg_gp) : arg_gp;
  unsigned num_gp = 0, num_fp = 0;
  auto on_stack = [&](ABIPart &p, uint64_t size, uint64_t align) {
    p.stack_offset = alignTo(s.stack_size, align);
    s.stack_size = p.stack_offset + size;
  };
  for (uint32_t i = 0; i != arg_types.size(); ++i) {
    ParamInfo param = i < abi.num_params ? m.params[abi.first_param + i] : ParamInfo{};
    const ValueTy ty = typeOf(arg_types[i]);
    ABIPart p{.value = i, .ty = i64, .extension = param.extension, .in_memory = ty.in_memory, .is_x87 = ty.is_x87};
    if (param.is_byval) {
      p.is_byval = true;
      p.size = param.size;
      s.stack_align = std::max(s.stack_align, 1u << param.align);
      on_stack(p, alignTo(param.size, 8), std::max(8u, 1u << param.align));
      abi_parts.push(p);
      continue;
    }
    if (ty.is_x87) {
      on_stack(p, 16, 16);
      abi_parts.push(p);
      continue;
    }
    if (!ty.num_parts && ty.size)
      s.unsupported = "argument type";
    if (is_ms) {
      if (ty.num_parts != 1 || ty.size > 8 || (abi.is_vararg && ty.parts[0].is_fp && ty.size != 8)) {
        s.unsupported = "argument type of ms_abi";
        continue;
      }
      p.ty = ty.parts[0];
      if (p.ty.bits == 1 && p.extension == Extension::None)
        p.extension = Extension::Zero;
      if (i < std::size(ms_arg_gp)) {
        p.reg = p.ty.is_fp ? Reg(XMM0 + i) : ms_arg_gp[i];
        p.also_in = p.ty.is_fp && abi.is_vararg ? ms_arg_gp[i] : Reg(NoReg);
      } else {
        on_stack(p, 8, 8);
      }
      abi_parts.push(p);
      continue;
    }
    // An i128 is not split between registers and the stack.
    bool is_split = m.types[arg_types[i]].kind == TypeKind::WideInt && ty.num_parts == 2;
    bool fits = !is_split || num_gp + 2 <= gp.size();
    if (!fits)
      s.stack_size = alignTo(s.stack_size, 16);
    for (unsigned j = 0; j != ty.num_parts; ++j) {
      p.part = j;
      p.ty = ty.parts[j];
      p.reg = NoReg;
      if (p.ty.bits == 1 && p.extension == Extension::None)
        p.extension = Extension::Zero;
      if (p.ty.is_fp ? num_fp < 8 : fits && num_gp < gp.size())
        p.reg = p.ty.is_fp ? XMM0 + num_fp++ : gp[num_gp++];
      else
        on_stack(p, p.ty.size == 16 ? 16 : 8, p.ty.size == 16 ? 16 : 8);
      abi_parts.push(p);
    }
  }
  s.num_args = abi_parts.size() - s.first;

  const ValueTy ty = typeOf(result);
  const TypeInfo &type = m.types[result];
  // Two of them are the parts of a complex number.
  const bool is_x87_pair = type.kind == TypeKind::Struct && type.num_fields == 2 &&
                           typeOf(m.fields[type.first_field].type).is_x87 &&
                           typeOf(m.fields[type.first_field + 1].type).is_x87;
  if (ty.is_x87 || is_x87_pair)
    for (uint8_t i = 0; i != 1 + is_x87_pair; ++i)
      abi_parts.push({.value = 0, .ty = v128, .part = i, .in_memory = true, .is_x87 = true});
  else if (!ty.num_parts && ty.size)
    s.unsupported = "return type";
  num_gp = num_fp = 0;
  for (unsigned i = 0; i != ty.num_parts; ++i) {
    ABIPart p{.value = 0, .ty = ty.parts[i], .part = uint8_t(i), .extension = abi.result, .in_memory = ty.in_memory};
    p.reg = p.ty.is_fp ? XMM0 + num_fp++ : num_gp++ ? RDX : RAX;
    if (p.ty.bits == 1 && p.extension == Extension::None)
      p.extension = Extension::Zero;
    abi_parts.push(p);
  }
  s.num_results = abi_parts.size() - s.first - s.num_args;
  // An empty slice stays valid when the array shrinks.
  if (s.first == abi_parts.size())
    s.first = 0;
  return s;
}

void emitIndirectBranch(X86Encoder &e, const ModuleInfo &m, bool is_call, Reg callee, bool is_notrack) {
  if (m.retpoline_thunk != ~0u) {
    if (callee != R11)
      e.inst(x86::MOVmr, 8, callee, R11);
    return e.branch(is_call, m.retpoline_thunk);
  }
  if (!m.indirect_thunks.empty()) {
    if (m.pads_thunks && callee >= R8)
      e.imm(0x2e, 1);
    return e.branch(is_call, m.indirect_thunks[callee]);
  }
  if (is_notrack)
    e.imm(0x3e, 1);
  e.inst(is_call ? x86::CALL : x86::JMP, 8, callee);
  if (!is_call && m.hardens_jumps)
    e.inst(x86::INT3);
}

void emitReturn(X86Encoder &e, const ModuleInfo &m) {
  if (m.return_thunk == ~0u) {
    e.inst(x86::RET);
    if (m.hardens_returns)
      e.inst(x86::INT3);
    return;
  }
  if (m.pads_thunks)
    e.imm(0x2e, 1);
  e.branch(/*is_call=*/false, m.return_thunk);
}
} // namespace lamvil
