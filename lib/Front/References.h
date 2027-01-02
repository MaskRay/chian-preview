//===- References.h - What each name in the source means --------*- C++ -*-===//
#pragma once

#include "Front/Unit.h"

namespace lamvil::front {
// See hir::Client::describe.
std::string describe(const Unit &u, const DeclTree &t, const Identifier *id);

// For ParserOptions::has_references. The declarations and names are read from the trees in the end, which all stay for
// that. A template is one tree with its instances, so names in it need no instance.
class References {
  struct Choice {
    const Identifier *name;
    SourceLoc declared;
    // Overload resolution or an instance can still say something else.
    bool is_guess;
    bool is_function, is_virtual;
    // Of a constructor or conversion function: the name of the reference that no name in the source makes.
    const Identifier *unspelled;
  };
  using Choices = SmallVector<Choice, 1>;
  // The analysis places an expression by the token that messages point to, or by the "return" or "new" around it.
  // To clang's index it is where its first token or the type is.
  std::unordered_map<SourceLoc, SourceLoc> places;
  // The names of constructors in their declarations: what these call for bases and members is not written.
  std::unordered_set<SourceLoc> constructors;
  // The tokens of a function or class, and the place that references to it have.
  struct Span {
    SourceLoc first = 0, last = 0, declared = 0;
  };
  Unit &u;
  // What the analysis finds: members of objects, and one of several functions. Calls that nobody wrote are at the
  // place of another name.
  DenseMap<SourceLoc, Choices> choices;
  OwnedVec<hir::Reference> found;
  OwnedVec<hir::Declaration> declarations;
  // Of the specializations seen so far, what they declare: each is apart from its primary template.
  std::unordered_set<const DeclTree *> specializations;
  // For make_unique and its like: the constructors that a forwarding function calls with new, and the forwarding
  // functions and constructors that it calls. A call of such a function is also one of those constructors, which an
  // index cannot see.
  struct Forwards {
    SmallVector<const Function *, 1> constructors, calls;
  };
  std::unordered_map<const Function *, Forwards> forwarding;
  struct ForwardingCall {
    SourceLoc loc;
    const Function *callee;
  };
  OwnedVec<ForwardingCall> forwarding_calls;
  // By the place of a template-id, its instance. The end of the unit knows what that is instantiated from.
  std::unordered_map<SourceLoc, const Decl *> named_classes;
  // The first declaration of an explicit specialization that has several, or the definition of a class.
  std::unordered_map<const Decl *, const DeclTree *> first_specializations;
  std::unordered_map<const DeclTree *, const DeclTree *> redeclared;
  // Classes without a definition that something points at. A friend declaration or an elaborated specifier that
  // declares one has no declaration of its own.
  mutable std::unordered_set<const ClassTree *> undefined_classes;
  // The pattern of the last template, which was declared with it.
  const DeclTree *declared_pattern = nullptr;
  // The class of the last friend declaration, and what the last explicit instantiation has.
  const DeclTree *befriended = nullptr, *instantiated = nullptr;
  std::unordered_map<const DeclTree *, const Decl *> friend_targets;
  // By the analysis, each null if it found several: the type of a variable, and the class or enumeration in it.
  struct VariableType {
    QualType type;
    const Decl *named;
  };
  // By DeclTree, or for a structured binding by Symbol.
  std::unordered_map<const void *, VariableType> variable_types;
  // The values of enumerators and the offsets of fields by the analysis; empty if the instances of a template disagree.
  std::unordered_map<const DeclTree *, std::optional<__int128>> values;
  // Declaration::id by `declared`.
  std::unordered_map<SourceLoc, uint64_t> ids;
  // The names that typedefs give to classes and enumerations without one.
  std::unordered_map<const DeclTree *, const Identifier *> typedef_names;
  // Of the key that is being made: the template parameters that its tokens can name, and the aliases looked through.
  std::unordered_map<const Identifier *, std::string> param_names;
  unsigned key_depth = 0;
  std::unordered_map<const TypeTree *, std::string> alias_keys;
  struct Underlying {
    const TypeTree *type;
    uint32_t base;
    unsigned quals;
    // Of the last alias on the way; null without one.
    const Scope *alias_scope;
  };
  // Of the walk in send(): the function or class that it is in.
  const DeclTree *const *container = nullptr;

  // What is left of the steps to find one name: the types of templates can go in circles.
  static constexpr unsigned max_steps = 64;
  unsigned num_steps = 0;
  // DeclTree::base of what typeOf() returned.
  uint32_t type_base = 0;

  // What names in templates most likely mean, by the types that declarations have in the source: the primary template
  // is taken for each of its instances, and the default argument for a parameter.
  const Symbol *symbolOf(const NameTree &n);
  const Symbol *memberOf(const ClassTree *c, const Identifier *id);
  const Symbol *memberOf(const ExprTree &member);
  // Of the functions of one name, the one that the call most likely means by its number of arguments and the constness
  // of the object; `s` if none.
  const Symbol *calledBy(const Symbol *s, const ExprTree &call, bool in_const);
  const ClassTree *classOf(const Symbol *s);
  const ClassTree *classOf(const TypeTree *t);
  const TypeTree *typeOf(const Symbol *s);
  const TypeTree *typeOf(const ExprTree &e);

  // What was chosen for `name` at `loc`; null if nothing was.
  Choice *chosenAt(SourceLoc loc, const Identifier *name);

  SourceLoc locOf(const DeclTree &t) const;
  SourceLoc locOf(const Decl &d) const;
  // The one that says what `s` is: not a redeclaration, an injected name or a using-declaration.
  const Symbol &firstOf(const Symbol &s) const;
  SourceLoc declarationOf(const Symbol &s) const;
  // The place that references to what `t` declares have.
  SourceLoc declaredBy(const DeclTree &t) const;
  // Those of `undefined_classes` that no declaration has.
  void declareUndefined();
  SourceLoc parentOf(const Scope *s) const;
  SourceLoc typeNamed(const TypeTree *t);
  // What a reference calls it: a class has one name for its constructors, destructor and conversion functions.
  const Identifier *writtenName(const Function &f);
  // `is_lambda`: it is the operator() of one.
  void declare(const DeclTree &d, bool is_lambda);
  // `likely`: what `n` means if no instance has said.
  void addName(SourceLoc loc, const NameTree &n, const Symbol *s, const Symbol *likely, DepthMask mask, uint8_t roles);
  void addDeclaration(const DeclTree &d);
  void notePlaces(const ExprTree &e, uint32_t base);
  void addUnspelled(OwnedVec<Span> &spans);
  // `base`: what its extents count from. True if `e` calls an operator().
  bool addOperator(const ExprTree &e, uint32_t base);

  // Declaration::value of `d`, if it is known.
  void noteNumber(hir::Declaration &line, const DeclTree &d) const {
    if (const auto it = values.find(&d); it != values.end() && it->second)
      line.has_value = true, line.is_negative = *it->second < 0, line.value = uint64_t(*it->second);
  }
  // The references at invocations of macros, where the bodies have their names too.
  void addBodyNames();
  // The definitions of macros, and the inclusions and skipped ranges to the client.
  void addPreprocessing();

  // Identity.cpp: the keys that Declaration::id is a hash of. `base` is what the extents count from.
  void identify(const hir::Declaration &line, const DeclTree &d);
  void identifyNamespace(const hir::Declaration &line, const Scope &around);
  uint64_t identifyMacro(const PreprocessingRecord::Definition &macro) const;
  std::string keyOf(const hir::Declaration &line, const DeclTree &d);
  void placeKey(SourceLoc loc, std::string &out) const;
  void fileKey(SourceLoc loc, std::string &out) const;
  void paramKey(const Symbol &param, std::string &out) const;
  void tokenKey(uint32_t first, uint32_t last, std::string &out) const;
  void noteParams(const TemplateTree *t);
  void noteParams(const Scope *s);
  void scopeKey(const Scope *s, SourceLoc loc, std::string &out);
  bool specializedScopeKey(const DeclTree &t, uint32_t base, std::string &out);
  void classKey(const ClassTree &c, std::string &out);
  void enumKey(const EnumTree &e, std::string &out);
  void argKey(const ArgTree &a, uint32_t base, std::string &out);
  void argsKey(std::span<const ArgTree> args, uint32_t base, std::string &out, const TemplateTree *of = nullptr);
  Underlying underlyingOf(const TypeTree *t, uint32_t base);
  const std::string &aliasedKey(const Underlying &u);
  void nameKey(const NameTree &n, uint32_t base, std::string &out);
  void typeKey(const TypeTree *t, uint32_t base, std::string &out, unsigned quals = 0, bool is_param = false);
  void bareKey(const TypeTree &t, uint32_t base, std::string &out);
  void paramsKey(const FunctionTypeTree &f, uint32_t base, std::string &out);
  void noexceptKey(const FunctionTypeTree &f, uint32_t base, std::string &out);
  void headKey(const TemplateTree &t, std::string &out);

public:
  // Everything that is declared in a namespace.
  OwnedVec<const DeclTree *> trees;
  // The template parameters in front of declarations. Those of the classes around a member that is defined outside
  // of them are in no tree.
  OwnedVec<const DeclTree *> listed_params;
  // Those in no declaration, as of using-directives, with the token that their extents count from.
  std::vector<std::pair<uint32_t, const NameTree *>> names;
  // Where the analysis reads an lvalue, in instances of templates too.
  OwnedVec<SourceLoc> reads;

  explicit References(Unit &u) : u(u) {}
  // The class that E in "E." or "E->" most likely has if it depends on parameters, or null.
  const ClassTree *likelyClassOf(const ExprTree &object, bool is_arrow);
  const ClassTree *likelyClassOf(const TypeTree &type);
  // What the constraints of a template parameter T say that T has, for E of this type in "E.", "E->" or, with
  // `is_scope`, "T::". `clause`: another constraint, or null.
  struct Demand {
    const Identifier *name;
    // f(1, 2), or null.
    const ExprTree *call;
    // DeclTree::base of the call.
    uint32_t base;
  };
  std::vector<Demand> demandsOf(const ExprTree &object, bool is_arrow, const ExprTree *clause);
  std::vector<Demand> demandsOf(const TypeTree &type, bool is_scope, const ExprTree *clause);
  // The type that the variable, member or function in `e` is declared with, or null. `e`, and a type that is not
  // declared, belong to `base`, which gets the DeclTree::base of the type.
  const TypeTree *declaredTypeOf(const ExprTree &e, uint32_t &base);
  // The functions that f( or E.f( can mean, and the constructors of a class.
  std::vector<const FunctionTree *> likelyFunctionsOf(const ExprTree &callee);
  std::vector<const FunctionTree *> likelyConstructorsOf(const TypeTree &type);
  void add(SourceLoc loc, const Identifier *name, SourceLoc declared, uint8_t roles = 0);
  void choose(const Cx &cx, SourceLoc loc, const Decl &d, bool is_guess = false);
  // What was chosen at `loc` to convert an expression implicitly is at that one, `at`.
  void placeConversion(const Cx &cx, SourceLoc loc, SourceLoc at);
  // The function that `cx` checks constructs with `constructor` in a new expression.
  void constructs(const Cx &cx, const Decl &constructor);
  // `c` is the first declaration that is no friend of the class that `old` declares.
  void reveal(const ClassTree &old, const ClassTree &c) { redeclared[&old] = &c; }
  // The class of an instance that the template-id at `loc` names.
  void nameClass(const Cx &cx, SourceLoc loc, const Decl &c);
  SourceLoc specializationAt(SourceLoc loc) const;
  // What a range-for at `loc` calls for an element, its operator* and a conversion, is at its ':', `at`.
  void placeElement(const Cx &cx, SourceLoc loc, SourceLoc at);
  void addOverride(const Function &f, const Function &overridden);
  // `t` declares the explicit specialization `d`.
  void specialize(const DeclTree &t, const Decl &d);
  // The friend declaration `f` means `target`, which overload resolution by name alone cannot tell.
  void befriend(const Cx &cx, const FunctionTree &f, const Decl &target);
  // `variable`: a DeclTree, or the Symbol of a structured binding.
  void noteType(const void *variable, QualType type);
  // Null if the analysis did not find the type, or several.
  QualType typeOfVariable(const void *variable) const {
    const auto it = variable_types.find(variable);
    return it == variable_types.end() ? QualType() : it->second.type;
  }
  // `d`: an enumerator or a field.
  void noteValue(const DeclTree &d, __int128 value) {
    if (const auto [it, is_new] = values.try_emplace(&d, value); !is_new && it->second != value)
      it->second.reset();
  }
  // A typedef or alias is the name of an unnamed class or enumeration for linkage.
  void nameForLinkage(const DeclTree &tag, const Identifier &name) { typedef_names.try_emplace(&tag, &name); }
  // Of "namespace N { }", which has no tree, or of an alias of a namespace.
  void declareNamespace(SourceLoc loc, SourceLoc first, SourceLoc last, const Scope &around, const Identifier *name,
                        SourceLoc declared, hir::Declaration::Kind kind);
  void send();
};
} // namespace lamvil::front
