//===- ABI.h - Values in registers and the calling convention ---*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include "IR/IR.h"
#include <bit>

namespace lamvil {
inline uint64_t alignTo(uint64_t v, uint64_t align) { return (v + align - 1) & -align; }
inline bool isInt32(int64_t v) { return v == int32_t(v); }

// A scalar in one register.
struct PartTy {
  // Bytes in memory.
  uint8_t size = 8;
  uint8_t bits = 64;
  bool is_fp = false;
  bool is64() const { return bits > 32; }
  // An integer whose operations need it extended first.
  bool isNarrow() const { return !is_fp && bits != 32 && bits != 64; }
  // Whether memory operands and mov have this size.
  bool hasExactSize() const { return bits == 8u * size && std::has_single_bit(size); }
};
constexpr PartTy i32{4, 32, false}, i64{8, 64, false}, f64{8, 64, true}, v128{16, 128, true};

// A type as one to four parts with their offsets in memory. If it is in
// memory, the parts only say how it is passed.
struct ValueTy {
  PartTy parts[4];
  uint8_t offsets[4] = {};
  uint8_t num_parts = 0;
  bool in_memory = false;
  bool is_x87 = false;
  bool is_known = false;
  // Bytes that a load reads.
  uint32_t size = 0;
  bool isScalar() const { return num_parts == 1 && !in_memory; }
};

// Where the calling convention puts a part of an argument or return value.
struct ABIPart {
  uint32_t value; // number of the argument
  PartTy ty;
  uint8_t part = 0;
  Reg reg = NoReg; // or, if NoReg, on the stack at stack_offset
  // The integer register that also has a floating-point argument of a variadic call, with ms_abi.
  Reg also_in = NoReg;
  Extension extension = Extension::None;
  bool in_memory = false, is_x87 = false, is_byval = false;
  // On the stack without padding to 8 bytes.
  bool is_packed = false;
  uint32_t stack_offset = 0;
  // byval: bytes of the object.
  uint32_t size = 0;
};

// Slices of abi_parts.
struct Signature {
  uint32_t first = 0, num_args = 0, num_results = 0, stack_size = 0;
  // Of the stack pointer at the call.
  uint32_t stack_align = 16;
  const char *unsupported = nullptr;
  bool is_known = false;
  // ABIInfo::convention
  CallConv convention = CallConv::Default;
};

// The types and signatures of a module.
class ABITable {
public:
  // `has_vectors`: the code generator has registers for vectors of 128 bits. `max_parts`: values with more are in
  // memory.
  explicit ABITable(ModuleInfo &m, bool has_vectors = false, unsigned max_parts = 2)
      : m(m), has_vectors(has_vectors), max_parts(max_parts) {}
  const ValueTy &typeOf(TypeId t);
  // The types of the arguments are in arg_types. Those from `num_named` on are
  // the variable ones of a variadic call.
  Signature computeSignature(TypeId result, const ABIInfo &abi, uint32_t num_named = ~0u) {
    return m.target.isAArch64() ? computeAArch64Signature(result, abi, num_named) : computeX86Signature(result, abi);
  }
  Signature computeCallSignature(TypeId result, const CallInfo &call) {
    // Modules of the bridge, which are for x86-64, have other numbers in `signature`.
    const ABIInfo &abi = m.abis[call.abi];
    const bool has_unnamed = m.target.isAArch64() && abi.is_vararg;
    return computeSignature(result, abi, has_unnamed ? m.abis[call.signature].num_params : ~0u);
  }
  // That of a call that is not variadic, by call info.
  Signature &signatureOf(uint32_t call) {
    while (signatures.size() <= call)
      signatures.push({});
    return signatures[call];
  }
  std::span<const ABIPart> argsOf(const Signature &s) const { return abi_parts.slice(s.first, s.num_args); }
  std::span<const ABIPart> resultsOf(const Signature &s) const {
    return abi_parts.slice(s.first + s.num_args, s.num_results);
  }
  // The symbol of a library function, a new one if the module has none.
  uint32_t librarySymbol(std::string_view name);
  // The function of the C library named `name` with the suffix `suffix`, if
  // not 0. Empty if lamvil knows no such function. The characters are static.
  static std::string_view mathFunction(std::string_view name, char suffix);

protected:
  ModuleInfo &m;
  OwnedVec<ABIPart> abi_parts;
  OwnedVec<TypeId> arg_types;

private:
  Signature computeX86Signature(TypeId result, const ABIInfo &abi);
  Signature computeAArch64Signature(TypeId result, const ABIInfo &abi, uint32_t num_named);
  const bool has_vectors;
  const unsigned max_parts;
  bool flatten(TypeId t, uint64_t offset, ValueTy &ty);
  OwnedVec<ValueTy, TypeId> value_types;
  OwnedVec<Signature> signatures;
  OwnedVec<uint32_t> library_symbols;
};

// The element of the ConstSplat `v`, repeated to 64 bits.
uint64_t splatBits(const ModuleInfo &m, const Func &f, OpId v);
} // namespace lamvil
