//===- Client.h - What a front end gets and gives ---------------*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"
#include "HIR/WrittenTypes.h"
#include <functional>
#include <memory>
#include <string>

namespace lamvil::front {
struct DeclTree;
}

namespace lamvil::hir {
struct ParserOptions {
  Triple target;
  LangOptions lang;
  bool unsigned_char = false, common = false, gnu89_inline = false;
  // Calls of library functions may be treated as builtin ones.
  bool builtin = true;
  // The names of -fno-builtin-NAME, each with a space on both sides.
  std::string not_builtin;
  // The client gets the used functions that another file defines too.
  bool inline_definitions = false;
  // The global operator delete gets the size.
  bool sized_deallocation = false;
  // -fstrict-flex-arrays=: which arrays at the end of a struct can go on behind it for __builtin_object_size, 0 to 3.
  unsigned strict_flex_arrays = 0;
  // Bits of X86Features.h, which all functions have.
  uint32_t x86_features = 0;
  // In bytes, of objects that are always lock-free: 16 with -mcx16.
  uint32_t max_atomic_size = 8;
  bool rtti = true, exceptions = true;
  // Indirect branches are checked, which nocf_check turns off.
  bool tracks_branches = false;
  // Private and protected members can only be used where the standard allows it.
  bool access_control = true;
  // Not with -ffreestanding.
  bool hosted = true;
  // Signed arithmetic that overflows is no error.
  bool wrapv = false;
  // Of the interpreter of constant expressions, which takes several for what clang counts as one.
  uint32_t max_constexpr_steps = 1 << 22;
  // In the end, reads for errors what nothing used: declarations that wait and bodies of inline functions.
  bool reads_all = true;
  // The client gets the declarations and references.
  bool has_references = false;
  // Declarations and bodies in headers are read when something uses them. An index wants all of them where they are.
  bool lazy_declarations = true;
  // Completion: the identifier in the source that stands for the cursor. The client gets the names that fit there, and
  // only what these need is read.
  std::string_view cursor;
};

// Everything at file scope, in the order of the source.
struct TranslationUnit {
  std::vector<Entity *> definitions;
  // The nodes of the initializers at file scope.
  Body globals;
  // Assembler outside of functions.
  std::vector<std::string_view> assembler;
  // Of the main file, for the function that initializes variables.
  std::string name;
  // Null without -g.
  std::unique_ptr<WrittenTypes> written;
};

// A name in the source that means a declaration. `declared` is the `declared` of a Declaration that the client gets,
// except for template parameters.
struct Reference {
  // What the name does there, as clang's index has it.
  // Implicit: a call of a constructor or conversion function, which no name spells.
  // Override: at the name of a function that overrides the one declared, if the analysis completes its class.
  enum Role : uint8_t {
    Call = 1,
    Read = 2,
    Write = 4,
    Address = 8,
    Base = 16,
    Dynamic = 32,
    Implicit = 64,
    Override = 128
  };
  // The name, and the first declaration of what it means or the definition of a class.
  SourceLoc loc = 0, declared = 0;
  // The function or else the class that the name is in, by the place that references to it have; 0 at file scope.
  // Lambdas, variables and fields are no containers: what is in them is in the function or class around them.
  SourceLoc container = 0;
  const Identifier *name = nullptr;
  uint8_t roles = 0;
  // `loc` is in a #define: where the name is written that an invocation gives this meaning. Without a container.
  bool is_in_define = false;
};

// What the source declares.
struct Declaration {
  // Those of clang's index.
  enum Kind : uint8_t {
    Namespace,
    NamespaceAlias,
    Struct,
    Class,
    Union,
    Enum,
    Enumerator,
    Field,
    StaticMember,
    Function,
    Method,
    StaticMethod,
    Constructor,
    Destructor,
    Conversion,
    Variable,
    Parameter,
    TypeAlias,
    Concept,
    Using,
    // By a #define; `declared` is its own place, also if the name is defined again.
    Macro,
    // Those that have a name.
    TemplateTypeParameter,
    NonTypeTemplateParameter,
    TemplateTemplateParameter
  };
  // The name, the first and the last token, and the place that references to it have.
  SourceLoc loc = 0, first = 0, last = 0, declared = 0;
  // The namespace, class, enumeration or function that has it, by `declared`; 0 at file scope. Unlike
  // Reference::container also namespaces, and the class of a definition outside of it.
  SourceLoc parent = 0;
  // Of a variable, field, parameter or alias: the class, enumeration, alias or template parameter that its type
  // names, also behind pointers, references and arrays. Of a variable whose type is deduced, the class or enumeration,
  // unless the instances of a template disagree. Else 0.
  SourceLoc type = 0;
  // Null for classes and enumerations without one.
  const Identifier *name = nullptr;
  Kind kind = Namespace;
  bool is_definition = false;
  // Of a variable or function: what this declaration says.
  Storage storage = Storage::None;
  // Of an enumerator: its value in two's complement. Of a field: its offset in bits in the class that declares it.
  // Unknown if instances of a template disagree on it, or if there is no instance and it is in a template.
  bool has_value = false, is_negative = false;
  uint64_t value = 0;
  // A hash of the name, the scope and the types, equal in all files that declare the entity and in all Declarations
  // with one `declared`. What is internal, local or unnamed has presumed file names in it. Files disagree where they
  // first write a constant expression, deducible template arguments or a default that names a parameter differently.
  uint64_t id = 0;
  // For Client::describe. Null for a macro.
  const front::DeclTree *tree = nullptr;
};

// For an editor: what a name at the cursor can be, one for each function of an overload set.
struct Completion {
  const Identifier *name;
  Declaration::Kind kind;
  // As "int f(int a, char b = 'x')" or "Item *first". Empty for types, and if the declaration has not been read.
  // Behind "case", an enumerator that its name alone does not find has its qualified name.
  // "void run(int n) override" for a virtual function of a base that the class can declare here.
  // "run(1, 2)" for a member that a constraint of a template parameter names in this way.
  std::string text;
  // A member of a base.
  bool is_inherited;
  // A member that is not public, seen from outside of its class.
  bool is_hidden;
};

// For an editor: a function as "int f(int a, char b)".
struct Signature {
  // Null for a pointer to a function, and for what is only likely in a template.
  const Function *function;
  std::string text;
  // Where each parameter begins and ends in `text`.
  std::vector<std::pair<uint32_t, uint32_t>> params;
  // It ends with an ellipsis or a pack.
  bool takes_more;
};

// What becomes of the definitions. A body is only valid during the call unless Function::body has it.
class Client {
public:
  // What something emitted refers to for the first time; the parser takes it from here.
  std::vector<const Entity *> first_uses;
  // C++: reads the declaration outside of the class that defines a member of an instance; the linkage depends on it.
  std::function<void(const Function &)> find_definition;
  // To be called before a class that is not complete decides something: its definition may not have been read yet.
  std::function<void(const Record &)> define_class;
  // To be called before an entity gets its name: what the templates in it demand is part of it.
  std::function<void(const Entity &)> prepare_name;
  // To be called in declare(): the declaration without specifiers and initializer, types as they are written, such as
  // "int f(int a, char b = 'x')" or "Item *first". Empty for what has no type.
  std::function<std::string(const Declaration &)> describe;
  virtual ~Client() = default;
  // Declarations there are only read when something uses them.
  virtual bool isInHeader(SourceLoc) const { return false; }
  // Each body, also of functions that are never used.
  virtual void check(const Function &, const Body &) {}
  virtual void define(const Function &f, const Body &body) = 0;
  // In the end, with ParserOptions::has_references: both in the order of the source.
  virtual void declare(const Declaration &) {}
  virtual void refer(const Reference &) {}
  // Before those: each #include with the name as written and the file that it means, and what conditionals leave
  // out, from the directive in front to the one behind.
  virtual void include(SourceLoc, SourceLoc, const std::string &) {}
  virtual void skipped(SourceLoc, SourceLoc) {}
  // With ParserOptions::cursor: what fits there, sorted by name.
  virtual void complete(std::span<const Completion>) {}
  // If the cursor is in the arguments of a call, the functions that it can mean, and how many arguments are in front.
  virtual void overloads(std::span<const Signature>, uint32_t) {}
  // #pragma STDC FP_CONTRACT OFF: no product of a later function is rounded together with a sum.
  virtual void disableContraction() {}
  // Something in what was defined is not supported: another compiler takes the file.
  virtual bool hasRefused() const { return false; }
  // An explicit instantiation has the virtual table even if nothing here uses it.
  virtual void defineVirtualTable(const Record &) {}
  // At the end of the file: the variables that are needed. Called until it finds no new ones.
  virtual bool defineVariables(TranslationUnit &unit) = 0;
};
} // namespace lamvil::hir
