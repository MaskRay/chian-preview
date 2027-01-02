//===- Initialization.h - Conversions, candidates, initial values -*- C++ -*-===//
// Included by Unit.h.
#pragma once

namespace lamvil::front {
// "1st" for 0.
std::string ordinal(size_t i);

// Overloading.cpp: implicit conversions and overload resolution
struct Overloading : Part {
  using Part::Part;
  // The set that a node of the kind OverloadSet stands for.
  const Overloads &overloadsOf(const Cx &cx, NodeId e);
  // The function, or what a template of functions declares, with its type; null after an error.
  Function *signatureOf(const Decl &d);

  bool isSame(QualType a, QualType b);
  bool isSameUnqualified(QualType a, QualType b);
  // Whether they differ only in qualifiers, at any level.
  bool isSimilar(QualType a, QualType b, bool with_bounds = false);
  // Whether a pointer to `from` converts to one to `to` by adding qualifiers. Both are similar.
  bool addsQualifiers(QualType from, QualType to);
  bool isBaseOf(QualType base, QualType derived);

  NodeId toBase(const Cx &cx, NodeId object, const Record &base, SourceLoc loc);
  NodeId followPath(const Cx &cx, NodeId object, std::span<const uint32_t> path, SourceLoc loc);
  // A direct base or the virtual one, even if a conversion to the class is ambiguous.
  NodeId toPart(const Cx &cx, NodeId object, const Record &base, bool is_virtual, SourceLoc loc);
  NodeId toDerived(const Cx &cx, NodeId object, const Record &derived, SourceLoc loc);
  NodeId pointerToBase(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc);
  NodeId pointerToDerived(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc);

  // The function of an overloaded name that has the type, for its address, or null.
  // `is_any_class`: the class of a pointer to member does not matter, a cast changes it.
  int compareTemplates(const Template &x, const Template &y, bool is_reversed = false, size_t num_args = ~size_t(0));
  int compareAddressConstraints(const Function &f, const Function &g);
  int compareInstances(const Function &f, const Function &g, size_t num_explicit);
  Function *functionOfType(const Cx &cx, NodeId e, QualType type, bool is_any_class = false);
  // Whether `f` is better than all others of its type that the name `e` stands for.
  bool checkAddress(const Cx &cx, const Function &f, NodeId e, QualType type, SourceLoc loc);
  bool isAmbiguousAddress(const Cx &cx, const Function &f, NodeId e, QualType type);
  // The only function of an overloaded name, or null.
  Function *onlyFunction(const Cx &cx, NodeId e);
  // The type of `e` for an error: of a name with a single function, the type of that.
  QualType shownType(const Cx &cx, NodeId e);
  StandardConversion standardConversion(const Cx &cx, NodeId e, QualType to);
  bool isReferenceRelated(QualType to, QualType from);
  bool isReferenceCompatible(QualType to, QualType from);
  // Conversion functions of the class and its bases, and templates of them, without hidden ones.
  void collectConversions(const Cx &cx, const Record &r, SmallVector<Decl *> &found);
  // Returns whether `d` is a using-declaration for a conversion function that a function in `members`, declared in the
  // same class, hides.
  bool isHiddenConversion(Decl &d, std::span<Decl *const> members);
  // Adds what `operator T` names in a class to `found`: functions and instances of templates that return `to`, or if
  // there are none, those of the bases. Templates of bases only count if no base has a function.
  // `deduces`: false to add the templates themselves.
  void findConversion(const Cx &cx, const Record &r, QualType to, SmallVector<Decl *> &found, bool deduces = true);
  // `to`: without a reference, or a reference that can bind to the result directly.
  // `only_values`: of the conversion functions, only those that return the type itself.
  // `is_ranking`: for the rank of an argument that a reference binds to directly, where constructors do not count.
  Conversion userConversion(const Cx &cx, NodeId e, QualType to, bool with_explicit, bool only_values = false,
                            bool is_ranking = false);
  // Of the object that a member function is called on.
  Conversion objectConversion(const Cx &cx, NodeId object, const Function &f);
  bool isStringForArray(const Cx &cx, QualType type, NodeId e);
  Conversion listConversion(const Cx &cx, NodeId list, QualType to);
  // The implicit conversion of an argument to the type of a parameter. `may_be_open`: a user-defined one is only noted.
  Conversion conversionTo(const Cx &cx, NodeId e, QualType to, bool may_be_open = false);

  // Return 1 if `a` is better, -1 if `b` is, otherwise 0.
  int compareStandard(const StandardConversion &a, const StandardConversion &b);
  int compareConversions(const Conversion &a, const Conversion &b);
  int compareCandidates(const Candidate &a, const Candidate &b);
  const Candidate *bestCandidate(const SmallVector<Candidate> &candidates, bool &is_ambiguous);

  // Whether a member hides one of a base that a using-declaration names: both functions, or both templates.
  bool hidesInherited(const Decl &own, const Decl &other);
  // Whether `d` and `e` are one function. Namespaces do not tell functions of C apart.
  bool isSameEntity(const Decl &d, const Decl &e);
  // The functions and templates of functions in `found`, each once, without those that others hide.
  // `keeps_using`: write the using-declarations that name them, for addCandidates, which needs their classes.
  void collectOverloads(std::span<Decl *const> found, SmallVector<Decl *> &out, bool keeps_using = false);
  // Adds the functions and templates of functions in `found` to `out`, each once.
  void addOverloads(std::span<Decl *const> found, SmallVector<Decl *> &out, bool keeps_using = false);
  // What enable_if says about a call or, without `is_call`, about the address, for which it has to hold for all
  // arguments.
  bool isEnabled(const Cx &cx, Function &f, std::span<const NodeId> args, bool is_call = true);
  // Whether the arguments fit; `object` is None for functions that are no members.
  static NodeId writtenObject(const Cx &cx, NodeId object);
  bool makeCandidate(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, Candidate &c,
                     bool may_be_open = false);
  // Of the arguments to the parameters of the type of a function. False if there is none.
  bool addConversions(const Cx &cx, std::span<const QualType> params, std::span<const NodeId> args, Candidate &c,
                      bool may_be_open = false);
  // [over.call.object]: the functions that an object converts to. False if it converts to none.
  bool addSurrogates(const Cx &cx, NodeId object, std::span<const NodeId> args, SmallVector<Candidate> &candidates);
  bool isPerfect(const Cx &cx, const Candidate &c, std::span<const NodeId> args);
  // `explicit_args`: its data is not null if there is a list, also an empty one. `is_address`: for (&C::f)(args), where
  // the first argument is the object of a function that is not static.
  void addCandidates(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                     std::span<const TemplateArg> explicit_args, bool with_explicit, SmallVector<Candidate> &candidates,
                     bool is_address = false, bool is_copy_list = false);
  // The context for the conversion of `args`: whether `f` copies the only one in a direct initialization. `changed`:
  // where it is if it is not `cx`.
  static const Cx &argumentsOf(const Cx &cx, const Function &f, std::span<const NodeId> args, bool is_direct,
                               std::optional<Cx> &changed);
  std::string describeArguments(const Cx &cx, std::span<const NodeId> args);
  // Record why a function cannot be called, see Unit::reject().
  void rejectConversion(const Cx &cx, NodeId arg, QualType to, size_t i);
  void rejectMatch(const Cx &cx, NodeId arg, size_t i);
  void rejectCount(const Function &f, size_t num_args);
  std::string explain(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                      std::span<const TemplateArg> explicit_args, bool with_explicit, bool is_address,
                      bool is_ambiguous);
  std::string explainTie(const Cx &cx, std::span<const Candidate> candidates, std::string_view op = {},
                         SourceLoc loc = {});
  // Null after an error. `constructed`: the class if these are constructors.
  Function *resolve(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                    std::span<const TemplateArg> explicit_args, bool with_explicit, std::string_view name,
                    SourceLoc loc, QualType constructed = {}, bool is_address = false);

  // The operands of "?:" become what the best builtin candidate takes. False if there is none.
  bool convertConditional(const Cx &cx, NodeId &a, NodeId &b, SourceLoc loc);
  bool convertOperands(const Cx &cx, Tok op, std::span<NodeId> args, const Candidate &c, SourceLoc loc);
  // The types that a builtin operator can get from an operand. Whether it can also become others: with a
  // template, or as the name of functions.
  bool operandTypes(const Cx &cx, NodeId e, bool with_explicit_bool, std::vector<QualType> &out);
  // Whether a function is better than all builtin operators.
  bool beatsBuiltin(const Cx &cx, std::span<const NodeId> args, const Candidate &c);
  void addBuiltinCandidates(const Cx &cx, Tok op, std::span<const NodeId> args, SmallVector<Candidate> &candidates);
  static bool isAssignment(Tok op);
  // The operands of the call that an assignment is.
  void evaluateFromRight(const Cx &cx, NodeId e);
  void countAsMembers(const Cx &cx, std::span<Candidate> candidates, NodeId object, const Record *derived);
  bool checkSubobject(const Cx &cx, const Record &c, const Record *owner, std::span<Decl *const> found,
                      const std::string &name, SourceLoc loc);
  const Record *collectOperators(const Cx &cx, Tok op, NodeId object, std::span<const NodeId> args, bool is_member_only,
                                 SmallVector<Decl *> &members, SmallVector<Decl *> &others);
  // None if the operator is a builtin one, after converting the operands to its types.
  // `may_rewrite`: not where a comparison was already rewritten. `uses_other`: set if another operator is called,
  // as <=> for <.
  NodeId overloadedOperator(const Cx &cx, Tok op, std::span<NodeId> args, SourceLoc loc, bool is_postfix = false,
                            bool may_rewrite = true, bool *uses_other = nullptr);
  // [over.match.oper]/4: whether an operator != corresponds to `equal`, which then is not reversed: in the class of
  // `object`, the right operand, if `equal` is a member, else in its namespace.
  bool hasMatchingNotEqual(const Cx &cx, Decl *equal, NodeId object);

private:
  // The address of the object that `convert` makes of what the pointer points to; null stays null.
  template <class F> NodeId adjustPointer(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc, F convert);
  // What the namespaces around the expression have.
  void findOperators(const Cx &cx, const Identifier *name, SmallVector<Decl *> &out);
};

// Initialization.cpp: initialization, conversion of values, auto
struct Initialization : Part {
  using Part::Part;
  // Node::extra of a Designator: it has the name of a member, the elements [b, c] of an array, or the member in decl.
  enum DesignatorKind : uint16_t { OfName, OfElements, OfField };
  // Node::extra of a BracedList: 1 for .x{1}, which can call explicit constructors, unlike .x = {1}.
  enum ListKind : uint16_t { CopyList, DirectList };
  // The entries for an aggregate and what they are for.
  struct AggregateState {
    QualType type;
    std::vector<Init> entries = {};
    uint64_t num_elements = 0;
    // Set by who makes it: where elements without an initializer are initialized, the closing brace if there is one.
    SourceLoc end = 0;
    // Opaque for its address, if a default initializer uses it.
    NodeId object = NodeId::None;
    bool uses_object = false;
    // Or its elements are in parentheses: no braces of parts can be left out.
    bool is_braced = true;
    bool checks_narrowing = true;
    // What comes next is an element of an array.
    bool is_in_array = false;
    // Of a variable that is not in a frame: it can give a flexible array its length.
    bool is_static_variable = false;
  };

  // A list in braces from its elements.
  NodeId bracedList(const Cx &cx, std::span<const NodeId> items, SourceLoc loc, SourceLoc end = 0);
  // .name = value, in such a list; and [first ... last] = value.
  NodeId designator(const Cx &cx, Identifier *name, NodeId value, SourceLoc loc);
  NodeId designator(const Cx &cx, uint32_t first, uint32_t last, NodeId value, SourceLoc loc);
  SmallVector<NodeId> listOf(const Cx &cx, NodeId list);
  // T of a std::initializer_list<T>, or null.
  QualType initializerListElement(QualType t);
  // A std::initializer_list whose element depends on parameters.
  bool isDependentInitializerList(QualType t);
  // Whether it is an initializer-list constructor or a guide like one: other parameters have default arguments. A pack
  // has none.
  bool takesInitializerList(const Function &f);

  // A variable of the function without a declaration, or with the declaration that the caller adds.
  Var *createLocal(const Cx &cx, QualType type, Identifier *name, SourceLoc loc);
  bool needsDestructor(QualType t);
  // An object that has the value.
  NodeId materialize(const Cx &cx, NodeId value, SourceLoc loc);
  // The object that a class value or a glvalue is.
  NodeId objectOf(const Cx &cx, NodeId e, SourceLoc loc);
  // Of a compound literal: an array outside of functions stays if its value is constant.
  NodeId literalObject(const Cx &cx, QualType type, NodeId e, SourceLoc loc);
  // Ends the full-expression: its temporaries are destroyed.
  NodeId fullExpression(const Cx &cx, NodeId e);
  NodeId toXValue(const Cx &cx, NodeId e, SourceLoc loc);
  // `value`: a reference as an object. The result is what it refers to.
  NodeId referTo(const Cx &cx, NodeId value, SourceLoc loc);
  NodeId addressOfObject(const Cx &cx, NodeId e, SourceLoc loc);
  // Also an element of a vector, which has no address either.
  bool isBitField(const Cx &cx, NodeId e);
  // The temporaries that a reference or an initializer list refers to live as long as cx.initialized_variable.
  void extendTemporaries(const Cx &cx, NodeId e, bool is_static);
  // Whether the value of a reference is the address of a temporary or a part of one.
  bool refersToTemporary(const Cx &cx, NodeId e);

  NodeId constantMemberPointer(const Cx &cx, QualType type, SourceLoc loc);
  // `e`: the null pointer that becomes one of `type`.
  NodeId nullMemberPointer(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // `to`: a scalar type that the standard conversions reach.
  NodeId applyStandard(const Cx &cx, NodeId e, QualType to, SourceLoc loc);
  // The function of the class of `e` whose result is a value of the class: the object itself, without a copy.
  Conversion conversionToValue(const Cx &cx, NodeId e, QualType type);
  // Calls the constructor or conversion function that the conversion found.
  NodeId convertByFunction(const Cx &cx, NodeId e, const Conversion &c, QualType type, SourceLoc loc);
  std::string conversionProblem(const Cx &cx, const char *what, QualType type, NodeId e);
  NodeId noConversion(const Cx &cx, NodeId e, QualType type, const char *what, SourceLoc loc);
  // The value of an object that is initialized with "= e", or a parameter or result.
  NodeId convertCopy(const Cx &cx, QualType type, NodeId e, const char *what, SourceLoc loc);
  void placeConversion(const Cx &cx, SourceLoc loc, NodeId e);
  // A new object of the class from one of it or of a derived class.
  NodeId copyClass(const Cx &cx, QualType type, NodeId e, SourceLoc loc, bool with_explicit = false);
  bool checkDroppedCopy(const Cx &cx, const Record &r, bool is_const, SourceLoc loc);
  NodeId failToBind(const Cx &cx, QualType type, NodeId e, SourceLoc loc);
  // `type`: a reference. Returns its value, which is an address with that type.
  NodeId bindReference(const Cx &cx, QualType type, NodeId e, SourceLoc loc, bool with_explicit = false);
  // As a condition: explicit conversions to bool count.
  NodeId contextualBool(const Cx &cx, NodeId e);

  // Converts the arguments to the types of the parameters and adds those that are not written. False after an error.
  bool convertArguments(const Cx &cx, Function &f, std::span<const NodeId> args, SmallVector<NodeId> &out,
                        SourceLoc loc);
  // The function's own object is a temporary of the call.
  void noteTemporary(const Cx &cx, QualType type, SourceLoc loc);
  NodeId passedArgument(const Cx &cx, QualType type, NodeId e);
  NodeId variadicArgument(const Cx &cx, NodeId e);
  // Errors are at `loc`. `call_loc`: where the call and its default arguments are, which is the initializer in X x = 5;
  // 0 if that is `loc`.
  NodeId constructWith(const Cx &cx, Function &f, QualType type, std::span<const NodeId> args, SourceLoc loc,
                       bool is_base = false, SourceLoc call_loc = {});
  void constructorsOf(const Record &r, SmallVector<Decl *> &out);
  NodeId constructFrom(const Cx &cx, QualType type, std::span<const NodeId> args, bool with_explicit, SourceLoc loc,
                       bool is_base = false);
  // The constructor for a list in braces, or null. `takes_list`: it gets the whole list as its first argument.
  Function *listConstructor(const Cx &cx, Record &r, NodeId list, bool with_explicit, bool &is_ambiguous,
                            bool *takes_list = nullptr, InitKind kind = InitKind::Copy);

  // Whether default initialization gives an object of a const type a value.
  bool hasDefaultValue(const Cx &cx, QualType type);
  // Without an initializer: None if nothing happens.
  NodeId initializeDefault(const Cx &cx, QualType type, SourceLoc loc);
  NodeId zeroValue(const Cx &cx, QualType type, SourceLoc loc);
  // Whether an object with the value 0 does not consist of bytes that are 0.
  bool hasMemberPointer(QualType type);
  // Whether the space of the union member `f` must be set to 0 first, because the zero value of the union has a null
  // pointer to a member, which is -1.
  static bool needsClearing(const Record &r, const Field &f);
  // Returns an InitList with ZeroFirst that sets the space of the union member `f` to 0. The entries for the subobjects
  // of `f` follow it.
  NodeId clearedMember(const Cx &cx, const Field &f, SourceLoc loc);
  NodeId zeroWithMemberPointers(const Cx &cx, QualType type, SourceLoc loc);
  NodeId initList(const Cx &cx, QualType type, std::span<const Init> entries, SourceLoc loc,
                  NodeId object = NodeId::None);
  // With empty parentheses or braces.
  NodeId initializeValue(const Cx &cx, QualType type, SourceLoc loc);

  // `e`: an expression or a list, after "=" or as the only list of a direct initialization. An array without a size
  // gets it. None: nothing has to be done.
  NodeId initialize(const Cx &cx, QualType &type, NodeId e, InitKind kind, SourceLoc loc);
  NodeId initializeArray(const Cx &cx, QualType &type, NodeId e, SourceLoc loc, bool is_braced = true);
  // The string with elements of the type that the array has.
  NodeId retypeString(const Cx &cx, NodeId e, QualType element);
  // An array from a string literal; one without a size gets it.
  NodeId stringInitializer(const Cx &cx, QualType &type, NodeId string);
  // Reports that a string literal with characters of the type `own` cannot initialize an array of `element`.
  NodeId failString(const Cx &cx, QualType element, QualType own, SourceLoc loc);
  void addEntry(const Cx &cx, AggregateState &s, uint64_t offset, const Field *bit_field, NodeId value);
  // One element or member from the next items; it may take several without braces of its own.
  // Whether the item is the value of a whole part of the type, not of its first member.
  bool isWhole(const Cx &cx, QualType type, NodeId item);
  // The first elements of the vector are `items`.
  NodeId vectorOf(const Cx &cx, QualType type, std::span<const NodeId> items, SourceLoc loc);
  // GNU: brings items with designators into the order of the parts. Each part has at most one, of the kind OfElements
  // or OfField, and items of the parts of it are in a list of their own.
  // `is_ranking`: for overload resolution, fails without a message where only an extension allows the designators.
  bool sortDesignators(const Cx &cx, QualType type, std::span<const NodeId> &items, std::vector<NodeId> &sorted,
                       bool is_ranking);
  void aggregatePart(const Cx &cx, AggregateState &s, QualType type, uint64_t offset, const Field *bit_field,
                     std::span<const NodeId> items, size_t &index, SourceLoc loc);
  void aggregateElements(const Cx &cx, AggregateState &s, QualType type, uint64_t offset, std::span<const NodeId> items,
                         size_t &index, bool has_braces, SourceLoc loc);
  // The default initializer may use other members of the object that is made.
  NodeId memberOfAggregate(const Cx &cx, AggregateState &s, const Field &f, SourceLoc loc);
  NodeId failExplicit(const Cx &cx, QualType type, SourceLoc loc);
  // Initializes an element without an initializer of its own: from {} in a braced list, else by value-initialization.
  NodeId initializeRest(const Cx &cx, QualType type, bool is_braced, SourceLoc loc);
  NodeId aggregateList(const Cx &cx, QualType type, std::span<const NodeId> items, SourceLoc loc, SourceLoc end,
                       bool is_braced, bool checks_narrowing, bool is_static_variable = false, bool is_ranking = false);
  // Whether a list may initialize an aggregate, for overload resolution.
  bool canInitializeAggregate(const Cx &cx, QualType type, std::span<const NodeId> items);
  // The object of a std::initializer_list, which refers to an array.
  NodeId makeInitializerList(const Cx &cx, QualType type, QualType element, NodeId list, SourceLoc loc);
  // `is_whole_variable`: the list is that of cx.initialized_variable, if there is one.
  NodeId initializeList(const Cx &cx, QualType type, NodeId list, InitKind kind, SourceLoc loc,
                        bool is_whole_variable = false);
  // Values in lists have to fit. False after an error.
  bool checkNarrowing(const Cx &cx, NodeId e, QualType type, bool with_explicit = false);
  enum class Narrowing { None, Type, Value };
  // Whether a number loses something as the type `type`. `v`: the value of `e` if that decides.
  Narrowing narrowing(const Cx &cx, NodeId e, QualType type, ConstantValue &v);
  // With parentheses: all constructors and conversions count.
  // `is_base`: a base, or the object of a delegating constructor. It always gets a constructor: a function that returns
  // the class makes a whole object, with virtual bases at other places.
  NodeId initializeDirect(const Cx &cx, QualType type, std::span<const NodeId> args, SourceLoc loc,
                          bool is_base = false);

  bool containsAuto(QualType t);
  QualType replaceAuto(QualType t, QualType with);
  // Of a template parameter with a value of the `type`: const int * for const auto * and int *. Null if it does not
  // fit.
  QualType typeOfParameter(QualType pattern, QualType type);
  // The type of a variable or result that is declared with "auto" and gets the value `e`; null after an error.
  // `declared`: as the source has it, for a concept in front of auto.
  QualType deduceAuto(const Cx &cx, QualType type, NodeId e, SourceLoc loc, const TypeTree *declared = nullptr);
  Function *onlyFunctionFor(const Cx &cx, QualType type, NodeId e);
  // Whether what auto stands for satisfies the concept in front of it.
  bool checkDeduced(const Cx &cx, const TypeTree *declared, QualType with);
  // Whether the type satisfies a concept with its other arguments: C or C<args>.
  bool checkTypeConstraint(const Cx &cx, const NameTree &constraint, QualType type);
  // The name of a template without arguments, where a type is.
  static bool isDeducedClass(QualType type) {
    if (type->kind != TypeKind::TemplateId || !type->args.empty())
      return false;
    const auto kind = as<Template>(type->decl)->template_kind;
    return kind == Template::Class || kind == Template::Alias;
  }
  // The declarators of one declaration have to agree about auto.
  bool checkSameAuto(const Cx &cx, DeducedAuto &first, QualType declared, const VariableTree &t, QualType type);
  // Replaces auto, or the name of a template without arguments, by what the initializer says. `is_list`: args is one
  // BracedList. False after an error. `declared`: as for deduceAuto.
  bool deduceInitialized(const Cx &cx, QualType &type, std::span<const NodeId> args, bool is_list, InitKind kind,
                         SourceLoc loc, const TypeTree *declared = nullptr);
  // decltype(e), where names mean what they are declared as; null after an error.
  QualType decltypeOf(const Cx &cx, NodeId e);
};
} // namespace lamvil::front
