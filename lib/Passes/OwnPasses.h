//===- OwnPasses.h - Passes that miniopt does not have ----------*- C++ -*-===//
#pragma once

#include "Passes/Passes.h"

namespace lamvil {
// Replaces the sizes of objects that are not known by -1, or by 0 if the least one is asked for. Returns whether there
// were any. With `is_early`, not those behind a loaded pointer, which later passes may find the store of, or behind a
// phi, which may lose the null of an allocation that cannot fail. With `keeps_arguments`, not those behind an argument,
// which can be known once the function is inlined.
bool resolveObjectSizes(Func &f, const ModuleInfo &m, bool is_early, bool keeps_arguments);

// Inserts code that computes the size that `query`, a call of Intrinsic::ObjectSize, asks for, and returns it; None
// and no code if the size cannot be known at run time either.
OpId emitObjectSize(Func &f, const ModuleInfo &m, OpId query);

// The first argument of a call of memcpy, strcpy and the like, which the call returns, or None.
OpId returnedArgument(const Func &f, const ModuleInfo &m, OpId call);

// The operands of a call with the size of the object that it returns, and with the count of elements of that size, or
// None.
struct Allocation {
  OpId size, count;
};
// From alloc_size of the callee, or from its name.
std::optional<Allocation> allocationOf(const Func &f, const ModuleInfo &m, OpId call);

// Whether the size of `symbol` is that of the object at it, or with `is_least` at most it.
bool hasObjectSize(const ModuleInfo &m, uint32_t symbol, bool is_least);

// Sets the elements of the functions that no live function or variable refers to, and returns the symbols of such
// variables. CallGraph::findDead() keeps each function that some initializer refers to.
OwnedVec<uint32_t> findDeadGlobals(const ModuleInfo &m, std::span<const Func> funcs, OwnedVec<bool> &is_dead);

// Adds debug records for the parameters that have a slot, with the value until the slot has it.
void recordArguments(Func &f, const ModuleInfo &m);

// Calls that are only expanded when no pass follows: __builtin_constant_p, and
// sqrt with errno.
class LowerCalls : Pass {
  Vec<OpId> is_constant, sqrts;
  Vec<OpId> worklist;
  Vec<bool, OpId> is_visited;
  Vec<BlockId> escapes;
  Vec<bool, BlockId> has_escaped;

  void expandSqrt(Func &f, OpId call);
  void markTailCalls(Func &f);
  bool isTailCall(const Func &f, OpId op) const;
  bool splitReturn(Func &f, BlockId b);

public:
  using Pass::Pass;
  // Changes the control flow. Returns whether SimplifyCFG has something to do.
  // Without `optimizes`, only what the code generators need.
  bool run(Func &f, const FunctionInfo &info, bool optimizes);
};

// -fstack-protector: stores the guard value above the slots that may overflow and checks it where the function returns
// or throws. A call in front of a check is no tail call.
class ProtectStack : Pass {
  struct Address {
    OpId op;
    uint64_t offset;
  };

  Vec<OpId> slots, exits;
  Vec<Address> worklist;
  TypeId pointer{};

  bool mayOverflow(const Func &f, OpId slot);
  void findExits(const Func &f);
  OpId readGuard(Func &f, OpId before);

public:
  using Pass::Pass;
  bool run(Func &f, StackProtector kind);
};

// Removes stores to memory that later stores on all paths overwrite before
// anything reads it, and those to a local object that is not read later.
class DeadStores : Pass {
  static constexpr uint32_t max_stores = 16, max_writers = 64, max_visited = 256;

  AliasAnalysis aa{m, temp};
  // What the ops after the current one write before they read it.
  Vec<MemoryRef> overwritten;
  // The same at the start of the blocks that were visited, and the part of each.
  Vec<MemoryRef> starts;
  Vec<Slice, BlockId> at_start;
  OpId object;
  // How ops use the current object. End: its lifetime starts or ends.
  enum class Use : uint8_t { None, Read, End };
  Vec<Use, OpId> use_of;
  Vec<OpId> pointers, writers, users, captures;
  enum Mark : uint8_t { HasUse = 1, AfterCapture = 2, Visited = 4 };
  Vec<uint8_t, BlockId> marks;
  Vec<BlockId> worklist;

  template <class F> void forget(F may_read) {
    for (uint32_t i = overwritten.size(); i--;)
      if (may_read(overwritten[i])) {
        overwritten[i] = overwritten.back();
        overwritten.pop();
      }
  }
  MemoryRef getWritten(const Func &f, OpId op) const;
  void joinSuccessors(const Func &f, BlockId b);
  bool visit(Func &f, BlockId b);
  bool findUses(const Func &f);
  bool isReadAfter(const Func &f, OpId writer, bool is_captured, BlockId to);
  bool isAfterCapture(const Func &f, OpId writer) const;
  bool sink(Func &f, OpId store);
  bool removeUnread(Func &f);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Merges blocks with the same ops that go to the same place, such as failed asserts that were inlined and the arms of a
// switch.
class MergeBlocks : Pass {
  // The index of an op in its block.
  Vec<uint32_t, OpId> place;

  uint32_t key(const Func &f, OpId v, BlockId b) const;
  uint64_t hash(const Func &f, BlockId b);
  bool isEqual(const Func &f, BlockId x, BlockId y) const;
  bool isReadOutside(const Func &f, BlockId b) const;
  void forgetVariables(Func &f, BlockId b, BlockId kept);

public:
  using Pass::Pass;
  // Returns whether a branch has only one target now.
  bool run(Func &f);
};

// A copy of an object whose parts were stored just before, such as the argument of push_back, becomes stores of the
// parts. One load of several parts would have to wait until they are in the cache.
class SplitCopies : Pass {
  static constexpr uint32_t max_size = 64, max_parts = 8, max_steps = 64;
  struct Part {
    OpId store;
    uint64_t offset;
  };

  AliasAnalysis aa{m, temp};
  Vec<Part> parts;

  bool findParts(const Func &f, OpId op, OpId pointer, uint64_t size);
  void storeParts(Func &f, OpId op, OpId pointer, unsigned align);

public:
  using Pass::Pass;
  void run(Func &f);
};

// Selects in a loop become branches if their condition comes late: a CPU that predicts the branch goes on with the
// value, while a select waits, and the next round of the loop with it. Loops with more than one level inside are not
// looked at, so that the time stays linear.
class ConvertSelects : Pass {
  static constexpr unsigned min_gain = 4, misprediction = 14;
  // The longest chain of dependent ops up to an op: with selects, and with predicted branches.
  struct Depth {
    unsigned now = 0, predicted = 0;
    // Which of the first 64 candidates in the loop the op depends on.
    uint64_t selects = 0;
  };

  Vec<Depth, OpId> depths;
  // The candidates whose condition depends on the result in the round before.
  uint64_t in_cycle = 0;
  Vec<BlockId> body;

  bool isCandidate(const Func &f, OpId op) const;
  bool isBisection(const Func &f, OpId op) const;
  bool isWorthIt(const Func &f);
  bool isLate(const Func &f, OpId op) const;
  void convert(Func &f, std::span<const OpId> group);

public:
  using Pass::Pass;
  void run(Func &f);
};

// Accesses to neighbours in memory that are one number become one access: loads
// of its bytes, and stores of constants, of its parts or of what was loaded
// from neighbours. After inlining, so that SROA sees the parts of an object.
class MergeAccesses : Pass {
  static constexpr uint32_t max_zeros = 64;
  // The stores that a load is compared with.
  static constexpr uint32_t max_passed = 8;
  // Neighbours that are stored one after the other.
  struct Row {
    enum Kind : uint8_t { Other, Constant, Copy, Part } kind;
    // What is stored to: the pointer without constant offsets, and that of the lowest byte.
    OpId to;
    int64_t offset;
    uint32_t size, num_stores;
    OpId lowest_store, last_store;
    uint64_t bits = 0;
    // Copy: the same for the loads. Part: the number, shifted to the right by shift.
    OpId from = OpId::None;
    int64_t from_offset = 0;
    OpId lowest_load = OpId::None, last_load = OpId::None;
    uint64_t shift = 0;
    // Part: the highest byte comes first.
    bool is_swapped = false;
  };
  struct Byte {
    OpId load;
    uint32_t position;
  };
  // Writes to memory before an op in its block, and ops.
  struct Place {
    uint32_t epoch, number;
  };

  AliasAnalysis aa{m, temp};
  Vec<Place, OpId> place;
  Vec<Row> rows;
  // Those of all rows.
  Vec<OpId> stores;
  Vec<OpId> ors;
  Vec<Byte> bytes;

  Row describe(const Func &f, OpId store) const;
  bool join(const Func &f, Row &a, const Row &b) const;
  void replaceStores(Func &f, const Row &row);
  bool flush(Func &f);
  bool mayRead(OpId op) const;
  bool collectBytes(const Func &f, OpId v, uint32_t shift);
  bool mergeLoads(Func &f, OpId root);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Strength reduction: an address in an innermost loop that is linear in the
// counters and has a product with a stride gets a phi, to which each iteration
// adds. One that x86 can add to a counter is split: what does not change is
// computed before the loop.
class StrengthReduction : Pass {
  // What an op of the loop is as a function of the counters.
  struct Value {
    // The number of ops, with repetitions; 0 if it is not known to be linear.
    uint32_t size = 0;
    // The ops do not wrap as signed numbers.
    bool is_exact = false;
    // With a factor that is no constant.
    bool has_product = false;
    // It adds something to the counters that is no constant.
    bool has_rest = false;
    // If this is not None, the value is counter * factor + offset + what does not change.
    OpId counter = OpId::None;
    uint64_t factor = 0, offset = 0;
    bool isLinear() const { return size; }
  };
  // A phi to which each iteration adds a constant.
  struct Variable {
    OpId phi;
    int64_t step;
  };

  Vec<bool> is_outer;
  Vec<Value, OpId> values;
  // Those of the current loop in the order of the program.
  Vec<OpId> linear;
  Vec<OpId> products, addresses, chosen;
  Vec<Variable> counters, pointers;
  // What was computed in the preheader.
  Vec<OpId> emitted;
  // Of each address: what does not change.
  Vec<OpId> rests;
  // The current loop, and the operand of its phis for the edge back.
  uint32_t loop = 0, latch = 0;
  BlockId preheader = BlockId::None;

  bool isInvariant(const Func &f, OpId v) const { return !li.contains(loop, f, v); }
  void setValue(OpId v, Value x) {
    values[v] = x;
    linear.push(temp, v);
  }
  bool runsOften(const Func &f, uint32_t i, uint32_t last) const;
  Value classify(const Func &f, OpId op) const;
  OpId climb(const Func &f, OpId v, uint32_t &num_ops) const;
  void choose(const Func &f, OpId v);
  OpId emit(Func &f, Opcode opc, TypeId type, std::initializer_list<OpId> operands, uint32_t extra = 0);
  OpId convert(Func &f, OpId v, TypeId t);
  enum Part : uint8_t { Start, Step, Rest };
  OpId evaluate(Func &f, OpId v, TypeId t, Part part);
  void split(Func &f, OpId v, OpId rest);
  bool splitAddresses(Func &f);
  void reduce(Func &f, BlockId header, OpId v);
  bool compareNext(Func &f, OpId phi);
  void findVariables(const Func &f, BlockId header);
  OpId widen(Func &f, Variable counter);
  bool eliminatePointers(Func &f, BlockId header);
  bool joinCounters(Func &f, BlockId header);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Computes in a narrower type if the result is the same: C has more functions and constants of double than of float.
//   fptrunc (fpext X * fpext Y) -> X * Y, fpext X < fpext Y -> X < Y
class NarrowFloats : Pass {
  bool isExtended(const Func &f, OpId v) const;
  OpId narrow(Func &f, OpId v, TypeId t) const;
  bool narrowResult(Func &f, OpId op);
  bool narrowComparison(Func &f, OpId op);
  bool narrowSign(Func &f, OpId op);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Makes the shortest trees of chains of additions, multiplications and logical
// operations: ((late + x) + y) + z -> ((x + y) + z) + late, and
// ((w + x) + y) + z -> (w + x) + (y + z).
class Reassociate : Pass {
  static constexpr uint32_t max_leaves = 32;
  // The depth of what the previous iteration of the loop computes.
  static constexpr uint32_t late = 1000;
  // The number of cycles from the start of the block to the result.
  Vec<uint32_t, OpId> depth;
  // The operands of the chain.
  Vec<OpId> leaves;
  // A value, and when it is ready.
  struct Ready {
    uint32_t depth;
    OpId op;
  };
  Vec<Ready> queue;

  bool isLink(const Func &f, OpId op) const;
  uint32_t depthOf(const Func &f, OpId op, OpId user) const;
  void findDepth(const Func &f, OpId op, bool is_loop);
  bool reorder(Func &f, OpId root);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Splits the vectors of loop vectorization into those of 128 bits that SSE2 or
// NEON has operations for, and replaces operations of the source that they lack.
class LowerVectors : Pass {
  using Parts = Vec<OpId>;
  struct Value {
    // Of pool.
    Slice parts;
    // Masks: the width of the integers, which are 0 where the mask is set if it is inverted.
    uint32_t mask_bits;
    bool is_inverted;
  };
  // A mask in another width, not inverted back.
  struct Conversion {
    OpId mask;
    uint32_t bits;
    // Of pool.
    Slice parts;
  };

  // Otherwise the instructions are those of SSE2, or of the extensions that the function may use.
  const bool has_neon = m.target.isAArch64();
  bool has_sse41 = false, has_sse42 = false, has_avx2 = false;
  Func *f = nullptr;
  void setFunction(Func &func);
  TypeId int64_type;
  // New ops are inserted before it.
  OpId at;
  Vec<OpId> pool;
  Vec<Value> values;
  // In values, or ~0.
  Vec<uint32_t, OpId> index_of;
  Vec<Conversion> conversions;
  // The operations to erase.
  Vec<OpId> old;
  // The vectors are those of the source. Only masks and some operations are lowered then.
  bool is_source = false;

  OpId emit(Opcode opc, TypeId type, std::initializer_list<OpId> operands, unsigned flags = 0, uint32_t extra = 0);
  TypeId vectorOf(TypeId element);
  OpId getInt(TypeId type, uint64_t v);
  OpId getSplat(uint32_t bits, uint64_t v);
  OpId getPoison(TypeId type);
  bool isMask(TypeId t) const;
  uint32_t elementBits(TypeId t) const;
  uint32_t numElements(TypeId t) const;
  uint32_t elementBitsOf(OpId v) const;
  OpId cast(OpId v, TypeId element);
  OpId castToInt(OpId v, uint32_t bits);
  OpId shuffle(OpId a, OpId b, std::initializer_list<uint32_t> mask);
  OpId shuffle(OpId a, OpId b, uint32_t count, uint32_t (*index)(uint32_t, uint32_t));
  OpId interleave(OpId a, OpId b, uint32_t bits, bool is_high);
  OpId narrow(OpId a, OpId b, uint32_t bits);
  OpId invert(OpId mask);
  OpId blend(OpId mask, OpId t, OpId e);

  Parts copy(std::span<const OpId> parts);
  Parts copy(Slice s) { return copy(pool.slice(s)); }
  bool isLowered(OpId v) const;
  Parts partsOf(OpId v);
  void define(OpId op, const Parts &parts, uint32_t mask_bits = 0, bool is_inverted = false);
  uint32_t maskBits(OpId v) const;
  Parts maskOf(OpId v, uint32_t bits, bool *is_inverted = nullptr);
  Parts operandMask(OpId cond, uint32_t bits, uint32_t count, bool *is_inverted = nullptr);
  OpId extract(OpId v, uint32_t i);
  OpId splat(OpId v);
  OpId splatElements(OpId v);
  OpId splatOf(OpId v) const;
  OpId buildByShuffle(TypeId element, std::span<const OpId> elements);
  Parts build(TypeId element, std::span<const OpId> elements);
  void scalarize(OpId op);

  OpId compare(Opcode opc, unsigned flags, OpId a, OpId b);
  OpId compareInts(bool is_equal, OpId a, OpId b);
  OpId shiftSigned(OpId shifted, OpId sign);
  Parts extend(const Parts &x, uint32_t from, uint32_t to, uint32_t count, bool is_signed);
  Parts truncate(const Parts &x, uint32_t from, uint32_t to);
  OpId halfOf(OpId v, bool is_high);
  Parts widen(Opcode opc, const Parts &x, uint32_t count, TypeId element);
  OpId joinHalves(OpId a, OpId b);
  Parts convertInts(const Parts &x, uint32_t count, TypeId element);
  OpId reverse(OpId v, uint32_t count);
  OpId insertElement(OpId v, OpId x, uint32_t i);

  void lowerAccess(OpId op);
  void lowerMaskLogic(OpId op);
  void lowerCompare(OpId op);
  bool lowerMinMax(OpId op);
  void lowerSelect(OpId op);
  void lowerShift(OpId op);
  void lowerBinary(OpId op);
  void lowerCast(OpId op);
  void lowerInsert(OpId op);
  Parts permute(OpId a, OpId b, std::span<const uint32_t> mask);
  void lowerShuffle(OpId op);
  void lowerExtract(OpId op);
  void lowerPhi(OpId op);
  void lower(OpId op);

  bool isVector(OpId v) const;
  bool needsLowering(OpId op) const;
  void lowerOld(OpId op);
  void finish();

public:
  using Pass::Pass;
  void run(Func &func, uint32_t first_op);
  void runOnSource(Func &func);
};
} // namespace lamvil
