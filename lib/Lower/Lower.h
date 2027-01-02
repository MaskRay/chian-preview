//===- Lower.h - From HIR to the IR -----------------------------*- C++ -*-===//
#pragma once

#include "HIR/Client.h"
#include "HIR/Evaluate.h"
#include "HIR/Layout.h"
#include "HIR/VTable.h"
#include "Lex/Diagnostics.h"
#include "Lower/DebugInfo.h"
#include "Lower/Globals.h"
#include "Support/DenseMap.h"
#include "Support/IdTable.h"
#include "Support/TreeMap.h"
#include "Support/X86Features.h"
#include <deque>
#include <functional>
#include <optional>
#include <unordered_map>

template <> struct lamvil::DenseMapInfo<lamvil::hir::Variant> {
  static unsigned getHashValue(hir::Variant v) { return unsigned(v); }
  static bool isEqual(hir::Variant a, hir::Variant b) { return a == b; }
};

namespace lamvil::hir {
struct LowerOptions {
  unsigned opt_level = 0;
  // 0: the code is not position-independent.
  unsigned pic_level = 2;
  // The program is an executable: its definitions are not replaced.
  bool is_pie = true;
  // -fdirect-access-external-data: an executable accesses the variables of others without the GOT, and the linker
  // copies those of shared objects. None: unless the code is position-independent.
  std::optional<bool> accesses_directly{};
  // Tentative definitions become common symbols.
  bool common = false;
  // -fwrapv, and -ftrapv, which has precedence.
  bool wrapv = false, trapv = false;
  // A product and the sum in the same expression may be rounded once if the target has an instruction for it.
  bool contracts = true;
  bool strict_aliasing = true;
  // Loops without an effect end if their condition is no constant: C11 6.8.5, [intro.progress]. C99 has no such rule.
  bool finite_loops = true;
  // Operators on vectors are no loops over the elements. Only the code generator of -O2 has vectors.
  bool whole_vectors = false;
  // Functions of the C library for numbers may set errno.
  bool math_errno = true;
  // Only of functions with always_inline.
  bool no_inline = false;
  // Calls may throw exceptions.
  bool exceptions = false;
  bool is_cxx = false, rtti = true;
  // Of definitions without an attribute.
  Visibility visibility = Visibility::Default;
  TLSKind tls_model = TLSKind::GeneralDynamic;
  StackProtector stack_protector = StackProtector::None;
  // ModuleInfo::guard_segment, and the name of ModuleInfo::stack_guard or "".
  Segment guard_segment = Segment::FS;
  std::string_view stack_guard;
  // -mretpoline
  bool retpoline = false;
  // -mretpoline-external-thunk, -mfunction-return=thunk-extern, and ModuleInfo::pads_thunks.
  bool has_indirect_thunks = false, has_return_thunk = false, pads_thunks = false;
  uint16_t num_entry_nops = 0;
  // -pg -mfentry, ModuleInfo::hardens_returns and hardens_jumps.
  bool calls_fentry = false, hardens_returns = false, hardens_jumps = false;
  FramePointer frame_pointer = FramePointer::None;
  // ModuleInfo::cf_protection.
  uint8_t cf_protection = 0;
  // The fields of ModuleInfo with these names.
  bool probes_stack = false;
  ZeroedRegisters zeroed_registers = ZeroedRegisters::None;
  // The fields of ModuleInfo with these names.
  bool no_sse = false, no_x87 = false;
  // Those of all functions: FunctionInfo::x86_features.
  uint32_t x86_features = 0;
  uint8_t stack_align = 16;
  bool no_red_zone = false;
  bool no_jump_tables = false;
  // -Os or -Oz.
  bool optimizes_size = false;
  // -fno-delete-null-pointer-checks.
  bool is_null_valid = false;
  // Not with -falign-loops=1.
  bool aligns_loops = true;
  // log2 of -falign-functions=.
  uint8_t function_align = 0;
  // -fasynchronous-unwind-tables, or exceptions can pass through functions.
  bool unwind_tables = true;
  // ModuleInfo::has_debug_frame
  bool has_debug_frame = false;
  // CompileUnit::dwarf_version if there is debug info: 4 or 5.
  uint8_t dwarf_version = 5;
  // Whether a call in front of a return may be a jump, as without -fno-optimize-sibling-calls.
  bool tail_calls = true;
  // Inline functions without an attribute are hidden.
  bool hides_inlines = false;
  // Two threads may run the first initialization of a local static variable.
  bool threadsafe_statics = true;
  // What fills local variables without an initializer, the memory of alloca and the padding of variables.
  std::optional<uint8_t> initial_byte;
  // In bytes, of objects that one instruction can change: 16 with -mcx16.
  uint32_t max_atomic_size = 8;
  // Of the paths in the debug information.
  PrefixMap debug_prefixes;
};

// The registers for arguments that are left.
struct ArgRegs {
  CallConv convention = CallConv::Default;
  // Not for CallConv::MS.
  unsigned num_gp = 6, num_fp = 8;
};

// How the ABI passes a value.
struct PassInfo {
  enum Kind : uint8_t {
    // It has no bytes.
    Ignore,
    // As one value of the type parts[0].
    Direct,
    // Its bytes in registers of the types in parts: at most two on x86-64, four on AArch64.
    Parts,
    // An argument: a copy on the stack. A result: where the caller says.
    Memory,
    // The address of an object that the caller makes: a class with a copy constructor of its own, or with ms_abi a
    // value
    // that does not fit into a register.
    Reference,
  } kind = Ignore;
  Extension ext = Extension::None;
  uint8_t num_parts = 0;
  // The first part is the second half of the value; the other is padding.
  bool is_high_only = false;
  // Bytes from one part to the next in the value.
  uint8_t stride = 8;
  TypeId parts[4] = {};
  uint64_t offsetOf(unsigned i) const { return stride * uint64_t(i + is_high_only); }
};

// Calls of it have an object.
inline bool isMethod(const Function &f) { return f.parent && !f.is_static_member; }
inline bool isStructor(const Function &f) {
  return f.function_kind == FunctionKind::Constructor || f.function_kind == FunctionKind::Destructor;
}

// The contents of a variable: numbers, and places of addresses.
struct Image {
  uint8_t *bytes = nullptr;
  std::vector<DataReloc> relocs;
  bool is_zero = true;
};

// Who has a definition: this file, each file that needs it, or this file under a name that no other sees.
enum class DataLinkage : uint8_t { Strong, LinkOnce, Internal };

// Eight bytes of a table: the address of a symbol + value, or the value.
struct TableWord {
  int64_t value = 0;
  uint32_t symbol = ~0u;
};

// Fills a ModuleInfo, and a Func for each function that the parser defines.
struct CoroutineFrame;

class Lowering final : public Client {
  Arena &arena;
  // Parallel to ModuleInfo::symbols.
  OwnedVec<Global> globals;
  // Symbols in the order of the object.
  OwnedVec<uint32_t> defined_symbols;
  std::unordered_map<std::string_view, uint32_t> externals;
  // By symbol; null for literals and constants.
  std::vector<const Entity *> entities;
  // Numbers of symbols.
  IdTable strings, opaque_constants;
  // Numbers of ModuleInfo::abis, calls and files.
  IdTable signature_ids, call_ids, file_ids;
  // The result and the parameters of each signature.
  OwnedVec<Param> signature_params;
  DenseMap<uint64_t, TypeId> vector_types, pair_types, float_struct_types;
  DenseMap<const Type *, PassInfo> record_classes;
  // Static variables in functions, whose initializers are lowered before the body is freed.
  std::vector<const Variable *> pending_statics;
  DenseSet<const Entity *> lowered;

  // C++
  std::deque<std::string> names;
  // By Entity::name_number.
  std::vector<std::string_view> symbol_names;
  const Body empty_body;
  // By symbol: the numbers + 1.
  DenseMap<uint32_t, uint32_t> comdats;
  DenseMap<const Type *, uint32_t> array_destructors;
  // Types of functions without their noexcept, and of arrays without the qualifiers of their elements.
  std::deque<Type> plain_types;
  // Those of constructors and destructors that are not in Entity::symbol.
  DenseMap<std::pair<const Function *, Variant>, uint32_t> variants;
  // Whose definitions are decided at the end of the file. defined_names has their symbols, and those of helpers.
  std::vector<const Record *> pending_tables, pending_table_tables;
  std::unordered_map<const Record *, VTableGroup> groups;
  std::vector<QualType> pending_types;
  // Functions without a body in the source.
  std::vector<std::function<void()>> pending_helpers;
  // The thread_local variables that functions ask for by a call, and those that have an initializer here.
  std::vector<const Variable *> wrapped_variables;
  DenseSet<const Variable *> thread_initialized;
  DenseSet<uint32_t> defined_names;
  std::string_view nameOf(const Entity &e);
  // The name in the object file that nameOf() returns from now on.
  void setName(const Entity &e, std::string_view name);
  uint32_t comdatOf(uint32_t symbol);
  void setLinkage(uint32_t symbol, DataLinkage linkage);
  void setVisibility(uint32_t symbol, QualType type);
  void defineBytes(uint32_t symbol, const uint8_t *bytes, uint64_t size, uint32_t align, DataLinkage linkage);
  bool hasTwoBodies(const Function &f);
  void defineTable(const Record &r);
  void defineTableOfTables(const Record &r);
  void defineTypeInfo(QualType t);
  std::vector<TableWord> tableWords(const Record &r, const VTableGroup &group);
  uint32_t constructionTable(const Record &complete, const VTTEntry &e, const VTableGroup &group);
  void defineBody(const Function &f, const Body &body, Variant variant, uint32_t symbol);
  void defineStructor(const Function &f, const Body &body);
  void defineCoroutine(const Function &f, const Body &body, uint32_t symbol, CoroutineFrame &frame);
  void defineHelper(uint32_t symbol, const Function &f, const std::function<void(FunctionInfo &, Func &)> &lower);
  bool isDefinedElsewhere(const Record &r) const;
  bool defineTables();

  // Locations have the numbers of ModuleInfo::locations.
  // By scope << 32 | SourceLoc.
  DenseMap<uint64_t, uint32_t> location_ids;
  // The key of the last locationId() and its result.
  uint64_t last_loc = 0;
  uint32_t last_location = 0;
  // The path of the last fileId() and its result.
  std::string_view last_path;
  uint32_t last_file = 0;
  uint32_t fileId(std::string_view path);
  uint32_t addSymbol(const Entity *e, GlobalKind kind);
  uint32_t variableAlign(const Variable &v) const;
  void lowerVariable(const Variable &v, const Function *function);
  bool lowerAlias(const Entity &e, const TranslationUnit &unit);
  void describe(uint32_t symbol, const Entity &e);
  bool writeImage(const Body &body, NodeId n, QualType type, uint64_t at, const Field *bit_field, Image &out);
  void writeMemberPointers(QualType type, uint64_t at, Image &out);
  void writeInteger(uint64_t at, unsigned __int128 v, unsigned size, Image &out);
  uint32_t addRelocs(std::span<const DataReloc> relocs);
  uint8_t *zeroBytes(uint64_t size);
  void addDefinition(uint32_t symbol);
  void findUses();
  // TBAA: numbers in ModuleInfo::tbaa_types and tbaa_tags.
  uint32_t builtin_alias_types[unsigned(TypeKind::Float128) + 1] = {};
  DenseMap<const Enum *, uint32_t> enum_alias_types;
  // By depth - 1: any pointer of that depth.
  std::vector<uint32_t> any_pointers;
  // By what is at the end, and the depth.
  DenseMap<std::pair<uint64_t, unsigned>, uint32_t> pointer_alias_types;
  // C: by the name and the parts.
  TreeMap<std::pair<const Identifier *, std::vector<std::pair<uint64_t, uint32_t>>>, uint32_t> struct_alias_types;
  DenseMap<uint32_t, uint32_t> plain_tags;
  DenseMap<std::pair<std::pair<const Record *, uint64_t>, uint32_t>, uint32_t> part_tags;
  void initAliasTypes();
  uint32_t newAliasType(uint32_t parent);
  uint32_t plainTag(uint32_t type);
  uint32_t builtinAliasType(TypeKind kind);
  uint32_t pointerAliasType(QualType t);
  uint32_t aliasType(QualType t);
  uint32_t recordAliasType(const Record &r);

  bool classifyRecord(QualType t, uint64_t offset, uint8_t classes[3]) const;
  PassInfo classifyAggregate(QualType t, bool is_result);
  bool addFloats(QualType t, QualType &element, uint64_t &count) const;
  PassInfo classifyAAPCS64(QualType t, bool is_result);
  PassInfo classifyMS(QualType t, bool is_result);

public:
  ModuleInfo &m;
  std::vector<Func> &funcs;
  const LowerOptions &options;
  const SourceManager &sources;
  // Null without -g.
  std::unique_ptr<DebugInfo> debug;
  bool contracts = options.contracts;
  // Where the functions that initialize variables begin in ModuleInfo::structors.
  uint32_t first_initializer = ~0u;
  // For macOS: the functions that register destructor functions. finish() puts them behind all other constructors, so
  // that destructor functions run before the destructors of variables.
  OwnedVec<Structor> exit_registrations;
  // What has to take the older path, or empty.
  std::string unsupported;
  // Of pointers to virtual tables; 0 if types say nothing about aliasing.
  uint32_t vtable_tag = 0;
  TypeId void_type, i1, i8, i16, i32, i64, ptr, f16, f32, f64, i128, x87;

  Lowering(Arena &arena, ModuleInfo &m, std::vector<Func> &funcs, const LowerOptions &options,
           const SourceManager &sources);
  void define(const Function &f, const Body &body) override;
  void defineVirtualTable(const Record &r) override { tableSymbol(r); }
  bool defineVariables(TranslationUnit &unit) override;
  void disableContraction() override { contracts = false; }
  // Whether instructions multiply and add with one rounding.
  bool hasFMA() const { return m.target.isAArch64() || (options.x86_features & x86_fma) == x86_fma; }
  // After the parser: what the whole file says about each symbol.
  void finish(const TranslationUnit &unit);

  // Before the first function.
  void describeSource(std::string_view path, std::string_view directory, const WrittenTypes &written,
                      uint32_t language);
  // `scope`: SourceLocation::scope.
  uint32_t locationId(SourceLoc loc, uint32_t scope);
  // Index in ModuleInfo::subprograms, or ~0 without -g.
  uint32_t subprogramOf(const Function &f, uint32_t symbol, const Body &body);

  void fail(std::string_view reason) {
    if (unsupported.empty())
      unsupported = reason;
  }
  static int64_t tableOffset(const Function &f) {
    assert(f.vtable_index >= 0 && "a virtual function of a class that is not complete");
    return f.vtable_index;
  }
  // A pointer to the member function: the first word unless it is an address, and the second.
  // Itanium: a virtual one is its offset in the table + 1. Arm: the offset, and the lowest bit of the adjustment is
  // set, which is doubled.
  std::pair<int64_t, int64_t> methodWords(const Function *f, int64_t adjustment) const {
    const bool is_virtual = f && f->is_virtual;
    if (m.target.isMacOS())
      return {is_virtual ? tableOffset(*f) : 0, 2 * adjustment + is_virtual};
    return {is_virtual ? tableOffset(*f) + 1 : 0, adjustment};
  }
  // The type of a scalar or vector as a value.
  TypeId valueType(QualType t);
  bool hasPointerAt(QualType t, uint64_t offset) const;
  // The same in memory: _Bool has 8 bits.
  TypeId memoryType(QualType t) {
    return t->isBool()     ? i8
           : t->isVector() ? vectorType(valueType(t.element()), std::bit_ceil(t->count))
                           : valueType(t);
  }
  TypeId integerType(unsigned bits);
  TypeId vectorType(TypeId element, uint64_t count);
  // Of a comparison of vectors.
  TypeId maskType(uint64_t count);
  // Whether no value of the type uses the bytes from `begin` to `end`.
  bool isPadding(QualType type, uint64_t begin, uint64_t end) const;
  TypeId pairType(TypeId a, TypeId b);
  // Of a result: a struct if there is more than one part.
  TypeId typeOfParts(const PassInfo &pass);
  // Param::num_grouped of the part.
  uint8_t groupedParts(const PassInfo &pass, unsigned i) const {
    return m.target.isAArch64() && !i && pass.num_parts > 1 ? pass.num_parts : 0;
  }
  // Whether the dynamic linker may take the definition of another image.
  bool isCoalesced(DataLinkage linkage) const { return m.target.isMacOS() && linkage == DataLinkage::LinkOnce; }
  // Constructors and destructors return the object in the ABI of Arm.
  TypeId structorResult(Variant v) const { return m.target.isMacOS() && v != Variant::Deleting ? ptr : void_type; }

  uint32_t aliasTag(QualType t, const Record *outer, uint64_t offset);
  PassInfo classifyArgument(QualType t, ArgRegs &regs);
  // Returns the operand of a call of `f` that passes the parameter `n`, from 1 with `this`, + 1; 0 if no single
  // operand does.
  uint8_t operandOfParameter(const Function &f, unsigned n);
  PassInfo classifyResult(QualType t, CallConv convention = {});
  uint32_t signatureId(std::span<const Param> params, const Param &result, bool is_vararg,
                       CallConv convention = {});
  uint32_t callId(const CallInfo &call);
  // Of the calls that mark lifetimes, or ~0 at -O0.
  uint32_t lifetime_start = ~0u, lifetime_end = ~0u;

  uint32_t symbolOf(const Entity &e);
  uint32_t symbolOf(const Function &f, Variant variant);
  // Under a name that is made up for it.
  uint32_t namedSymbol(const std::string &name);
  // __dso_handle
  uint32_t handleSymbol();
  // Of a variable of libgcc or compiler-rt, which is in the same executable or shared object.
  uint32_t cpuModelSymbol(std::string_view name);
  void defineData(uint32_t symbol, std::span<const TableWord> words, DataLinkage linkage);
  // Whether other files share the entity or may refer to it.
  DataLinkage linkageOf(const Entity &e);
  // `limits`: see hir::visibilityLimits.
  Visibility visibilityWith(uint8_t limits, bool is_definition) const;
  Visibility visibilityOf(const Entity &e, bool is_definition) const;
  // `model`, or the cheaper one that the attribute or the option promises.
  TLSModel promisedModel(const Entity &e, TLSModel model) const;
  uint32_t tableSymbol(const Record &r);
  uint32_t tableOfTablesSymbol(const Record &r);
  uint32_t typeInfoSymbol(QualType t);
  const VTableGroup &groupOf(const Record &r);
  uint32_t guardSymbol(const Variable &v);
  uint32_t thunkSymbol(const Function &f, Variant variant, Adjustment object, Adjustment result,
                       const Body *body = nullptr);
  // A function that destroys an array at a constant address.
  uint32_t threadWrapperSymbol(const Variable &v);
  void addThreadInitializer(const Variable &v, uint32_t function);
  void defineThreadWrappers();
  uint32_t arrayDestructorSymbol(QualType array);
  // The frame of a coroutine that does nothing when it is resumed or destroyed.
  uint32_t noopCoroutineSymbol(const Function &user);
  // A function of the runtime library.
  uint32_t librarySymbol(std::string_view name);
  uint32_t stringSymbol(const StringLiteral &s, uint32_t align = 1);
  // A constant of 16 bytes that has no other form.
  uint32_t opaqueConstant(unsigned __int128 bits);
  // An array of the addresses of the type infos.
  uint32_t typeInfoList(std::span<const QualType> types);
  // Of `size` bytes. False if `n` is not constant.
  bool makeImage(const Body &body, NodeId n, QualType type, uint64_t size, Image &out);
  bool copyImage(const Variable &v, uint64_t offset, uint64_t size, uint64_t at, Image &out);
  // Constants of an initializer: what is not constant is left 0 and appended to `rest`.
  uint32_t constantSymbol(const Body &body, std::span<const Init> inits, QualType type, uint64_t size, uint32_t align,
                          std::vector<Init> &rest);
};

bool isConstObject(QualType t);
// Whether accesses of the type may alias all others: it, or a typedef that names it, has the attribute.
bool hasMayAlias(QualType t);
// Fills `out`, and what `info` says about the parameters and labels. `coroutine`: the frame if the function is one.
void lowerFunction(Lowering &l, const Function &f, const Body &body, Variant variant, FunctionInfo &info, Func &out,
                   const CoroutineFrame *coroutine = nullptr);
// Before the body is lowered again: the slots and labels are those of the first time.
void forgetSlots(const Function &f, const Body &body);
// The same function for another object of a class derived from its own. It calls the function, or is a copy of `body`.
void lowerThunk(Lowering &l, const Function &f, const Body *body, Variant variant, Adjustment object, Adjustment result,
                FunctionInfo &info, Func &out);
void lowerDeletingDestructor(Lowering &l, const Function &f, FunctionInfo &info, Func &out);
void lowerThreadWrapper(Lowering &l, const Variable &v, uint32_t initializer, bool is_known, FunctionInfo &info,
                        Func &out);
void lowerArrayDestructor(Lowering &l, const Function &f, QualType array, FunctionInfo &info, Func &out);
void lowerExitRegistration(Lowering &l, const Function &f, FunctionInfo &info, Func &out);
// What f.resume keeps in the frame. It has the two functions first, and then the promise.
struct CoroutineFrame {
  struct Slot {
    uint64_t offset = 0;
    uint32_t align = 1;
  };
  uint32_t resume = 0, destroy = 0;
  uint64_t size = 0;
  // `last`: of add().
  Slot number, owner, last;
  // Those that the function sets before it calls f.resume.
  std::vector<std::pair<const Variable *, Slot>> variables;
  Slot add(uint64_t bytes, uint32_t align);
};
// The parts of a coroutine; `f` is lowered after them. Fills `frame`.
void lowerResume(Lowering &l, const Function &f, const Body &body, CoroutineFrame &frame, FunctionInfo &info,
                 Func &out);
void lowerDestroy(Lowering &l, const Function &f, const CoroutineFrame &frame, FunctionInfo &info, Func &out);
void lowerNoopCoroutine(Lowering &l, const Function &user, FunctionInfo &info, Func &out);
} // namespace lamvil::hir
