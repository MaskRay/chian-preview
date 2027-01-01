//===- Builtins.h - Functions that the compiler knows -----------*- C++ -*-===//
#pragma once

#include "Lex/Token.h"

namespace lamvil::hir {
enum class Builtin : uint16_t {
  None,
#define LIBRARY(name, type) name,
#define BUILTIN(name, type) name,
#define OTHER(name, type) name,
#include "HIR/Builtins.def"
  // Nodes that no name stands for. a op b in the type of the result pointer, which the second argument gives.
  AddWithOverflow,
  SubWithOverflow,
  MulWithOverflow,
  // The second argument is a mask of classes, as LLVM's FPClassTest.
  IsFPClass,
  // Arguments: the vectors, then a constant for each element of the result, -1 for any.
  ShuffleVector,
  ConvertVector,
  // See Intrinsic::NeonInstruction. Arguments: the constant word, then the vectors.
  NeonInstruction,
  // Arguments: the address and the order, as __ATOMIC_RELAXED and its like, then the operands.
  AtomicLoad,
  AtomicStore,
  // Address, order, AtomicOperation, whether the result is the new value, operand.
  AtomicRMW,
  // Address, order, address of the expected value, new value.
  AtomicCompareExchange,
  // Address, order, expected value, new value; the result is whether they were equal, or the old value.
  SyncCompareAndSwap,
  SyncValueCompareAndSwap,
  // A function of libatomic for objects of any size. Arguments: the Builtin with its name, the size, then its others.
  AtomicLibraryCall,
};

enum class AtomicOperation : uint8_t { Exchange, Add, Sub, And, Nand, Or, Xor };

struct BuiltinInfo {
  const char *name;
  // See Builtins.def.
  const char *type;
  // It is a function of the library, too.
  bool is_library;
};

inline bool isNoReturn(Builtin b) { return b == Builtin::abort || b == Builtin::exit || b == Builtin::_exit; }
const BuiltinInfo &builtinInfo(uint16_t id);
// Sets Identifier::builtin of their names.
void addBuiltins(IdentifierTable &identifiers, const LangOptions &lang);
} // namespace lamvil::hir
