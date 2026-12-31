//===- Evaluate.h - The values of constant expressions ----------*- C++ -*-===//
#pragma once

#include "HIR/Builtins.h"
#include "HIR/HIR.h"
#include "Support/SoftFloat.h"
#include <optional>

namespace lamvil::hir {
struct ConstantObject;

// A value that is known before the program runs.
struct ConstantValue {
  enum Kind : uint8_t {
    // Also a pointer without a base.
    Int,
    // bits, in the format of the type.
    Float,
    // bits and imaginary: each as the element type says.
    Complex,
    // The address of decl, literal or label + bits.
    Address,
  } kind = Int;
  unsigned __int128 bits = 0, imaginary = 0;
  const Decl *decl = nullptr;
  // A String or CompoundLiteral node of the body.
  NodeId literal = NodeId::None;
  // Address, while a program runs in the compiler: it is in this object, and not in decl or literal.
  ConstantObject *object = nullptr;
  // The address of this label is subtracted.
  const Label *minus = nullptr;

  bool isBase() const { return decl || literal != NodeId::None; }
};

FloatFormat formatOf(QualType t);
// Of a scalar to a scalar. Returns false if the result is not known.
bool castValue(const ConstantValue &from, QualType from_type, QualType to, ConstantValue &out);
// Of numbers of the type `type`, or complex ones with it as their element type.
bool foldBinary(NodeKind op, const ConstantValue &a, const ConstantValue &b, QualType type, QualType result,
                ConstantValue &out);

// Whether `out`, the wrapped result of foldBinary for numbers of a signed type, is not the exact one.
bool overflows(NodeKind op, const ConstantValue &a, const ConstantValue &b, const ConstantValue &out);
// Whether constant expressions of the standard cannot have the result of a Shl.
bool losesBits(const Node &shift, const ConstantValue &a, const ConstantValue &b, QualType type);
// Whether `out`, the result of foldBinary for floating-point numbers of the type `type`, has a value but is no constant
// expression: that of a division by zero, and NaN.
bool isUndefined(NodeKind op, const ConstantValue &b, const ConstantValue &out, QualType type);

// Of LLVM's FPClassTest.
enum : unsigned {
  SignalingNaN = 1,
  AnyNaN = 3,
  AnyInfinity = 0x204,
  AnyNormal = 0x108,
  AnySubnormal = 0x90,
  AnyZero = 0x60,
};
unsigned classOf(FloatFormat format, unsigned __int128 v);
// The value of a call with values as its arguments, which have `types`.
bool foldCall(Builtin id, std::span<const ConstantValue> args, std::span<const QualType> types, QualType result,
              ConstantValue &out);

// Whether the evaluation surely has no side effects.
bool isPure(const Body &body, NodeId n);

// The value of __builtin_object_size for an object that is not known.
uint64_t unknownObjectSize(const Body &body, const Node &call);

// Evaluates nodes without side effects.
class Evaluator {
  const Body &body;
  // C++: numbers with a sign that overflow are no constant, and neither are the results of reinterpret_cast and
  // addresses outside of an object.
  const bool checks_overflow;
  // What __builtin_constant_p does not know yet is no constant.
  const bool is_final;
  // GNU C: names of const variables are their values.
  const bool reads_const;

  // The variable that the body initializes, and who asks for its value.
  const Variable *const variable = nullptr;
  const Evaluator *const outer = nullptr;

  Evaluator(const Variable &v, const Evaluator &outer);
  bool lvalue(NodeId n, ConstantValue &out);
  bool binary(const Node &n, ConstantValue &out);

public:
  explicit Evaluator(const Body &body, bool checks_overflow = false, bool is_final = false, bool reads_const = false)
      : body(body), checks_overflow(checks_overflow), is_final(is_final), reads_const(reads_const) {}
  // Of a scalar or complex type. Returns false if it is not constant.
  bool evaluate(NodeId n, ConstantValue &out);
  // The address of an object.
  bool address(NodeId n, ConstantValue &out) { return lvalue(n, out); }
  std::optional<bool> asCondition(NodeId n);
};
} // namespace lamvil::hir
