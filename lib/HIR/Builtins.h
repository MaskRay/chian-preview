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
  // Arguments: constants for the NeonForm, the lane and the number of vectors, a pointer to the first one of the
  // result, a pointer to the memory, and for NeonLane the vectors whose other elements stay.
  NeonLoad,
  // Arguments: the constants, a pointer to the memory with the type of a pointer to a vector, the vectors.
  NeonStore,
  // Arguments: a constant that says whether elements whose index is outside the table are those of the next argument,
  // or else 0; that vector, the one to four vectors of the table, the indices.
  NeonTable,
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

// Which elements of the memory the vectors have: element i of vector k is number i * n + k, or k, or k for only one
// lane, or the vectors follow each other.
enum NeonForm : uint8_t { NeonWhole, NeonCopies, NeonLane, NeonConsecutive };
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
