//===- Operators.h - Names, calls, operators, casts and traits --*- C++ -*-===//
// Included by Unit.h.
#pragma once

namespace lamvil::front {
// new. The parts are checked in this order: placement, type, count, init.
struct Allocated {
  bool is_global = false;
  std::span<const NodeId> placement = {};
  // An array can be here instead of in is_array and count.
  QualType type;
  bool is_array = false;
  // The first bound as it is written; None for [].
  NodeId count = NodeId::None;
  // init: those in parentheses, or one BracedList if is_list.
  bool has_init = false, is_list = false;
  std::span<const NodeId> init = {};
};

// Operators.cpp, Calls.cpp, Casts.cpp. Operands are nodes of Expressions::check: names of functions are an OverloadSet
// and lists a BracedList. A function with an operand that is Bad returns Bad.
struct Operators : Part {
  using Part::Part;

  // Operators.cpp: variables and captures
  // The body is that of a lambda's operator.
  static bool isInLambda(const Cx &cx);
  std::span<const Capture> currentCaptures(const Cx &cx);
  // The member of the lambda's object that has the capture.
  NodeId captureObject(const Cx &cx, const Capture &c, SourceLoc loc);
  // The type of a variable of another function as the code in `context` sees it.
  QualType typeInContext(const Variable &v, const Cx &context);
  // The type of the member if a lambda in `context` copies `v`. The operator() of a lambda around it that has a copy
  // makes that one const for references to it, but not for copies.
  QualType typeToCopy(const Variable &v, const Cx &context);
  // P2036: the type of the captured variable in the declaration of a lambda, or null.
  QualType typeInSignature(const Variable &v, const Cx &cx);
  QualType typeOfCopy(const Variable &v, const Function &f);
  // `is_const`: the operator of the lambda cannot change what is captured by copy.
  QualType typeInLambda(const Variable &v, const BodyState::Lambda &l, bool is_const);
  // `v`: null for this. `type`: that of the member. Null after an error; the next call may move the result.
  Capture *addCapture(const Cx &cx, const Variable *v, QualType type, SourceLoc loc);
  NodeId captureVariable(const Cx &cx, const Variable &v, SourceLoc loc);
  // The node, a constant of an enclosing function, becomes the member of the lambda that captures it.
  bool captureConstant(const Cx &cx, NodeId e);
  // At the end of a full expression: constants whose value was not read are used as objects. False after an error.
  bool captureConstants(const Cx &cx);
  // The value that `load` reads if that is a part of a constant of an enclosing function. For Nodes::rvalue, if
  // BodyState::named_constants has something.
  NodeId readConstant(const Cx &cx, NodeId load);
  // Null: there is none.
  // `is_captured`: for a copy, which is not const like that of a lambda around it.
  QualType thisTypeIn(const Cx &c, bool is_captured = false);
  // this in the body of a lambda. Everywhere: Classes::thisPointer.
  NodeId captureThis(const Cx &cx, SourceLoc loc);
  NodeId nameBinding(const Cx &cx, const Variable &v, SourceLoc loc);
  // The expression that a name stands for, in the body of `cx`.
  NodeId cloneAlias(const Cx &cx, const Body &from, NodeId id, SourceLoc loc);
  // The object that a variable is or refers to. One whose function is not cx.function() is captured.
  NodeId nameVariable(const Cx &cx, const Variable &v, SourceLoc loc);

  // Access
  // `object`: the class of the object whose protected member is used. A class derived from the owner needs one of its
  // own.
  bool mayAccess(const Cx &cx, const Record &owner, Access access, const Record *object = nullptr);
  // Whether a using-declaration in the class is not public, so that it can take access to a member of a base away.
  static bool hasHiddenUsing(const Class &c);
  bool mayUseMember(const Cx &cx, const Record &r, const Decl &d, const Record &owner, const Record *object,
                    std::optional<Access> &access);
  bool mayUseAsDerived(const Cx &cx, const Record &object, const Record &owner);
  // Whether an implicit conversion to the base is allowed; casts of C do not ask.
  bool mayUseBase(const Cx &cx, const Record &derived, const Record &base);
  bool checkBaseAccess(const Cx &cx, const Record &derived, const Record &base, SourceLoc loc);
  // `naming`: the class that the member was looked up in, if that is known.
  // `is_injected`: `d` is a class, and its name is found as a member of itself.
  // `object`: the class of the object if the member has one.
  bool checkAccess(const Cx &cx, const Decl &d, SourceLoc loc, const Record *naming = nullptr,
                   const Record *object = nullptr, bool is_injected = false);
  // Of the member of a base without a qualifier.
  bool checkMemberAccess(const Cx &cx, const Decl &d, SourceLoc loc);
  // What has the attribute unavailable, with its message. Each use is an error, but not by others that have it.
  std::unordered_map<const Decl *, std::string_view> unavailable;
  void noteUnavailable(const Decl &d, const Attributes &a);
  void checkAvailable(const Cx &cx, const Decl &d, SourceLoc loc) {
    if (!unavailable.empty())
      findUnavailable(cx, d, loc);
  }
  void findUnavailable(const Cx &cx, const Decl &d, SourceLoc loc);
  // Of a type, or a template of types, that a declaration or expression names. `naming`: the class before "::"; null:
  // the one around the code that has it as a member.
  bool checkNamedType(const Cx &cx, const Decl &d, SourceLoc loc, const Record *naming = nullptr,
                      bool is_injected = false);
  // As messages have it.
  std::string nameOf(const Decl &d);
  static std::string nameOf(SpecialMember kind);

  // Names
  // A member as an object, or what it refers to.
  NodeId memberOf(const Cx &cx, NodeId object, const Field &f, SourceLoc loc);
  NodeId accessField(const Cx &cx, NodeId object, const Field &f, SourceLoc loc);
  NodeId evaluateObject(const Cx &cx, NodeId object, NodeId value, SourceLoc loc);
  NodeId overloadSet(const Cx &cx, const Overloads &o, NodeId object, unsigned flags, SourceLoc loc);
  NodeId memberConstant(const Cx &cx, const Decl &d, SourceLoc loc);
  // What found declarations mean as an expression. `object`: what the member belongs to, or None. The name
  // itself is the operand of & if cx.is_address_operand, which Expressions clears for everything else.
  NodeId nameDecl(const Cx &cx, const Overloads &o, NodeId object, bool is_qualified, SourceLoc loc);
  // An expression that is a name: ExprKind::Name.
  NodeId name(const Cx &cx, const NameTree &n, SourceLoc loc);
  // e.name and e->name. For a destructor this is the call, and Expressions leaves out the Call around it.
  NodeId memberCXX(const Cx &cx, NodeId e, bool is_arrow, const NameTree &n, SourceLoc loc);

  // Calls.cpp: functions as values
  NodeId failDeleted(const Cx &cx, const Function &f, SourceLoc loc);
  // failDeleted() without the notes.
  NodeId reportDeleted(const Cx &cx, const Function &f, SourceLoc loc);
  // Something refers to the function: it is not deleted, its result is known, and code here may use it.
  bool noteUse(const Cx &cx, Function &f, SourceLoc loc, const Record *naming = nullptr,
               const Record *object = nullptr);
  // If nothing emits it, its body still has to be checked.
  void noteBody(const Cx &cx, Function &f);
  // A pointer to the function, or to the member. `flags`: OverloadFlags.
  NodeId addressOfFunction(const Cx &cx, Function &f, unsigned flags, SourceLoc loc, const Record *naming = nullptr);
  // `set`: the OverloadSet of which `f` was chosen. Its object is evaluated, as in take(make().f) with a static f.
  NodeId addressOfFunction(const Cx &cx, Function &f, NodeId set, SourceLoc loc);
  NodeId functionValue(const Cx &cx, Function &f, NodeId set, SourceLoc loc);
  // The function that an overloaded name must stand for, as nothing says which one is meant. Others stay.
  NodeId resolveName(const Cx &cx, NodeId e);

  // `callee`: a pointer to a function or a node for one of the virtual table. The arguments have their types already.
  NodeId finishCall(const Cx &cx, NodeId callee, QualType type, std::span<const NodeId> args, SourceLoc loc);
  // Whether a call has to be a constant here.
  bool isEscalating(const Fn &f) const;
  bool isImmediateCall(const Cx &cx, Function &f);
  // `object`: None if the function has none. `args`: as written. `naming`: the class of the name without an object.
  NodeId buildCall(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc,
                   bool is_qualified = false, const Record *naming = nullptr);
  // Of one that was found in the class of the object, which it may not need or take as an argument.
  NodeId callMember(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc,
                    bool is_qualified = false, const Record *naming = nullptr);
  // A member that the source does not name. `object`: one of the class, or None for a static function.
  NodeId callNamed(const Cx &cx, QualType type, NodeId object, std::string_view name, std::span<const NodeId> args,
                   SourceLoc loc);
  // A pointer to a function, or an object of a class with operator().
  NodeId callValue(const Cx &cx, NodeId callee, SmallVector<NodeId> &args, SourceLoc loc);
  // Any call.
  NodeId callCXX(const Cx &cx, NodeId callee, SmallVector<NodeId> &args, SourceLoc loc);
  // No node calls a trivial function, but noexcept asks about it.
  void noteDropped(const Cx &cx, const Function &f, SourceLoc loc);
  NodeId destroyNode(const Cx &cx, NodeId object, const Record &whole, bool is_qualified, SourceLoc loc);

  // Calls.cpp: new and delete
  // The function that frees an object: of the class, or a global one. Sets the flags of what it gets. Null after an
  // error, or if !may_destroy and there is only one that destroys.
  // `is_frame`: the memory is that of a coroutine whose promise has the type; its size is known.
  Function *findDelete(const Cx &cx, QualType type, bool is_array, bool is_global, unsigned &flags, SourceLoc loc,
                       bool may_destroy = true, bool is_frame = false);
  // Functions that allocate or free: those of the class if there are any, and `type` is given, otherwise global ones.
  // Returns whether they are of the class.
  bool findAllocation(const Cx &cx, QualType type, const Identifier *name, SmallVector<Decl *> &found, SourceLoc loc);
  // The same for what a new-expression calls if a constructor throws: no destroying operator delete, which needs an
  // object.
  bool findFreeing(const Cx &cx, QualType type, const Identifier *name, SmallVector<Decl *> &found, SourceLoc loc);
  // Bytes in front of an array that hold how many objects there are to destroy.
  uint32_t cookieSize(const Cx &cx, QualType type);
  // new T: the type of `a` may have auto or be a class without its arguments.
  NodeId allocate(const Cx &cx, const Allocated &a, SourceLoc loc);
  NodeId deleteObject(const Cx &cx, NodeId e, bool is_array, bool is_global, SourceLoc loc);
  // The value of a class that converts to one integer type.
  NodeId contextualInteger(const Cx &cx, NodeId e, bool is_switch = false);

  // Calls.cpp: exceptions, types at run time, operands that are not evaluated
  // `e`: None to throw again.
  NodeId throwValue(const Cx &cx, NodeId e, SourceLoc loc);
  // The local variable of the function that a name stands for, if it can be moved from when the function ends.
  const Variable *movableVariable(const Cx &cx, NodeId e);
  // `e` as an rvalue if that initializes an object of the type.
  NodeId moveIfPossible(const Cx &cx, QualType type, NodeId e, SourceLoc loc);
  QualType typeInfoType(const Cx &cx, SourceLoc loc);
  // One of the operands is null.
  // `has_lambda`: the operand may have one.
  NodeId typeidOf(const Cx &cx, const TypeTree *type, const ExprTree *operand, bool has_lambda, SourceLoc loc);
  NodeId noexceptOf(const Cx &cx, const ExprTree &operand, SourceLoc loc);
  // The nodes from `start` on are in an operand that is not evaluated.
  void markUnevaluated(const Cx &cx, uint32_t start);
  // Classes that calls return in such an operand, from the node `start` on, could be destroyed. False after an error.
  // `top`: the operand of decltype, for which that does not matter.
  bool checkTemporaries(const Cx &cx, uint32_t start, NodeId top = NodeId::None);
  // The destructor of the value does not throw.
  bool isDestroyedQuietly(const Cx &cx, NodeId e);

  // Operators.cpp
  // The value of &a, !a, -a, *a and the like; & of a name of functions stays an OverloadSet.
  NodeId unaryCXX(const Cx &cx, Tok op, NodeId e, SourceLoc loc);
  // ++ and --.
  NodeId updateCXX(const Cx &cx, Tok op, NodeId e, SourceLoc loc, bool is_postfix);
  // The type that both pointers or pointers to members convert to; null if there is none.
  QualType commonPointer(QualType a, QualType b);
  // Converts two pointers, or pointers to members, to one type. False if there is none.
  bool compositePointer(const Cx &cx, NodeId &a, NodeId &b, SourceLoc loc);
  // An operator of the language on operands that are no classes.
  NodeId builtinBinary(const Cx &cx, NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  // a.*b and a->*b.
  NodeId memberAccess(const Cx &cx, NodeId a, NodeId b, bool is_arrow, SourceLoc loc);
  // All but assignments, the comma and the conditional operator.
  NodeId binaryOperator(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc, bool may_rewrite = true);
  NodeId commaCXX(const Cx &cx, NodeId a, NodeId b, SourceLoc loc);
  NodeId subscriptCXX(const Cx &cx, NodeId a, SmallVector<NodeId> &index, SourceLoc loc);
  NodeId assignCXX(const Cx &cx, NodeId a, NodeId b, SourceLoc loc);
  NodeId compoundAssignCXX(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc);
  // a ?: b, whose result can be an object: a variable has the address of the first operand.
  NodeId conditionalOrObject(const Cx &cx, NodeId a, NodeId b, SourceLoc loc);
  // A variable that `store` sets to the address of `object`, for expressions that name the object several times. Null
  // after an error.
  Var *keepAddress(const Cx &cx, NodeId object, NodeId &store, SourceLoc loc);
  // `is_folded`: constant expressions fold the chosen operand, as in GNU C++ behind __builtin_constant_p.
  NodeId conditionalCXX(const Cx &cx, NodeId c, NodeId a, NodeId b, SourceLoc loc, bool is_folded = false);

  // Operators.cpp: <=> and comparisons with "= default"
  // A class of <compare>; null after an error.
  QualType orderingType(const Cx &cx, std::string_view name, SourceLoc loc);
  // a <=> b of scalars.
  NodeId threeWay(const Cx &cx, NodeId a, NodeId b, SourceLoc loc);
  // The number in a constant of an ordering type.
  bool orderingValue(const Cx &cx, Variable &v, __int128 &value);
  // Whether there is an operator that takes the operands, or a builtin one.
  bool hasOperator(const Cx &cx, Tok op, NodeId a, NodeId b);

  // Casts.cpp
  // Undoes a standard conversion. None if static_cast cannot do it.
  NodeId staticCastBack(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // Another class in a pointer to a member: one that is derived, or the base again.
  NodeId adjustMemberPointer(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // `with_other`: None if it is not allowed, as another cast may be.
  NodeId staticCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc, bool with_other = true);
  // None if it is another cast.
  NodeId constCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc, bool is_c_style = true);
  NodeId reinterpretCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // Adds the qualifiers of `type` to the class prvalue `value` of a cast. Returns Bad if an unevaluated operand cannot
  // destroy it.
  NodeId qualifyValue(const Cx &cx, NodeId value, QualType type);
  // (type)e and type(e).
  NodeId castCXX(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // (int)0 and +0 are no null pointers.
  static NodeId noLiteral(const Cx &cx, NodeId e);
  NodeId dynamicCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc);
  // `op`: StaticCast, ConstCast, ReinterpretCast or DynamicCast.
  NodeId namedCast(const Cx &cx, Tok op, NodeId e, QualType type, SourceLoc loc);
  // T(args), or T{...}: is_list, and args is one BracedList. The type may have auto or be a class without its
  // arguments.
  NodeId construction(const Cx &cx, QualType type, std::span<const NodeId> args, bool is_list, SourceLoc loc);
  bool checkConstructed(const Cx &cx, QualType type, bool is_empty, SourceLoc loc);
};

// The operand of sizeof, decltype, noexcept and the like: its nodes are made with `cx` until the end.
class UnevaluatedOperand {
  Operators &operators;
  const unsigned outer_temporaries;
  // Instead of a shared body, where initializers that are read meanwhile come between the nodes.
  std::optional<Scratch> scratch;

public:
  const Cx cx;
  const uint32_t first_node;
  UnevaluatedOperand(Operators &operators, const Cx &outer);
  UnevaluatedOperand(const UnevaluatedOperand &) = delete;
  ~UnevaluatedOperand() {
    cx.state->num_temporaries = outer_temporaries;
    operators.markUnevaluated(cx, first_node);
  }
};

// Traits.cpp
struct Traits : Part {
  using Part::Part;
  // For the parser: ExprTree::trait of __is_same and the like, or TypeTree::transform of __remove_cv and the like;
  // -1 for another name.
  static int traitNamed(std::string_view name);
  static int transformNamed(std::string_view name);
  // Null after an error.
  QualType transform(const Cx &cx, uint16_t transform, QualType type, SourceLoc loc);
  // As std::decay does it.
  QualType decay(QualType type);
  // `types`: with the elements of expansions. `index`: the second operand of __array_extent, or null.
  NodeId check(const Cx &cx, uint16_t trait, std::span<const QualType> types, const ExprTree *index, SourceLoc loc);

  // An expression with the type, as std::declval gives it.
  NodeId valueOfType(const Cx &cx, QualType type, SourceLoc loc);
  bool isDestructible(QualType type);
  // Whether a == a calls no function of the user.
  bool isEqualityDefaulted(const Cx &cx, QualType type, SourceLoc loc);
  // Whether a class is equal if its parts are, down to the last class.
  bool isEqualityOfParts(const Cx &cx, QualType type, SourceLoc loc);
  // That of C++26: moving an object is copying its bytes and forgetting the old one.
  bool isRelocatable(const Cx &cx, QualType type);
  // Whether the reference binds an object of the type itself, or what a conversion function refers to.
  bool bindsDirectly(const Cx &cx, QualType type, QualType from, bool with_explicit, SourceLoc loc);
  // Whether T(args...) or a conversion works; `is_trivial` and `is_noexcept`: how. `other`: the types of the
  // arguments.
  bool isConstructible(const Cx &cx, QualType type, std::span<const QualType> other, bool is_conversion,
                       bool &is_trivial, bool &is_noexcept, SourceLoc loc);
  bool isAssignable(const Cx &cx, QualType to, QualType from, bool &is_trivial, bool &is_noexcept, SourceLoc loc);
};
} // namespace lamvil::front
