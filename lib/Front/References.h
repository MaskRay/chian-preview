//===- References.h - What each name in the source means --------*- C++ -*-===//
#pragma once

#include "Front/Unit.h"

namespace lamvil::front {
// For ParserOptions::has_references. The declarations and names are read from the trees in the end, which all stay for
// that. A template is one tree with its instances, so names in it need no instance.
class References {
  struct Choice {
    SourceLoc declared = 0;
    // Overload resolution or an instance can still say something else.
    bool is_guess = true;
    bool is_function = false, is_virtual = false;
    // Of a constructor or conversion function: the name of the reference that no name in the source makes.
    const Identifier *unspelled = nullptr;
  };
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
  std::map<std::pair<SourceLoc, const Identifier *>, Choice> choices;
  OwnedVec<hir::Reference> found;
  OwnedVec<hir::Declaration> declarations;
  // Of the specializations seen so far, what they declare: each is apart from its primary template.
  std::unordered_set<const DeclTree *> specializations;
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
  // Of the walk in send(): the function or class that it is in.
  const DeclTree *const *container = nullptr;

  // What is left of the steps to find one name: the types of templates can go in circles.
  unsigned num_steps = 0;

  // What names in templates most likely mean, by the types that declarations have in the source: the primary template
  // is taken for each of its instances, and the default argument for a parameter.
  const Symbol *symbolOf(const NameTree &n);
  const Symbol *memberOf(const ClassTree *c, const Identifier *id);
  const Symbol *memberOf(const ExprTree &member);
  const ClassTree *classOf(const Symbol *s);
  const ClassTree *classOf(const TypeTree *t);
  const TypeTree *typeOf(const Symbol *s);
  const TypeTree *typeOf(const ExprTree &e);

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
  void addName(SourceLoc loc, const NameTree &n, const Symbol *s, DepthMask mask, uint8_t roles);
  void addDeclaration(const DeclTree &d);
  void notePlaces(const ExprTree &e, uint32_t base);
  void addUnspelled(OwnedVec<Span> &spans);
  // `base`: what its extents count from. True if `e` calls an operator().
  bool addOperator(const ExprTree &e, uint32_t base);

public:
  // Everything that is declared in a namespace.
  OwnedVec<const DeclTree *> trees;
  // Those in no declaration, as of using-directives, with the token that their extents count from.
  std::vector<std::pair<uint32_t, const NameTree *>> names;
  // Where the analysis reads an lvalue, in instances of templates too.
  OwnedVec<SourceLoc> reads;

  explicit References(Unit &u) : u(u) {}
  void add(SourceLoc loc, const Identifier *name, SourceLoc declared, uint8_t roles = 0);
  void choose(const Cx &cx, SourceLoc loc, const Decl &d, bool is_guess = false);
  void addOverride(const Function &f, const Function &overridden);
  // `t` declares the explicit specialization `d`.
  void specialize(const DeclTree &t, const Decl &d);
  // Of "namespace N { }", which has no tree, or of an alias of a namespace.
  void declareNamespace(SourceLoc loc, SourceLoc first, SourceLoc last, const Scope &around, const Identifier *name,
                        SourceLoc declared, hir::Declaration::Kind kind);
  void send();
};
} // namespace lamvil::front
