//===- Interpreter.h - Runs a program in the compiler -----------*- C++ -*-===//
#pragma once

#include "HIR/Evaluate.h"
#include "HIR/VTable.h"
#include "Support/DenseMap.h"
#include <memory>

namespace lamvil::hir {
// Memory of the program, with the bytes that the target has.
struct ConstantObject {
  // Foreign: what "this" or a reference denotes if its value is not known; only the address can be used.
  enum Kind : uint8_t { Variable, Temporary, Heap, String, Function, VTable, TypeInfo, Foreign } kind = Temporary;
  // Of a variable that the evaluation did not create: what is known of its initializer. NotStrict: it is no constant
  // expression, but folding was not tried.
  enum State : uint8_t { Unknown, Evaluating, Known, NotStrict, Failed } state = Known;
  bool is_alive = true;
  // The program that runs now created it, so that it can change it.
  bool is_own = true;
  // Heap: from new[], and from std::allocator.
  bool is_array = false, is_raw = false;
  // Variable: set by evaluateVariable() if the initializer is no constant expression and was only folded.
  bool is_folded = false;
  uint64_t size = 0;
  // Null for Foreign, and for a variable that was not evaluated.
  uint8_t *bytes = nullptr;
  // 1 for each byte that has a value.
  uint8_t *is_set = nullptr;
  // Where pointers are; their bytes are the offset in what they point to. Sorted.
  struct Relocation {
    uint64_t offset;
    ConstantObject *base;
  };
  std::vector<Relocation> relocations;
  // The active members of unions, as far as they are known: any member can be read of a union that is not here. Sorted.
  std::vector<ActiveMember> active_members;
  // Of the unions in active_members.
  uint64_t max_union_size = 0;
  // Variable, Temporary, Function.
  const Decl *decl = nullptr;
  StringLiteral literal = {};
  Subobject table = {};
  // VTable: the object whose layout says where virtual bases are, and where the one of table.record is in it. They are
  // the same object, except while a constructor or destructor of a base runs.
  Subobject complete = {};
  // VTable: where the pointer to it is in the complete object.
  uint64_t place = 0;
  // As it was declared, if that is known. Heap: of an element.
  QualType type;
  std::unique_ptr<uint8_t[]> storage;
  // For a variable, its type, otherwise null. A constant expression may access the mutable members of a variable only
  // if their lifetime began within it.
  QualType mutable_in;

  explicit ConstantObject(Kind kind, uint64_t size = 0);
  // Makes `bytes` and `is_set` for `size`.
  void allocate();
  // The first relocation at or after the offset.
  std::vector<Relocation>::iterator firstFrom(uint64_t offset);
  std::vector<ActiveMember>::iterator firstActiveFrom(uint64_t offset);
  // Null if it is not known.
  const Field *activeMember(uint64_t offset, const Record &r);
  void setActive(uint64_t offset, const Record &r, const Field &field);
  // For the unions that overlap these bytes.
  void forgetActive(uint64_t offset, uint64_t size);
};

// The bytes of an object that are its own: something else can be in the padding at the end of a base.
uint64_t copiedSize(QualType type);
// Whether a number of the type can be at `at` in an object of the type `whole`, as far as that is clear.
bool mayHaveNumber(QualType whole, uint64_t at, QualType type);
// Whether an object of the class can be at `at` in one of the type.
bool mayHaveObject(QualType whole, uint64_t at, const Record &r);

// What the interpreter needs of the parser.
class InterpreterHost {
public:
  virtual ~InterpreterHost() = default;
  // Null if the function has no definition; it is read now if that was not done.
  virtual const Body *bodyOf(const Function &f) = 0;
  // Reads the initializer of a variable if that was not done.
  virtual bool readInitializer(const Variable &v) = 0;
  // The variable whose capture is the member of the lambda that is read now, or null.
  virtual const Variable *capturedVariable(const Field &f) = 0;
};

// Evaluates calls of constexpr functions and everything they need.
class Interpreter {
public:
  // An object or a part of it.
  struct Place {
    ConstantObject *object = nullptr;
    int64_t offset = 0;
    const Field *bit_field = nullptr;
    // In a member of a union that is not active: it can be assigned, but not read.
    bool is_inactive = false;
  };

private:
  enum class Flow : uint8_t { Normal, Break, Continue, Return, Fail };
  struct Local {
    const Variable *variable;
    Place place;
  };
  struct Cleanup {
    // Null: only the end of the object.
    QualType type;
    Place place;
    // It outlives the full-expression.
    bool is_extended = false, is_part = false, is_base = false;
    // __attribute__((cleanup(function))), which is called before the destructor.
    const Function *function = nullptr;
  };
  struct Frame {
    const Body &body;
    const Function *function = nullptr;
    Frame *caller = nullptr;
    // Where the function was called.
    SourceLoc loc = 0;
    std::vector<Local> locals = {};
    std::vector<Cleanup> cleanups = {};
    std::vector<std::pair<NodeId, ConstantValue>> opaques = {};
    // The initializer of a constexpr object.
    bool is_constexpr = false;
    // The place of a result in memory, and other results.
    Place result = {};
    ConstantValue value = {};
    bool has_value = false;
    // Statements before this Case are skipped.
    NodeId target = NodeId::None;
  };
  class Evaluation;

  InterpreterHost &host;
  Frame *frame = nullptr;
  std::vector<std::unique_ptr<ConstantObject>> own;
  DenseMap<const void *, std::unique_ptr<ConstantObject>> shared;
  // Variables whose values were found while `lacks_layout` was set. The next evaluation forgets them.
  OwnedVec<ConstantObject *> provisional;
  void forgetProvisional();
  DenseMap<std::pair<const Record *, uint64_t>, std::unique_ptr<ConstantObject>> tables;
  DenseMap<const Variable *, std::unique_ptr<ConstantObject>> foreign;
  const uint32_t max_steps;
  uint32_t num_steps = 0, depth = 0, num_heap = 0;

  bool fail(SourceLoc loc, std::string message);
  bool step(SourceLoc loc);
  // What has a value, but is no constant expression of C++.
  bool failIfStrict(SourceLoc loc, std::string message) {
    return !reads_const || (is_folding ? foldBeyondRules(loc) : fail(loc, std::move(message)));
  }
  // Notes that the expression is no constant expression. Returns false if the evaluation relied on the opposite:
  // int i = std::is_constant_evaluated() + (int)const_double;
  bool foldBeyondRules(SourceLoc loc) {
    is_beyond_rules = true;
    return is_gnu_folding || !asks_if_constant ||
           fail(loc, "std::is_constant_evaluated() in an expression that is no constant");
  }
  // Whether the initializer of a variable was not evaluated yet, or only without folding and now with it.
  bool mayEvaluate(const ConstantObject &o) const {
    return o.state == ConstantObject::Unknown ||
           (o.state == ConstantObject::NotStrict && (is_folding || is_gnu_folding));
  }
  // `n`: a Cast.
  bool checkRule(const Node &n);
  NodeId argument(const Node &n, uint32_t i) const { return frame->body.lists[uint32_t(n.b) + i]; }
  const Node &node(NodeId n) const { return frame->body[n]; }
  QualType typeOf(NodeId n) const { return frame->body[n].type; }

  // Memory
  ConstantObject *create(ConstantObject::Kind kind, uint64_t size);
  ConstantObject &functionObject(const Function &f);
  ConstantObject &stringObject(const StringLiteral &s);
  ConstantObject &typeInfoObject(QualType type);
  ConstantObject &tableObject(const Record &r, Subobject base);
  uint64_t sizeOfForeign(QualType type) const;
  ConstantValue foreignAddress(QualType pointer);
  ConstantObject *foreignObject(const Place &p, SourceLoc loc);
  bool isUsable(const Variable &v) const;
  bool evaluateVariable(ConstantObject &o, SourceLoc loc);
  // Whether an object of the type can be at `p`: not at the end of the whole object, unless it has no size.
  static bool isInObject(const Place &p, QualType type);
  bool access(const Place &p, uint64_t size, bool is_write, SourceLoc loc);
  bool load(const Place &p, QualType type, ConstantValue &out, SourceLoc loc);
  bool store(const Place &p, QualType type, const ConstantValue &v, SourceLoc loc);
  bool copyBytes(const Place &to, const Place &from, uint64_t size, SourceLoc loc);
  bool copyObject(const Place &to, const Place &from, QualType type, SourceLoc loc);
  // Returns false if an assignment cannot begin the lifetime of a member.
  bool activate(NodeId id, Place &p, bool is_assignment);
  // Before a value of the type is given to an object that has one, or a new object takes its place.
  bool modify(const Place &p, QualType type, SourceLoc loc);
  bool isConst(const Place &p, QualType type) const;
  // Whether the initialization or destruction of an object in one of the type at `at` runs, which is not const then.
  bool isInTransition(const ConstantObject &o, uint64_t at, QualType type) const;
  bool setZero(const Place &to, uint64_t size, QualType type, SourceLoc loc);
  static ConstantValue pointerTo(const Place &p);
  bool pointee(const ConstantValue &v, Place &out, SourceLoc loc);
  // Returns the table that the object points to, or null after an error.
  const ConstantObject *dynamicType(const Place &p, SourceLoc loc);
  // Goes from an object to its virtual base.
  bool toVirtualBase(Place &p, const Record &base, SourceLoc loc);

  // Expressions
  bool scalar(NodeId id, ConstantValue &out);
  // scalar() without offsets from null pointers, which only folding accepts.
  bool scalarByRules(NodeId id, ConstantValue &out);
  const Variable *capturedBy(NodeId member) const;
  bool capturedPlace(const Variable &v, Place &out, SourceLoc loc);
  bool place(NodeId id, Place &out);
  bool aggregate(NodeId id, Place &out);
  // The initialization of a whole object, or of one that new creates.
  bool initialize(const Place &to, NodeId id);
  bool initializeList(const Place &to, const Node &n);
  bool initializeFill(const Place &to, const Node &n);
  bool discard(NodeId id);
  bool condition(NodeId id, bool &out);
  bool isTrue(const ConstantValue &v, QualType type, bool &out, SourceLoc loc);
  bool cast(const Node &n, ConstantValue &out);
  bool binary(const Node &n, ConstantValue &out);
  bool arithmetic(const Node &n, QualType type, QualType result, const ConstantValue &a, const ConstantValue &b,
                  ConstantValue &out);
  bool negate(const Node &n, QualType type, ConstantValue &v);
  bool vectorOperation(const Place &to, const Node &n);
  bool vectorBuiltin(const Place &to, const Node &n);
  bool updateVector(const Node &n, Place *object, ConstantValue &out);
  bool comparePointers(NodeKind op, const ConstantValue &a, const ConstantValue &b, ConstantValue &out, SourceLoc loc);
  bool compareMethods(const Node &n, ConstantValue &out);
  bool pointerAdd(const ConstantValue &p, __int128 count, QualType pointee, ConstantValue &out, SourceLoc loc);
  bool assign(const Node &n, Place *object, ConstantValue &out);
  bool update(const Node &n, Place *object, ConstantValue &out);
  bool temporaryObject(const Node &n, Place &out);
  bool threeWay(const Node &n, const Place &to);
  bool dynamicCast(const Node &n, ConstantValue &out);
  bool convertResult(const Function &f, const Function &overridden, ConstantValue &v, SourceLoc loc);
  bool overflowing(const Node &n, Builtin id, ConstantValue &out);
  bool objectSize(const Node &n, ConstantValue &out);
  bool builtin(const Node &n, ConstantValue &out);
  bool libraryCall(Builtin id, const Node &n, ConstantValue &out);
  bool newObject(const Node &n, ConstantValue &out);
  bool deleteObject(const Node &n);
  template <class Fn> bool conditional(const Node &n, Fn fn);
  template <class Fn> bool fullExpression(const Node &n, Fn fn);
  // Ends the temporaries of a full-expression: the cleanups behind the first `num_kept`, without the extended ones.
  bool endTemporaries(size_t num_kept, SourceLoc loc);
  template <class Fn> bool statementExpression(const Node &n, Fn fn);

  // Calls
  bool construct(const Node &n, const Place &to);
  bool call(const Node &n, const Place *to, ConstantValue *out);
  bool passArguments(const Node &n, uint32_t first, uint32_t count, bool is_construct, const Function &f,
                     std::vector<ConstantObject *> &out);
  bool invoke(const Function &f, const ConstantValue *self, std::span<ConstantObject *const> args, const Place *to,
              ConstantValue *out, SourceLoc loc);
  bool destroy(QualType type, const Place &p, SourceLoc loc, bool is_base = false);
  bool destroyObject(const Function &destructor, const Place &p, bool is_virtual, SourceLoc loc, bool is_base = false);
  bool leave(size_t num_kept, SourceLoc loc);

  // Statements
  Flow statement(NodeId id);
  Flow block(const Node &n);
  Flow loop(const Node &n);
  Flow forLoop(const Node &n);
  Flow loopBody(const Node &n);
  Flow switchOn(const Node &n);
  Flow returnValue(const Node &n);
  bool declare(const Node &n);
  bool partOfObject(const Node &n, Place &out);
  bool setTablePointers(SourceLoc loc);

public:
  Interpreter(InterpreterHost &host, uint32_t max_steps) : host(host), max_steps(max_steps) {}
  // Why the last evaluation failed.
  std::string reason;
  SourceLoc reason_loc = 0;
  // The functions that it was in then, from the innermost, and where they were called.
  struct Call {
    const Function *function;
    SourceLoc loc;
  };
  OwnedVec<Call> reason_calls;
  // Constants of floating point and what is undefined for them, too, though the language does not say so.
  bool is_folding = false;
  // Of the current evaluation: foldBeyondRules() was called, and is_constant_evaluated() gave true.
  bool is_beyond_rules = false, asks_if_constant = false;
  // Of the evaluation that ended last: is_constant_evaluated() gave true.
  bool has_asked_if_constant = false;
  // The last evaluation has formed a pointer to a data member of a class that is not complete, where the offset is 0:
  //   struct S { int a, b; struct M { static constexpr auto p = &S::b; }; };
  bool lacks_layout = false;
  // Set by scalar() for the operands of a pointer, so that only the whole is tried as an offset from a null pointer.
  bool is_in_pointer = false;
  // GNU constant folding in C++: reads non-constexpr const objects with constant initializers.
  bool is_gnu_folding = false;
  // The objects of classes that are initialized or destroyed now, from the innermost.
  struct Transition {
    Place place;
    const Record &record;
    const Transition *&innermost, *const outer;
    // The object that this one is a base of, or this one: its constructor and destructor care for the virtual bases.
    const Record &complete;
    int64_t complete_offset;
    Transition(Interpreter &in, const Place &p, const Record &r, bool is_base)
        : place(p), record(r), innermost(in.transitions), outer(in.transitions),
          complete(is_base && outer ? outer->complete : r),
          complete_offset(is_base && outer ? outer->complete_offset : p.offset) {
      innermost = this;
    }
    ~Transition() { innermost = outer; }
  };
  const Transition *transitions = nullptr;
  bool wraps = false;
  // C++: const integers are constants without constexpr, too.
  bool reads_const = true;
  // C++23: references without a known target and "this" can be used, see Foreign.
  bool has_foreign = false;
  // C++26: objects of classes with virtual bases can be constructed.
  bool has_virtual_bases = false;
  // In the call of a consteval function, "this" of the constructor around it can be used in the same way before C++23.
  bool has_foreign_this = false;

  // Of a scalar type. The object of an address is one that lives as long as the program.
  bool evaluate(const Body &body, NodeId n, ConstantValue &out);
  // The value of a class or an array; null if it is not constant.
  std::unique_ptr<ConstantObject> evaluateObject(const Body &body, NodeId n);
  // Whether its destructor can run at compile time; type: that of the object.
  // `variable`: the variable that is the object, or null. As in clang, the destructor may not access the mutable
  // members of a variable, nor any member if the variable is neither const nor constexpr.
  bool hasConstantDestruction(const ConstantObject &object, QualType type, SourceLoc loc,
                              const Variable *variable = nullptr);
  // Runs the initializer of a variable; what it is must not matter. Null if it is not constant.
  ConstantObject *evaluateVariable(const Variable &v);
  // The value of a variable that is a constant, or null.
  ConstantObject *constantVariable(const Variable &v);
  // Of a variable that the evaluation did not create. It has no bytes until its initializer is evaluated, so that the
  // address of a large one costs nothing.
  ConstantObject &variableObject(const Variable &v);
  // Gives the object of a variable its bytes. Fails if it is too large.
  bool beginEvaluation(ConstantObject &o, SourceLoc loc);
  // The value at a place that has one. For what uses the results.
  bool read(ConstantObject &o, uint64_t offset, QualType type, ConstantValue &out);
  bool readObject(const Place &p, QualType type, ConstantValue &out);
  bool readField(ConstantObject &o, uint64_t offset, const Field &field, ConstantValue &out);
};
} // namespace lamvil::hir
