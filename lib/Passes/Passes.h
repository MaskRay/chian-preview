//===- Passes.h - Function passes ------------------------------*- C++ -*-===//
#pragma once

#include "Passes/LoadSpeculation.h"
#include "Passes/Loops.h"
#include "Passes/Memory.h"
#include "Passes/SSARepair.h"
#include "Passes/Simplify.h"
#include <vector>

namespace lamvil {
struct PassContext;
struct Statistics;

// An object is made for one run: its arrays are in `temp`, which is reset
// afterwards.
class Pass {
protected:
  ModuleInfo &m;
  Temp &temp;
  DomTree &dt;
  LoopInfo &li;
  Statistics &stats;

  // The low bits of `v` as a constant of the integer type `t`.
  OpId getInt(Func &f, TypeId t, uint64_t v) const {
    return f.getConst(Opcode::ConstInt, t, v & lowBits(m.types[t].bits));
  }

public:
  explicit Pass(PassContext &c);
};

// Replaces stack slots by values.
class Mem2Reg {
  struct Var {
    OpId alloca;
    // Type of the first access; other accesses are cast.
    TypeId type;
    bool promotable, has_type;
    // Heads of the lists of blocks with a store, and with a load before any
    // store.
    uint32_t defs, exposed_uses;
    // Last block that was added to each list.
    uint32_t last_def, last_use;
    // Range in debug_records.
    uint32_t first_record, end_record;
  };
  // A load or store of a slot.
  struct Access {
    OpId op;
    uint32_t var;
  };
  struct Link {
    uint32_t value, next;
  };
  struct NewPhi {
    OpId phi;
    uint32_t var, next;
  };
  struct Scope {
    uint32_t leave, mark;
  };
  struct Undo {
    uint32_t var;
    OpId old;
  };

  ModuleInfo &m;
  Temp &temp;
  Vec<Var> vars;
  // Index into vars of the slot that a load or store accesses.
  Vec<uint32_t, OpId> var_of;
  uint32_t num_marked = 0;
  // By block; access_ends: the end of the range of each.
  Vec<Access> accesses;
  Vec<uint32_t> access_ends;
  Vec<Link> links;
  // Heads of the lists of phis that this pass adds to a block.
  Vec<uint32_t> block_phis;
  Vec<NewPhi> new_phis;
  // Stamps by block: one more than the variable that set them last.
  Vec<uint32_t> live_in, is_def, has_phi;
  Vec<uint32_t> worklist;
  Vec<OpId> current;
  Vec<Undo> undo_log;
  Vec<Scope> scopes;
  // Those of the promoted slots.
  Vec<DebugRecord> debug_records;

  void access(uint32_t v, TypeId type, bool is_store, uint32_t n);
  bool markAccesses(const Func &f, uint32_t v);
  bool collect(Func &f, const DomTree &dt);
  void placePhis(Func &f, DomTree &dt, uint32_t v);
  void rename(Func &f, const DomTree &dt);

public:
  // Those that run could not promote.
  Vec<OpId> slots;

  Mem2Reg(ModuleInfo &m, Temp &temp) : m(m), temp(temp) {}
  // Whether one cast turns `from` into `to` and keeps all bits.
  bool canConvert(TypeId from, TypeId to) const;
  // `f` has no unreachable blocks. Keeps the control flow.
  bool run(Func &f, DomTree &dt);
};

// Splits stack slots into the parts that are accessed separately, then
// promotes them.
class SROA : Pass {
  // The pointer alloca + offset; none is any other value.
  struct Pointer {
    uint32_t alloca = ~0u, offset = 0;
  };
  struct Alloca {
    OpId op;
    uint32_t size;
    // keep: some use is not understood. locked: an op of this round, of
    // another alloca, replaced one of the uses.
    bool keep = false, locked = false;
    // Head of a list in slices.
    uint32_t first_slice = ~0u;
  };
  // An access of bytes [begin, end).
  struct Slice {
    uint32_t alloca, begin, end;
    OpId op;
    uint32_t next = ~0u;
  };
  struct Partition {
    uint32_t begin, end;
    TypeId type;
    // has_elements: some access is one element of the vector type, or some
    // bytes of the integer.
    bool promotable, has_type, is_read, has_elements;
    OpId new_alloca;
    // The bits that some access writes, of the first 64.
    uint64_t written = 0;
  };

  Mem2Reg mem2reg{m, temp};
  LoadSpeculation speculation{m, temp};
  Vec<Pointer, OpId> pointers;
  Vec<Alloca> allocas;
  Vec<Slice> slices;
  // Those of the slot that is split.
  Vec<Slice> slot_slices;
  // Loads and stores of structs.
  Vec<Slice> structs;
  // Whether some select has a pointer into a slot.
  bool has_selects = false;
  Vec<OpId> worklist;
  Vec<Partition> partitions;
  // Those of the slot that is split.
  Vec<DebugRecord> debug_records;
  // The ops that use the slot in replaceByConstant().
  Vec<OpId> readers, erased;

  Pointer pointer(OpId v) const { return uint32_t(v) < pointers.size() ? pointers[v] : Pointer(); }
  void keep(OpId v) {
    if (Pointer p = pointer(v); p.alloca != ~0u)
      allocas[p.alloca].keep = true;
  }
  void addSlice(Slice s, bool is_struct);
  void addSlice(OpId op, OpId ptr, uint64_t size, bool is_struct);
  void visit(Func &f, UseRef u);
  void collect(Func &f);
  bool speculateLoads(Func &f);
  bool splitStructs(Func &f);
  void makePartitions(Func &f, std::span<const Slice> s);
  bool canPromote(Func &f, Partition &p, std::span<const Slice> s);
  OpId offsetPointer(Func &f, OpId before, OpId ptr, uint64_t offset);
  void addRecords(Func &f, uint32_t begin, uint32_t end, OpId value, bool is_address, OpId after, BlockId b);
  void rewriteMemIntrinsic(Func &f, const Slice &s);
  void rewriteElement(Func &f, const Slice &s, const Partition &p);
  bool split(Func &f, uint32_t a, std::span<const Slice> s);
  bool splitAll(Func &f, bool &again);
  bool replaceByConstant(Func &f, OpId slot);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Folds branches, merges blocks and turns small branches into selects.
class SimplifyCFG : Pass {
  Vec<BlockId> rpo;
  // Whether an edge from a block that is not before it enters the block.
  Vec<bool, BlockId> is_header;

  void findHeaders(const Func &f, const Vec<BlockId> &order);
  void branchTo(Func &f, BlockId b, uint32_t i);
  bool simplifyPhis(Func &f, BlockId b);
  bool switchToBranch(Func &f, BlockId b);
  bool shiftCases(Func &f, BlockId b);
  bool foldTerminator(Func &f, BlockId b);
  bool mergeSuccessor(Func &f, BlockId b);
  bool skipEmptyBlock(Func &f, BlockId b);
  bool phisStayLocal(const Func &f, BlockId b) const;
  bool skipBranchOnPhi(Func &f, BlockId b);
  // A store of a block that is speculated, and the one before it.
  OpId cond_store, last_store;

  bool canSpeculate(Func &f, BlockId b, BlockId pred, BlockId succ, unsigned &budget);
  bool foldToSelect(Func &f, BlockId b);
  bool sinkStore(Func &f, BlockId b);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Replaces ops by equal ones that dominate them: Briggs, Cooper and Simpson,
// "Value Numbering", in one walk over the dominator tree. Loads are equal if
// the latest write that can reach them is the same.
class GVN : Pass {
  struct Entry {
    uint32_t hash;
    // A Store stands for a load of what it stores.
    OpId leader;
    // Loads, and calls that read memory: the state of the memory.
    uint32_t state;
    // The access that was the leader before, in older_accesses, or ~0.
    uint32_t older;
  };
  struct OlderAccess {
    OpId op;
    uint32_t next;
  };

  AliasAnalysis aa{m, temp};
  MemorySSA mssa{temp};
  // Open addressing; a free slot has no leader. One entry for a key is
  // enough: a leader that dominates the current op would have been found
  // before one in a finished subtree was added.
  Vec<Entry> table;
  Vec<OlderAccess> older_accesses;
  // What a load finds in memory: what `access` read or wrote, or what is there
  // at the start of joins[join]. Neither if that is not known.
  struct Source {
    OpId access = OpId::None;
    uint32_t join = ~0u;
  };
  struct Join {
    uint32_t block;
    OpId pointer;
    // One for each predecessor.
    uint32_t first_source;
    // The value there, once it is known.
    OpId value;
    // The predecessor of the block of the load from which the search came.
    uint32_t way = ~0u;
  };
  Vec<Join> joins;
  Vec<Source> sources;
  // A load that finds in memory what is there at the start of `block`. This
  // depends on the end of a loop, which the walk has not seen.
  struct LoopLoad {
    OpId op;
    uint32_t block;
  };
  Vec<LoopLoad> loop_loads;
  // What replaces a loop load, which stays until the end, as it may be a leader.
  Vec<OpId, OpId> merged;
  Source findSource(const Func &f, OpId pointer, TypeId type, uint32_t state, uint32_t block);
  bool findSources(Func &f, OpId op, bool is_walk_done);
  OpId valueOf(Func &f, Source s, OpId op);
  void addLeader(const Func &f, Entry &e, OpId op, uint32_t state, uint32_t hash);

  bool isEqual(const Func &f, const Entry &e, OpId op, uint32_t state) const;
  uint32_t hash(const Func &f, OpId op, uint32_t state) const;
  template <class Fn> Entry &probe(uint32_t hash, Fn matches);
  Entry &find(const Func &f, OpId op, uint32_t state, uint32_t hash);
  // Whether `e` is in use and its leader dominates `block`.
  bool isAvailable(const Func &f, const Entry &e, uint32_t block) const;
  OpId findLeader(Func &f, OpId op, uint32_t state);
  OpId addressBefore(const Func &f, OpId load, uint32_t i) const;
  void replace(Func &f, OpId op, OpId by);
  struct Edge {
    BlockId from, to;
  };
  // The last block of the walk that accessed memory through the pointer.
  Vec<uint32_t, OpId> accessed_in;
  bool isAccessed(const Func &f, OpId v, uint32_t block) const;
  void recordAccess(Func &f, OpId pointer, uint32_t block);
  // A comparison with a constant that is true in and below a block.
  struct Fact {
    ValueRange range;
    uint32_t block;
    // The one before about the same value, or ~0.
    uint32_t next;
  };
  Vec<Fact> facts;
  // The last fact about a value, or ~0.
  Vec<uint32_t, OpId> facts_of;
  bool isKnown(const Func &f, OpId v) const;
  int decide(OpId x, const ValueRange &is_true, const ValueRange &is_false, uint32_t block) const;
  OpId decide(Func &f, OpId op, uint32_t block);
  bool replaceBelow(Func &f, Edge e, OpId v, OpId by);
  bool propagateEquality(Func &f, Edge e, OpId cond, bool is_true, unsigned depth = 4);
  bool visit(Func &f, OpId op, uint32_t &state);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Replaces ops by cheaper or simpler ones, in one walk in reverse post-order.
// An op is folded again until nothing applies; its users come later.
class InstCombine : Pass {
public:
  enum Fold {
#define FOLD(Name) Name,
#include "Passes/Folds.def"
    NumFolds
  };
  using Pass::Pass;
  bool run(Func &f);

private:
  LoadSpeculation speculation{m, temp};

  // How deep possibleBits() and canNarrow() look into operands.
  static constexpr unsigned max_depth = 5;

  bool isInt(TypeId t) const { return m.types[t].kind == TypeKind::Int; }
  unsigned width(const Func &f, OpId v) const { return m.types[f[v].type].bits; }
  void eraseIfDead(Func &f, OpId v);
  void remove(Func &f, OpId op);
  bool replace(Func &f, OpId op, Fold kind, OpId by);
  bool change(Func &f, OpId op, Fold kind, Opcode opc, unsigned flags, std::initializer_list<OpId> operands,
              uint32_t extra = 0);
  OpId insertNot(Func &f, OpId before, OpId v);

  uint64_t possibleBits(const Func &f, OpId v, unsigned depth = 0) const;
  struct Assumed {
    OpId phi;
    const Assumed *next;
  };
  bool isNonNegative(const Func &f, OpId v, const Assumed *assumed = nullptr, unsigned depth = 0) const;
  bool canNarrow(const Func &f, OpId v, unsigned bits, unsigned depth) const;
  OpId narrow(Func &f, OpId before, OpId v, TypeId t);
  bool givesSwappedBytes(const Func &f, OpId v, uint64_t mask, int by, OpId &x, uint32_t &found, unsigned depth) const;
  bool foldByteSwap(Func &f, OpId op);
  bool foldTrunc(Func &f, OpId op);
  OpId skipUnread(const Func &f, OpId v, uint64_t mask) const;
  bool dropUnread(Func &f, OpId op, uint64_t mask, unsigned depth = 0);
  bool foldBinary(Func &f, OpId op);
  bool foldFloat(Func &f, OpId op);
  bool foldCast(Func &f, OpId op);
  bool foldICmp(Func &f, OpId op);
  bool foldICmpConstant(Func &f, OpId op);
  bool foldRangeTests(Func &f, OpId op, OpId a, OpId b, bool is_and);
  bool foldSelect(Func &f, OpId op);
  bool foldGEP(Func &f, OpId op);
  bool splitOffset(Func &f, OpId op);
  bool foldPhi(Func &f, OpId op);
  bool foldPow(Func &f, OpId op);
  bool foldMemcmp(Func &f, OpId op);
  bool foldCall(Func &f, OpId op);
  bool foldBranch(Func &f, OpId op);
  bool fold(Func &f, OpId op);
  bool visit(Func &f, OpId op);
};

// Copies the header of a loop that tests at the top to the preheader. The test
// is at the bottom then, and what follows the header runs whenever the
// preheader does.
class LoopRotate : Pass {
  struct Rotation {
    BlockId header, preheader;
    // End in copies.
    uint32_t copies_end;
  };
  // A value of the header and the one of the first iteration.
  struct Copy {
    OpId original, first;
  };

  Vec<Rotation> rotations;
  Vec<Copy> copies;
  Vec<OpId, OpId> first_of;
  SSARepair repair{dt, temp};

  bool canRotate(const Func &f, uint32_t loop) const;
  void rotate(Func &f, uint32_t loop);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Lets the predecessors for which a branch is decided skip it. Those that lead
// to one successor share a copy of the block.
class JumpThreading : Pass {
  // LLVM's jump-threading-threshold.
  static constexpr uint32_t max_size = 6;
  struct Threaded {
    uint32_t blocks_end, num_live_outs;
  };

  SSARepair repair{dt, temp};
  Vec<bool, BlockId> is_header;
  // Whether a block has copies since the dominator tree was computed.
  Vec<bool, BlockId> is_threaded;
  // By predecessor of the current block: the successor, or none.
  Vec<uint32_t> ways;
  // By op of the current block: its value in the current copy.
  Vec<OpId, OpId> copies;
  Vec<OpId> operands, live_outs;
  Vec<Threaded> threaded;
  // For each threaded block: the copies, then the block.
  Vec<BlockId> copy_blocks;
  // For each threaded block: the live-outs in each copy, then the live-outs.
  Vec<OpId> values;

  OpId getCopy(const Func &f, BlockId b, OpId v) const { return f[v].block == b ? copies[v] : v; }
  bool mayBeKnown(const Func &f, BlockId b, OpId v) const;
  bool mayFold(const Func &f, BlockId b, OpId v, unsigned depth) const;
  OpId lookUp(Func &f, BlockId b, OpId v, BlockId p) const;
  OpId evaluate(Func &f, BlockId b, OpId v, uint32_t i, unsigned depth);
  bool collect(const Func &f, BlockId b);
  void copyFor(Func &f, BlockId b, uint32_t way);
  bool thread(Func &f, BlockId b);
  void repairUses(Func &f);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Replaces a call of the function itself just before it returns by a branch to
// its start. A value that is added to the result of the call, or multiplied or
// the like, goes to an accumulator, which each return adds to its value.
class TailRecursion : Pass {
  struct Site {
    // first: what uses the result of the call, unless that is returned.
    OpId call, first;
  };

  AliasAnalysis aa{m, temp};
  Vec<Site> sites;
  Vec<Edge> edges;
  // Dead: none.
  Opcode accumulator = Opcode::Dead;

  bool canReuseFrame(const Func &f);
  bool findCall(const Func &f, BlockId b);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Cooper and Lu, "Register Promotion in C Programs": keeps what a loop stores
// to one address in a value, and stores it after the loop. If something else in
// the loop may read the memory, the stores stay and only the loads go.
class RegisterPromotion : Pass {
  struct Access {
    OpId op;
    uint32_t block;
  };

  AliasAnalysis aa{m, temp};
  Mem2Reg mem2reg{m, temp};
  // The accesses of the loop in question. None: promoted.
  Vec<Access> accesses;
  Vec<uint32_t> members;
  Vec<BlockId> exits;
  Vec<bool> has_store, is_done;
  // The alignment of the accesses that promote() creates.
  unsigned align = 0;
  // The variables in the memory that a loop keeps in a slot.
  Vec<DebugRecord> debug_records;
  // By debug record. The later ones are in no loop that is still to visit.
  Vec<BlockId> record_blocks;

  enum class Kind : uint8_t { None, Loads, All };
  bool isAlwaysRun(const Func &f, uint32_t loop, uint32_t n) const;
  Kind canPromote(const Func &f, uint32_t loop, uint32_t at, bool may_stop);
  void promote(Func &f, uint32_t loop, OpId store, Kind kind);
  void moveVariables(Func &f, uint32_t loop, OpId store, OpId slot);
  bool visit(Func &f, uint32_t loop);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// What the callers of a finished function need to know about it.
struct InlineSummary {
  // What a call saves if it passes a constant, or the address of a slot.
  struct Saving {
    // At most, as it depends on the constant.
    int if_constant;
    int if_slot;
  };
  struct Site {
    OpId call;
    float frequency;
    // The calls that were inlined to get a copied call.
    uint32_t history;
  };
  // It has something that cannot be copied.
  bool is_fixed = false;
  int cost = 0;
  // Raises the threshold for a callee that is one block, or has vectors.
  uint32_t bonus_percent = 0;
  uint32_t num_returns = 0;
  // The bytes of its slots.
  uint64_t stack_size = 0;
  // In reverse post-order.
  OwnedVec<BlockId> blocks;
  // The calls that may be inlined.
  OwnedVec<Site> sites;
  // One for each parameter.
  OwnedVec<Saving> savings;
};

// The direct calls between the functions of a module, before any pass.
class CallGraph {
  ModuleInfo &m;
  std::span<const Func> funcs;
  // What one function refers to, some of it several times.
  struct References {
    OwnedVec<uint32_t> functions;
    // Symbols, of the uncaptured variables only.
    OwnedVec<uint32_t> read, written;
  };
  std::vector<References> references;

public:
  static constexpr uint32_t none = ~0u;
  struct Call {
    uint32_t caller, callee;
  };
  // A post-order, and of each function its position there.
  OwnedVec<uint32_t> order, position;
  // Whether a function is on a cycle of calls.
  OwnedVec<bool> is_recursive;
  // Those of an earlier function, which must be finished before the caller.
  OwnedVec<Call> calls;
  std::vector<InlineSummary> summaries;
  // The infos of the calls of a function, unless its body may not be what runs,
  // or a function before it in a cycle calls it.
  std::vector<OwnedVec<uint32_t>> call_infos;

  CallGraph(ModuleInfo &m, std::span<const Func> funcs);
  uint32_t indexOf(const Func &f) const { return &f - funcs.data(); }
  const Func &operator[](uint32_t function) const { return funcs[function]; }
  // To be called for each function after its last pass; the calls may run at the
  // same time.
  void recordReferences(const Func &f);
  // Sets the elements of the functions that nothing refers to.
  void findDead(OwnedVec<bool> &is_dead) const;
  // Finds the dead variables and erases the stores to them.
  // `funcs`: those of the constructor.
  void removeUnreadStores(std::span<Func> funcs, const Vec<bool> &is_dead) const;
};

// Replaces calls by the body of the callee. The caller of this pass visits the
// functions in order: a function comes after those that it calls, except in a
// cycle of calls, whose bodies are final by then.
class Inliner : Pass {
  // LLVM's numbers.
  static constexpr int inst_cost = 5, call_penalty = 25, last_call_bonus = 15000, indirect_call_bonus = 100;
  static constexpr int threshold = 175, hint_threshold = 275, cold_threshold = 45;
  static constexpr uint64_t max_recursive_stack = 1024;
  // Runs of a block per call of its function.
  static constexpr float cold_frequency = 0.02, loop_iterations = 32;
  static constexpr uint32_t none = CallGraph::none;

  using Site = InlineSummary::Site;
  struct HistoryEntry {
    uint32_t function, next;
  };
  struct Return {
    BlockId from;
    OpId value;
  };

  Arena &arena;
  CallGraph &graph;
  OwnedVec<CallGraph::Call> &inlined;

  // The calls in the current caller, and what their histories refer to.
  Vec<Site> sites;
  Vec<HistoryEntry> histories;
  // For the function to summarize or collect, by number of the block.
  Vec<bool> is_dead_end;
  Vec<float> frequency;
  struct LoopEdges {
    float entry;
    uint32_t num_exits;
  };
  Vec<LoopEdges> loop_edges;
  // The cost of the blocks before n in the preorder of the dominator tree.
  Vec<int> costs_before;
  Vec<uint32_t, OpId> marks;
  uint32_t mark;
  Vec<OpId> worklist;
  // evaluate() creates the constants here, and the ops with only constant
  // operands.
  Func scratch;
  // The constant in scratch for each op of the callee, or None.
  Vec<OpId, OpId> known;
  Vec<bool, BlockId> is_reached, is_visited;
  // The only successor that a block goes to, or None.
  Vec<BlockId, BlockId> taken;
  // The state of the current call starts here.
  // Whether evaluate() got to the end, so that only what runs is copied.
  bool is_evaluated;
  Vec<uint32_t> live_preds;
  Vec<OpId, OpId> copies;
  Vec<BlockId, BlockId> copy_of, last_of;
  Vec<OpId> operands;
  Vec<BlockId> blocks;
  Vec<Edge> edges;
  Vec<Return> returns, resumes;
  uint32_t call_loc;
  struct LocCopy {
    uint32_t loc, copy;
  };
  LocCopy last_loc;
  // The copies of Func::inlined_calls, after that of the callee itself.
  Vec<uint32_t> call_copies;
  Vec<uint32_t> instance_copies;

  void estimateFrequencies(Func &f);
  int costOf(const Func &f, OpId op) const;
  int costBelow(const Func &f, BlockId b) const;
  InlineSummary::Saving savingOf(const Func &f, OpId arg);
  bool evaluate(const Func &f, OpId call, const Func &g, const InlineSummary &s, int cost, int limit,
                bool decides_branches = true);
  bool isWorthwhile(const Func &f, const Site &site, uint32_t callee, const InlineSummary &s);

  void findLivePreds(const Func &g, BlockId b);
  uint32_t copyLoc(Func &f, const Func &g, uint32_t loc);
  uint32_t copyInstance(Func &f, const Func &g, uint32_t instance);
  OpId getCopy(Func &f, const Func &g, OpId v);
  OpId copyOp(Func &f, const Func &g, OpId op, Opcode opc);
  OpId copyByVal(Func &f, OpId call, OpId v, uint32_t size, unsigned align);
  BlockId landingPadBody(Func &f, BlockId pad);
  void addResumes(Func &f, BlockId pad, uint32_t edge);
  void inlineCall(Func &f, const Site &site, uint32_t callee, const InlineSummary &s);

public:
  explicit Inliner(PassContext &c);
  bool run(Func &f);
  // Called once `f` is finished and before a caller is run.
  void summarize(Func &f);
};

// Finds what a finished function does that its callers can see, and lets the infos
// of its calls say so.
class CallEffects : Pass {
  const CallGraph &graph;
  AliasAnalysis aa{m, temp};
  CallInfo effects;

  void addAccess(const Func &f, OpId pointer, bool is_write);
  void addVolatile();
  void addCall(const Func &f, OpId op, bool is_recursive);

public:
  explicit CallEffects(PassContext &c);
  void run(Func &f);
};

// Says what the variables in the memory that `op` writes, a store, memset or memcpy, are after it: it is about to be
// erased or to run later.
void recordLostStore(Func &f, const ModuleInfo &m, OpId op);

// Puts a debug record where a variable is in memory again after recordLostStore(), and where it may have changed.
class MemoryRecords : Pass {
  // Bytes of a variable that are in memory, at `offset` in the slot record.value, as a whole or not at all. Size 0:
  // not known.
  struct Part {
    DebugRecord record;
    uint64_t offset, size;
    uint32_t next_of_instance;
  };
  AliasAnalysis aa{m, temp};
  Vec<Part> parts;
  Vec<uint32_t> parts_of_instance;
  // Bits of the parts that may not be in memory.
  Vec<uint64_t> lost;

  void findParts(Func &f);
  void visit(Func &f, BlockId b, bool adds);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Removes loops without effect.
class LoopDeletion : Pass {
  // The blocks of the current loop, the header first, and the only one after it.
  Vec<BlockId> body;
  BlockId exit;
  // An edge from the loop to `exit`.
  uint32_t way_out;

  bool isFinite(const Func &f, uint32_t loop, BlockId latch) const;
  bool isDead(const Func &f, uint32_t loop);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Full unrolling: replaces a loop by copies of its iterations if their number
// is known and what is left of them is small.
class LoopUnroll : Pass {
  // Limits of the ops that stay (LLVM's), as copyOp() counts them, and of all that
  // are copied.
  static constexpr uint32_t max_size = 150, max_copied = 300;
  struct LiveOut {
    OpId value;
    uint32_t block;
  };
  struct Exit {
    Edge from;
    BlockId to;
    // A predecessor of to with the same phi operands but for the copies, which
    // start at values.
    uint32_t like, values;
  };
  struct Unrolled {
    uint32_t repairs_end, num_iterations, first_def;
  };

  SSARepair repair{dt, temp};
  // The current loop. Blocks are numbers of the dominator tree.
  Vec<uint32_t> body, inner_headers;
  Vec<LiveOut> live_outs;
  Vec<Exit> exits;
  Vec<OpId> exit_values;
  uint32_t size, num_copied;
  // In the current iteration, by block and value.
  Vec<BlockId> copy_of;
  // The only successor that the copy of a block has, or ~0 if it has all.
  Vec<uint32_t> taken;
  Vec<OpId, OpId> copies;
  Vec<OpId> operands;
  Vec<BlockId> succs;
  // The loops unrolled since the dominator tree was computed, and the values to
  // repair after them.
  Vec<Unrolled> unrolled;
  Vec<LiveOut> repairs;
  // For each iteration, those of all live-outs.
  Vec<BlockId> def_blocks;
  Vec<OpId> def_values;
  // Whether def_values has the value.
  Vec<bool, OpId> is_recorded;
  // Of the ops of the current loop: whether each iteration computes the same.
  Vec<bool, OpId> is_invariant;

  OpId getCopy(OpId v) const { return uint32_t(v) < copies.size() && copies[v] != OpId::None ? copies[v] : v; }
  bool mayFold(const Func &f, OpId v, uint32_t loop, unsigned &budget) const;
  bool collect(const Func &f, uint32_t loop);
  Edge copyOfPred(const Func &f, BlockId b, uint32_t i) const;
  void copyPhis(Func &f, uint32_t n);
  void finishPhis(Func &f, uint32_t n);
  void mergeOffsets(Func &f, Op &def);
  void copyOp(Func &f, OpId op, BlockId to);
  bool copyTerminator(Func &f, uint32_t loop, uint32_t n, BlockId &next_header);
  bool copyIteration(Func &f, uint32_t loop, BlockId &header);
  bool unroll(Func &f, uint32_t loop);
  void repairUses(Func &f);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Loop-invariant code motion: moves each op to the preheader of the outermost
// loop in which it does not change and may run, in one walk over the blocks.
class LICM : Pass {
  AliasAnalysis aa{m, temp};
  MemorySSA mssa{temp};
  // Indexed by loop.
  Vec<BlockId> preheaders;
  // Per block: 0 unknown, 1 no, 2 yes.
  Vec<uint8_t> stops, reached;
  Vec<uint32_t> visited;
  // The last block for which the search saw this one.
  Vec<uint32_t> visited_for;

  bool blockMayStop(const Func &f, uint32_t block);
  bool isAlwaysReached(const Func &f, uint32_t block);
  bool hoist(Func &f, OpId op, uint32_t block, uint32_t state, bool stopped);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// Compares a string with a short constant one byte by byte, if only equality
// matters. Jump threading then removes the comparison of the result.
class ExpandStrcmp : Pass {
  static constexpr uint64_t max_bytes = 4;

  Vec<OpId> calls;

  uint64_t numBytes(const Func &f, OpId call, OpId string) const;
  void expand(Func &f, OpId call, OpId x, OpId string, uint64_t num_bytes);

public:
  using Pass::Pass;
  bool run(Func &f);
};

// llvm.expect becomes a flag of the branches that it decides, so that it hides
// no value from the other passes.
class LowerExpect : Pass {

  void setLikely(Func &f, OpId branch, bool is_true);
  void markPhi(Func &f, OpId phi, uint64_t expected);

public:
  using Pass::Pass;
  void run(Func &f);
};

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

// Merges blocks with the same ops that end in unreachable, such as failed asserts that were inlined.
class MergeNoReturn : Pass {
  // The index of an op in its block.
  Vec<uint32_t, OpId> place;

  uint32_t key(const Func &f, OpId v, BlockId b) const;
  uint64_t hash(const Func &f, BlockId b);
  bool isEqual(const Func &f, BlockId x, BlockId y) const;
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

// Induction variable widening: a counter that is extended in its loop, mostly as
// a subscript, becomes one of 64 bits.
class IndVarWiden : Pass {
  // The counter or an op computed from it.
  struct Narrow {
    OpId op;
    // Or used by one that is extended.
    bool is_extended;
  };

  BlockId preheader;
  TypeId wide_type;
  // How the current variable is extended, and the flag that its ops need for it.
  Opcode ext;
  uint8_t no_wrap;
  Vec<Narrow> narrow;
  // In narrow, or ~0.
  Vec<uint32_t, OpId> index_of;
  Vec<OpId, OpId> wide_of;
  // The values from outside of the loop in wide_of.
  Vec<OpId> extended;

  bool isExtension(const Op &def) const;
  OpId extend(Func &f, OpId v);
  bool widen(Func &f, uint32_t loop, OpId phi);
  void replace(Func &f, uint32_t latch);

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

// Loop vectorization: runs several iterations of a loop at once if the loop is
// one block, whose accesses have a constant stride. The old loop does the rest,
// or all if the memory overlaps or there are few iterations. For vectors of 128
// bits. Of a loop that only counts, just the last iteration is left. A constant
// number of copies or zeros becomes a call of memcpy or memset. Other loops keep
// what an iteration loads or stores in a register if the next one loads it
// again. It runs once in each function, after inlining.
class LoopVectorize : Pass {
  // Pairs of memory ranges compared before the loop, and limits on the loop.
  static constexpr uint32_t max_checks = 64, max_accesses = 64, max_size = 400;
  // Ops of a reduction.
  static constexpr uint32_t max_chain = 32;
  // Cost of a vector loop that still gets two vectors for each value.
  static constexpr uint32_t max_interleaved = 20;
  enum Need : uint8_t { Vector = 1, Scalar = 2 };
  struct Reduction {
    OpId phi, next, start;
    // Joins the results of the lanes, a and b: a select takes a if a keeps b. Dead if the lanes are added in order.
    Opcode join;
    // SGT and SLT also stand for OGT and OLT.
    Pred keeps;
    // If the result is 0, the scalar loop has to find its sign.
    bool has_unknown_zero = false;
    // Like min and max, but next may be known after a condition that is poison.
    bool is_last = false;
    // The ops that lead from the phi to next if they run in order, as in chain.
    uint32_t first_op = 0, num_ops = 0;
  };
  struct Term {
    OpId value;
    uint64_t factor;
  };
  // The address is offset + the sum of the terms + step * iteration.
  struct Access {
    OpId op, object;
    uint32_t terms, num_terms;
    uint64_t offset;
    int64_t step;
    uint32_t size;
    // The first access that has the same terms and step.
    uint32_t group;
    // The access of the other half of each step, or none.
    uint32_t partner = ~0u;
  };
  // Two groups that may overlap, a < b.
  struct Check {
    uint32_t a, b;
  };
  struct Range {
    OpId begin, end;
  };
  struct Splat {
    OpId value, vector;
  };

  AliasAnalysis aa{m, temp};
  TypeId int64_type;
  // The location for new ops.
  uint32_t loc;
  // The current loop is block b, entered by predecessor entry.
  BlockId b;
  uint32_t entry;
  Vec<OpId> body;
  // In body.
  Vec<uint32_t, OpId> index_of;
  Vec<Induction> inductions;
  // Variables that inductions add in each iteration. The vector loop only runs if they are 1.
  Vec<OpId> steps;
  Vec<Reduction> reductions;
  // The ops of all reductions but those by select.
  Vec<OpId> chain;
  Counter counter;
  Vec<Term> terms;
  // The first ConstSymbol of each symbol.
  Vec<OpId> symbols;
  Vec<Access> accesses;
  Vec<Check> checks;
  // By group.
  Vec<Range> ranges;
  uint32_t max_lanes;
  // By index in body.
  Vec<uint8_t> needs;
  Vec<bool> is_reduced;
  Vec<OpId> live_outs;
  // The vector loop. It runs width * parts iterations at once.
  uint32_t width, parts;
  // If the loop does the rest of one in vectors, the number of lanes of that, else 0.
  uint32_t rest_of;
  // Fewer iterations run in the scalar loop only.
  uint32_t min_count;
  BlockId vector_preheader, vector_body, middle;
  Vec<OpId> vectors, scalars;
  Vec<Splat> splats;
  Vec<uint32_t> mask;

  bool isInLoop(const Func &f, OpId v) const { return f[v].block == b; }
  const Induction *inductionOf(OpId phi) const;
  const Induction *truncatedInduction(const Func &f, OpId op) const;
  bool findPhis(const Func &f);
  bool findMinMax(const Func &f, Reduction &r) const;
  bool findLast(const Func &f, Reduction &r) const;
  bool findChain(const Func &f, Reduction &r);
  bool findOrdered(const Func &f, Reduction &r);
  bool addToAddress(const Func &f, OpId v, uint64_t factor, Access &a, unsigned depth);
  bool addAccess(const Func &f, OpId op);
  bool checkDependences(const Func &f);
  void findPairs(const Func &f);
  bool canWiden(const Func &f, OpId op) const;
  bool markNeeds(const Func &f);
  bool findCounterOfBody(const Func &f);
  bool onlyCounts(const Func &f) const;
  bool analyze(const Func &f);
  uint32_t cost(const Func &f, OpId op, uint32_t lanes) const;
  bool chooseWidth(const Func &f, uint64_t count);

  OpId emit(Func &f, BlockId to, Opcode opc, TypeId type, unsigned flags, std::initializer_list<OpId> operands,
            uint32_t extra = 0);
  using Pass::getInt;
  OpId getInt(Func &f, uint64_t x) const { return getInt(f, int64_type, x); }
  OpId emitProduct(Func &f, BlockId to, OpId v, uint64_t by);
  OpId emitLast(Func &f, BlockId to);
  OpId emitCount(Func &f, BlockId to);
  OpId emitBase(Func &f, BlockId to, const Access &a);
  bool findDistances(const Func &f, Check c, int64_t &low, int64_t &high) const;
  OpId emitChecks(Func &f, BlockId to, OpId count);
  OpId emitEnd(Func &f, BlockId to, const Induction &x, OpId count);
  OpId getSplat(Func &f, OpId v);
  OpId getVector(Func &f, OpId v, uint32_t part);
  OpId getScalar(const Func &f, OpId v) const;
  void widenInduction(Func &f, OpId op, const Induction &x);
  OpId shuffle(Func &f, OpId a, OpId b, uint32_t first, uint32_t step, uint32_t odd);
  void widenPair(Func &f, const Access &a);
  void widenAccess(Func &f, OpId op, uint32_t i);
  void widen(Func &f, uint32_t i);
  OpId reduce(Func &f, const Reduction &r);
  OpId reduceInOrder(Func &f, const Reduction &r);
  bool reuseAccesses(Func &f);
  void vectorize(Func &f, BlockId p, OpId count, uint64_t known_count);
  BlockId openPreheader(Func &f);
  void removeLoop(Func &f);
  bool replaceByCall(Func &f, uint64_t count);
  bool mergeBlocks(Func &f, bool &changed);
  bool visit(Func &f);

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

  // Otherwise the instructions are those of SSE2.
  const bool has_neon = m.target.isAArch64();
  Func *f = nullptr;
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

// How often the passes did something.
struct Statistics {
  uint64_t folds[InstCombine::NumFolds] = {};
  struct {
    uint64_t simplified = 0, equal = 0, loads = 0, merged_loads = 0, partial = 0, stores = 0;
  } gvn;
  struct {
    uint64_t hoisted = 0, loads = 0;
  } licm;
  struct {
    uint64_t rotated = 0, copied = 0, hoisted = 0;
  } loop_rotate;
  struct {
    uint64_t unrolled = 0, iterations = 0, copied = 0;
  } loop_unroll;
  uint64_t threaded = 0, threading_copied = 0;
  uint64_t inlined = 0, inline_copied = 0;
  uint64_t deleted_loops = 0;
  uint64_t tail_recursions = 0, tail_calls = 0, promoted = 0, widened = 0, extensions = 0, vectorized = 0;
};

// What the passes share.
struct PassContext {
  ModuleInfo &m;
  Arena &arena;
  // Null if functions are not inlined.
  CallGraph *graph;
  DomTree dt;
  LoopInfo li;
  Statistics stats;
  // The calls that were inlined.
  OwnedVec<CallGraph::Call> inlined = {};
};

inline Pass::Pass(PassContext &c) : m(c.m), temp(c.arena.temp), dt(c.dt), li(c.li), stats(c.stats) {}
inline Inliner::Inliner(PassContext &c) : Pass(c), arena(c.arena), graph(*c.graph), inlined(c.inlined) {}
} // namespace lamvil
