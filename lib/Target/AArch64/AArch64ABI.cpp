//===- AArch64ABI.cpp - The calling convention of AAPCS64 and Apple -------===//
#include "CodeGen/ABI.h"
#include "Target/AArch64/AArch64Encoder.h"

namespace lamvil {
Signature ABITable::computeAArch64Signature(TypeId result, const ABIInfo &abi, uint32_t num_named) {
  constexpr unsigned num_arg_regs = 8;
  Signature s;
  s.first = abi_parts.size();
  s.is_known = true;
  s.unsupported = abi.unsupported;
  s.convention = abi.convention;
  const bool preserves_none = abi.convention == CallConv::PreserveNone;
  const bool is_apple = m.target.isMacOS();
  unsigned num_gp = 0, num_fp = 0;
  // Of the attribute preserve_none: x20 to x28, and then x0 to x7, which are the only ones for 8 and 16 bits. The
  // next ones would be x10 to x15 and x9.
  uint32_t used = 0;
  auto preserve_none_register = [&](PartTy ty) -> Reg {
    const bool is_narrow = ty.bits <= 8 || ty.bits == 16;
    for (Reg r = is_narrow ? a64::X0 : 20; r != a64::X0 + 8; r = r == 28 ? a64::X0 : r + 1)
      if (!(used >> r & 1))
        return used |= 1u << r, r;
    return NoReg;
  };
  // The rest of a group whose first member is on the stack; its members have no padding between them.
  unsigned num_packed = 0;
  auto on_stack = [&](ABIPart &p, uint64_t size, uint64_t align) {
    p.stack_offset = alignTo(s.stack_size, align);
    s.stack_size = p.stack_offset + size;
  };
  for (uint32_t i = 0; i != arg_types.size(); ++i) {
    const ParamInfo param = i < abi.num_params ? m.params[abi.first_param + i] : ParamInfo{};
    const ValueTy ty = typeOf(arg_types[i]);
    const bool is_variable = is_apple && i >= num_named;
    ABIPart p{.value = i, .ty = i64, .extension = param.extension, .in_memory = ty.in_memory};
    if (param.is_sret && !preserves_none) {
      p.reg = a64::X8;
      abi_parts.push(p);
      continue;
    }
    if (param.is_byval) {
      p.is_byval = true;
      p.size = param.size;
      if (param.align > 4)
        s.unsupported = "argument alignment";
      on_stack(p, param.size, 1u << param.align);
      abi_parts.push(p);
      continue;
    }
    if (!ty.num_parts && ty.size)
      s.unsupported = "argument type";
    // Other than Apple, AAPCS64 puts an i128 in registers from an even one on.
    const bool is_wide = m.types[arg_types[i]].kind == TypeKind::WideInt && ty.num_parts == 2;
    if (is_wide && !is_apple && !preserves_none)
      num_gp += num_gp & 1;
    // What does not fit into the registers that are left takes them all away.
    const unsigned num_needed = std::max<unsigned>(ty.num_parts, param.num_grouped);
    if (ty.num_parts)
      if (unsigned &num = ty.parts[0].is_fp ? num_fp : num_gp; !is_variable && num + num_needed > num_arg_regs)
        num = num_arg_regs;
    const bool is_packed_after = num_packed && num_packed--;
    for (unsigned j = 0; j != ty.num_parts; ++j) {
      p.part = j;
      p.ty = ty.parts[j];
      p.reg = NoReg;
      if (p.ty.bits == 1 && p.extension == Extension::None)
        p.extension = Extension::Zero;
      if (preserves_none && !p.ty.is_fp && (p.reg = preserve_none_register(p.ty)) != NoReg) {
        abi_parts.push(p);
        continue;
      }
      unsigned &num = p.ty.is_fp ? num_fp : num_gp;
      if (!is_variable && num < num_arg_regs && (p.ty.is_fp || !preserves_none)) {
        p.reg = (p.ty.is_fp ? a64::V0 : a64::X0) + num++;
      } else {
        p.is_packed = p.ty.size < 8 && std::has_single_bit(p.ty.size) &&
                      ((is_apple && !is_variable) || is_packed_after || param.num_grouped);
        const uint64_t size = p.is_packed ? p.ty.size : std::max<uint64_t>(p.ty.size, 8);
        const bool is_padded = is_wide || (!is_packed_after && (!is_apple || is_variable));
        on_stack(p, size, j ? 1 : is_wide ? 16 : is_padded ? std::max<uint64_t>(size, 8) : size);
        if (param.num_grouped)
          num_packed = param.num_grouped - 1;
      }
      abi_parts.push(p);
    }
  }
  s.num_args = abi_parts.size() - s.first;
  if (preserves_none && (s.stack_size || abi.is_vararg))
    s.unsupported = "preserve_none with arguments on the stack";

  const ValueTy ty = typeOf(result);
  const TypeInfo &type = m.types[result];
  if (!ty.num_parts && ty.size && type.kind == TypeKind::Struct && type.num_fields <= 4) {
    // Three or four numbers in floating-point registers.
    for (uint32_t i = 0; i != type.num_fields; ++i) {
      const ValueTy field = typeOf(m.fields[type.first_field + i].type);
      if (field.num_parts != 1 || !field.parts[0].is_fp)
        s.unsupported = "return type";
      abi_parts.push(
          {.value = 0, .ty = field.parts[0], .part = uint8_t(i), .reg = Reg(a64::V0 + i), .in_memory = true});
    }
  } else if (!ty.num_parts && ty.size) {
    s.unsupported = "return type";
  }
  num_gp = num_fp = 0;
  for (unsigned i = 0; i != ty.num_parts; ++i) {
    ABIPart p{.value = 0, .ty = ty.parts[i], .part = uint8_t(i), .extension = abi.result, .in_memory = ty.in_memory};
    p.reg = p.ty.is_fp ? a64::V0 + num_fp++ : a64::X0 + num_gp++;
    if (p.ty.bits == 1 && p.extension == Extension::None)
      p.extension = Extension::Zero;
    if (ty.num_parts > 2 && !p.ty.is_fp)
      s.unsupported = "return type";
    abi_parts.push(p);
  }
  s.num_results = abi_parts.size() - s.first - s.num_args;
  // An empty slice stays valid when the array shrinks.
  if (s.first == abi_parts.size())
    s.first = 0;
  return s;
}
} // namespace lamvil
