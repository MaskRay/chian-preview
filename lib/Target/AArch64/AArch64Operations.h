//===- AArch64Operations.h - Operands of AArch64 operations -----*- C++ -*-===//
#pragma once

#include "Machine/MIR.h"
#include "Target/AArch64/Registers.h"

namespace lamvil::mir::a64_forms {
using enum A64::RegClass;
using Kind = OperandSpec::KindTy;

struct Form {
  OperandSpec specs[8] = {};
  uint8_t num_specs = 0;
  PropertyField fields[3] = {};
  uint8_t num_fields = 0;
  unsigned traits = 0;
  ControlFlow shape = ControlFlow::None;
  uint8_t num_operands = 0, num_results = 0, num_mc_operands = 0;

  constexpr Form &add(const OperandSpec &s) {
    specs[num_specs++] = s;
    return *this;
  }
  constexpr Form &read(uint8_t c) {
    return add({.kind = Kind::ReadRegister,
                .index = int8_t(num_operands++),
                .reg_or_class = c,
                .mc_operand = int8_t(num_mc_operands++)});
  }
  constexpr Form &write(uint8_t c, int8_t mc_operand = 0, int8_t tied_to = -1) {
    return add({.kind = Kind::WriteRegister,
                .index = int8_t(num_results++),
                .reg_or_class = c,
                .tied_to = tied_to,
                .mc_operand = mc_operand});
  }
  constexpr Form &readFlags() {
    return add(
        {.kind = Kind::ReadRegister, .is_fixed_reg = true, .index = int8_t(num_operands++), .reg_or_class = A64::NZCV});
  }
  constexpr Form &writeFlags() {
    return add(
        {.kind = Kind::WriteRegister, .is_fixed_reg = true, .index = int8_t(num_results++), .reg_or_class = A64::NZCV});
  }
  constexpr Form &readState() { return add({.kind = Kind::ReadState, .index = int8_t(num_operands++)}); }
  constexpr Form &writeState() { return add({.kind = Kind::WriteState, .index = int8_t(num_results++)}); }
  constexpr Form &orderState() { return add({.kind = Kind::AntiDependencyState, .index = int8_t(num_results++)}); }
  constexpr Form &field(Kind kind, PropertyField f) {
    fields[num_fields] = f;
    return add({.kind = kind, .field = int8_t(num_fields++), .mc_operand = int8_t(num_mc_operands++)});
  }
  constexpr Form &imm() { return field(Kind::Immediate, {PropertyKind::Int}); }
  constexpr Form &condition() { return field(Kind::ConditionCode, {PropertyKind::ConditionCode}); }
  constexpr Form &mem() { return field(Kind::Address, {PropertyKind::Address, GR64}); }
  constexpr Form &clobbers() {
    fields[num_fields++] = {PropertyKind::Clobbers};
    return *this;
  }
  constexpr Form &trait(unsigned t) {
    traits |= t;
    return *this;
  }
  constexpr Form &flow(ControlFlow s) {
    shape = s;
    return s == ControlFlow::None ? *this : trait(Trait::Terminator);
  }
};

// The number of the operand that a result defines comes first.
constexpr Form withResult() {
  Form f;
  f.num_mc_operands = 1;
  return f;
}
constexpr Form operation(uint8_t d, std::initializer_list<uint8_t> sources) {
  Form f = withResult();
  for (uint8_t c : sources)
    f.read(c);
  return f.write(d);
}
constexpr Form unary(uint8_t c) { return operation(c, {c}); }
constexpr Form binary(uint8_t c) { return operation(c, {c, c}); }
constexpr Form ternary(uint8_t c) { return operation(c, {c, c, c}); }
constexpr Form unaryImm(uint8_t c) { return withResult().read(c).imm().write(c); }
constexpr Form binaryImm(uint8_t c) { return withResult().read(c).read(c).imm().write(c); }
// The result is in the register of the first source.
constexpr Form tied(uint8_t c) { return withResult().read(c).read(c).read(c).write(c, 0, 0); }
constexpr Form extended() { return withResult().read(GR64).read(GR32).imm().write(GR64); }
constexpr Form binaryFlags(uint8_t c) { return binary(c).writeFlags(); }
constexpr Form unaryImmFlags(uint8_t c) { return unaryImm(c).writeFlags(); }
constexpr Form binaryCarry(uint8_t c) { return withResult().read(c).read(c).readFlags().write(c).writeFlags(); }
constexpr Form compare(uint8_t c) { return Form().read(c).read(c).writeFlags(); }
constexpr Form compareImm(uint8_t c) { return Form().read(c).read(c).imm().writeFlags(); }
constexpr Form compareExtended() { return Form().read(GR64).read(GR32).imm().writeFlags(); }
constexpr Form compareWithImm(uint8_t c) { return Form().read(c).imm().writeFlags(); }
constexpr Form compareWithZero(uint8_t c) { return Form().read(c).writeFlags(); }
// The condition, then the flags if it does not hold.
constexpr Form conditionalCompare(uint8_t c) {
  return Form().read(c).read(c).condition().imm().readFlags().writeFlags();
}
// The immediate operand is above the flags.
constexpr Form conditionalCompareImm(uint8_t c) { return Form().read(c).condition().imm().readFlags().writeFlags(); }
constexpr Form selectOrZero(uint8_t c) { return withResult().read(c).condition().readFlags().write(c); }
constexpr Form select(uint8_t c) { return withResult().read(c).read(c).condition().readFlags().write(c); }
constexpr Form set(uint8_t c) { return withResult().condition().readFlags().write(c); }
constexpr Form constant(uint8_t c) {
  return withResult().imm().write(c).trait(Trait::Rematerializable | Trait::AsCheapAsMove);
}
constexpr Form address() { return withResult().mem().write(GR64).trait(Trait::Rematerializable); }

constexpr Form load(uint8_t c) {
  return withResult().readState().mem().orderState().write(c).trait(Trait::Rematerializable | Trait::MayLoad);
}
constexpr Form store(uint8_t c) { return Form().readState().mem().read(c).writeState().trait(Trait::MayStore); }
constexpr Form storeZero() { return Form().readState().mem().writeState().trait(Trait::MayStore); }
constexpr unsigned memory = Trait::MayLoad | Trait::MayStore;
constexpr Form atomicLoad(uint8_t c) {
  return withResult().readState().read(GR64).imm().writeState().write(c).trait(memory);
}
constexpr Form atomicStore(uint8_t c) { return Form().readState().read(c).read(GR64).imm().writeState().trait(memory); }
// rt, rs, [rn]
constexpr Form atomicUpdate(uint8_t c) {
  return withResult().readState().read(c).read(GR64).imm().writeState().write(c).trait(memory);
}
// The number in memory comes out where the expected one was.
constexpr Form compareAndSwap(uint8_t c) {
  return withResult().readState().read(c).read(c).read(GR64).imm().writeState().write(c, 0, 1).trait(memory);
}
constexpr Form effect() { return Form().readState().writeState().trait(Trait::SideEffects | memory); }
constexpr Form prefetch() { return Form().readState().read(GR64).imm().writeState().trait(memory); }

constexpr Form trap() {
  return Form().readState().writeState().trait(Trait::SideEffects | Trait::MayLoad).flow(ControlFlow::NoReturn);
}
constexpr Form conditionalBranch() {
  return Form()
      .readFlags()
      .add({.kind = Kind::BranchTarget, .mc_operand = 0})
      .field(Kind::ConditionCode, {PropertyKind::ConditionCode})
      .flow(ControlFlow::Conditional);
}
constexpr Form indirectBranch() { return Form().read(GR64).flow(ControlFlow::Indirect); }
constexpr unsigned call_traits = Trait::Clobbers | Trait::Call | memory;
constexpr Form call(ControlFlow shape) {
  return Form()
      .readState()
      .field(Kind::CallTarget, {PropertyKind::ConstantAddress})
      .writeState()
      .clobbers()
      .trait(call_traits)
      .flow(shape);
}
constexpr Form callRegister(ControlFlow shape) {
  return Form().readState().read(GR64).writeState().clobbers().trait(call_traits).flow(shape);
}
constexpr Form inlineAsm() {
  return Form().readState().mem().imm().writeState().clobbers().trait(call_traits | Trait::SideEffects);
}
constexpr Form tailCall() {
  return Form()
      .readState()
      .field(Kind::CallTarget, {PropertyKind::ConstantAddress})
      .writeState()
      .trait(Trait::SideEffects)
      .flow(ControlFlow::Exit);
}
constexpr Form tailCallRegister() {
  return Form().readState().read(GR64_TC).writeState().trait(Trait::SideEffects).flow(ControlFlow::Exit);
}

#define A64OP(Name, F, Word, Fields) inline constexpr Form form_##Name = F;
#include "Target/AArch64/AArch64Operations.def"
} // namespace lamvil::mir::a64_forms
