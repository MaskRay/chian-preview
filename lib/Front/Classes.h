//===- Classes.h - Complete classes, special members, emission --*- C++ -*-===//
// Included by Unit.h.
#pragma once

namespace lamvil::front {
// The initializers of a constructor.
struct MemberInits {
  struct Given {
    // A Record that is a base, a Field, or the class itself.
    const Decl *target;
    const MemberInitTree *tree;
    SourceLoc loc;
    // The base is one of a pack.
    int32_t pack_index;
  };
  std::vector<Given> given;
  // Then nobody knows what else has one. is_open: only an instance of the constructor, a template, says what has none.
  bool has_error = false, is_open = false;
  const Given *find(const Decl *target) const {
    for (const Given &g : given)
      if (g.target == target)
        return &g;
    return nullptr;
  }
};

// Classes.cpp: what a class is when all its members are known.
// SpecialMembers.cpp: implicit functions, and what constructors and destructors do besides their body.
struct Classes : Part {
  using Part::Part;

  // Makes the class complete. Known before: bases, with complete classes; Record::friends; `fields`: each a FieldDecl
  // with its type; `functions`: the member functions that are no templates and not static, typed, in the order of the
  // source, also the destructors. Function::is_exception_known says there that it has throw(X), or a noexcept(value)
  // that was found to be false. Sets has_field_initializer, has_flexible_array and destructor, too. What the source
  // does not have goes to Class::implicit; an == that a friend <=> brings with it has no parent there.
  bool finish(const Cx &cx, Class &c, std::span<Field *const> fields, std::span<Fn *const> functions,
              const Attributes &attrs);
  // A class without a definition in the source: of a lambda, whose operator is typed, or a builtin one. The conversion
  // of a lambda to a pointer is in Class::implicit.
  // The same in C, where `fields` have complete types.
  bool finishC(const Cx &cx, Class &c, std::span<Field *const> fields, const Attributes &attrs);
  bool completeOwnRecord(const Cx &cx, Class &c, std::span<Field *const> fields, SourceLoc loc);

  // Properties
  // [class.bit]: such a field is not a member.
  static bool isUnnamedBitField(const Field &f) { return f.is_bit_field && !f.name; }
  static bool isTopConst(QualType t);
  // The declaration of the field has an initializer.
  static bool hasInitializer(const Field &f);
  // The same, or a member of the struct without a name that it is.
  static bool hasValueInside(const Field &f) {
    return hasInitializer(f) || (f.is_anonymous && f.type->record->has_field_initializer);
  }
  // It has a requires clause of its own.
  static bool isConstrained(const Function &f);
  // It has a noexcept(value) that nobody has asked for.
  static bool hasOpenNoexcept(const Function &f);
  // It is another one for each instance of something around it.
  static bool isInTemplate(const Record &r);
  static bool isInTemplate(const Function &f);
  // The primary template with the arguments of a specialization, for its guides: the class itself lacks the members.
  static bool isSpecialized(const Record &r) { return r.type->isRecord() && r.type->record != &r; }
  static bool isInternalScope(const DeclScope *s);
  // `what`: "field" and the like, or null for a value.
  bool checkConcrete(const Cx &cx, QualType type, SourceLoc loc, const char *what = nullptr);
  // Declares Class::waiting_members, for lookup.
  void declareWaiting(Class &c);
  // Whether the copy constructors or assignment operators of `r`, as `kind` says, take no const source, so that an
  // implicit copy of a class with `r` takes none either. Deleted ones and those for rvalue objects count:
  // [class.copy.ctor]/7 asks what is declared.
  bool copiesNonConstOnly(const Record &r, SpecialMember kind);
  const Function *selectSpecial(const Cx &cx, const Record &r, SpecialMember kind, bool is_const,
                                bool on_const = false);
  bool takesVolatile(const Record &r, bool is_assignment);
  bool isAccessibleFrom(const Function &f, const Record &r, const Field *field);
  Overrider overriderOf(const Record &r, const Function &f);
  const Function *overriderIn(const Record &r, const Function &f);
  bool hasPureFunction(const Record &r);

  // Functions
  static SpecialMember specialMember(const Function &f);
  // What a special member copies or moves from.
  static size_t sourceIndex(const Function &f) { return f.hasExplicitObject(); }
  static QualType sourceType(const Function &f) { return f.type->params[sourceIndex(f)]; }
  static void setResultType(Unit &u, Function &f, QualType result);
  void setResultType(Function &f, QualType result) { setResultType(u, f, result); }
  // The type of *this; "restrict" belongs to the pointer.
  static QualType objectOf(const Function &f) {
    return f.parent->type.with(f.type->method_quals & ~unsigned(QualType::Restrict));
  }
  // Unless it is there or the function has none.
  void createThis(Function &f);
  // The parameter of an implicit member.
  void createOther(Function &f);
  // Sets is_virtual if it overrides something.
  bool findOverridden(const Cx &cx, Function &f);
  bool refuseSpecifier(const Cx &cx, const Fn &f, std::string_view word);
  bool throwsMore(const Fn &f);
  // Why a defaulted function is deleted: the first reason, and where it is. `by`: the deleted function of a part of the
  // object, or null.
  struct Deletion {
    SourceLoc loc = {};
    std::string reason = {};
    const Function *by = nullptr;
  };
  // With `why`, which gets the reason, `f` does not change.
  void finishDefaulted(const Cx &cx, Function &f, Deletion *why = nullptr);
  // The notes that say where a function is deleted, and why if it is defaulted. Empty if errors are not printed.
  std::string explainDeleted(const Cx &cx, const Function &deleted);
  // "= default" outside of the class.
  void finishDefaultedLater(const Cx &cx, Function &f, SourceLoc loc);
  // Whether the parts have what a defaulted comparison needs; it is deleted otherwise. Makes the body.
  bool comparesMembers(Function &f, const Cx *use = nullptr);
  bool isDefaultedComparison(const Function &f);
  static std::string kindOfComparison(const Function &f);
  void checkDefaultedComparison(const Cx &cx, const Function &f, SourceLoc loc);
  // Of a defaulted or implicit function or an inherited constructor, without a noexcept(value); sets the type. For
  // Declarations::isNoexcept.
  bool isImplicitNoexcept(Fn &f);
  // Whether the destructors of the bases and fields throw nothing.
  bool destroysNoexcept(const Record &r);
  // Returns whether the node itself can end with an exception, without its operands and the destructors of temporaries.
  bool canThrow(const Body &b, const Node &n);
  // Returns whether one of the evaluated nodes from `start` on, or the destructor of a temporary or an argument that
  // one of them creates, can end with an exception.
  bool canAnyThrow(const Body &b, uint32_t start = 0);
  // using Base::Base; makes a constructor for each one of the base: those that are no templates are in Class::implicit.
  bool inheritConstructors(const Cx &cx, Class &c, Class &base, SourceLoc loc);
  Fn *inheritConstructor(Class &c, Function &g, SourceLoc loc);
  // The constructor that a call of an inherited one with arguments for its "..." uses.
  Function &passingOn(const Cx &cx, Function &f, std::span<const NodeId> args);
  Function *inheritedFor(const Function &f, const Record &base, bool is_virtual);
  size_t countInherited(const Function &f, SmallVector<const Record *> &known) const;
  bool checkInherited(const Cx &cx, const Function &f, SourceLoc loc);
  // Another function like `g`, without a body. The tree is still that of `g`, for default arguments and constraints.
  Fn *cloneFunction(const Function &g, SourceLoc loc);

  // Bodies
  // Of a defaulted function, an inherited constructor or a function of a lambda. Errors go to u.loud, or to `errors`.
  bool synthesizeBody(Fn &f, Errors *errors = nullptr, const Cx *use = nullptr);
  NodeId thisPointer(const Cx &cx, SourceLoc loc);
  NodeId thisObject(const Cx &cx, SourceLoc loc);
  // All that a constructor does before its body. `other`: the object that an implicit constructor copies, or None.
  bool initializeMembers(const Cx &cx, Fn &f, std::span<const MemberInitTree> inits, SmallVector<NodeId> &out,
                         NodeId other = NodeId::None, bool is_move = false);
  // All that a destructor does; the parts are destroyed after the body.
  bool destroyMembers(const Cx &cx, Fn &f, SmallVector<NodeId> &out);
  bool assignMembers(const Cx &cx, Fn &f, SmallVector<NodeId> &out);
  bool compareMembers(const Cx &cx, Fn &f, SmallVector<NodeId> &out);
  NodeId copyOfPart(const Cx &cx, QualType type, NodeId other, bool is_move, SourceLoc loc, bool with_explicit = true);
  NodeId initializeStatement(const Cx &cx, NodeId object, NodeId value, unsigned flags, SourceLoc loc);
  void markBaseVariant(const Cx &cx, NodeId value);
  NodeId destroyLater(const Cx &cx, NodeId object, unsigned flags, SourceLoc loc);
  // False after an error.
  bool useDestructor(const Cx &cx, const Record &r, SourceLoc loc, std::string_view what = "temporary of type");
  bool isDestructorEmpty(const Record &r, bool is_field) const;
  NodeId forwardParameter(const Cx &cx, Variable &p, SourceLoc loc);
  NodeId forwardToInherited(const Cx &cx, Function &f, Function &g, SourceLoc loc);
  // The type of the result if no return statement said it, and the variable that is built in its place.
  void finishFunction(const Cx &cx, Function &f);
  // Behind a statement or an initializer with an error: whether to look at the next one.
  static bool goOn(const Cx &cx);
  NodeId statement(const Cx &cx, NodeKind kind, SourceLoc loc, NodeId a = NodeId::None, NodeId b = NodeId::None,
                   NodeId c = NodeId::None, NodeId d = NodeId::None);
  NodeId block(const Cx &cx, std::span<const NodeId> statements, uint32_t scope, SourceLoc loc, SourceLoc end_loc = 0);

private:
  // `kinds`: the members that are implicit and not deleted by others. Also says which are trivial.
  void findPlainMembers(Class &c, uint8_t kinds) const;
  bool declareImplicitMembers(const Cx &cx, Class &c, SmallVector<Function *> &functions);
  Fn *declareImplicit(const Cx &cx, Class &c, SpecialMember kind, bool is_const);
  Fn &createLambdaConversion(Class &c, Function &op);
  SmallVector<Function *> declareImplicitEqual(Class &c);
  bool checkFinalOverriders(const Cx &cx, const Record &r);
  // In the order in which they were completed: how far a result is adjusted decides the number of its function.
  OwnedVec<Class *> numbered_later;
  bool isNumberedLater(const Record &r) const { return std::ranges::find(numbered_later, &r) != numbered_later.end(); }
  void numberAgain();
  bool findTargets(const Cx &cx, Record &r, std::span<const MemberInitTree> trees, MemberInits &inits);
  NodeId memberValue(const Cx &cx, QualType type, const MemberInits::Given &given, bool is_base = false);
  bool initializeFields(const Cx &cx, const Record &r, NodeId object, const MemberInits &inits, NodeId other,
                        bool is_move, SmallVector<NodeId> &out, SourceLoc loc);
  bool isAddressOfTemporary(const Cx &cx, NodeId e);
};

// Emit.cpp: what the client gets, and when
struct Emission : Part {
  using Part::Part;

  // Whether the file has the definition of a variable, or an instance can be made.
  bool hasDefinition(const Var &v);
  // Whether code must run for a static variable: its initialization, or what registers its destructor.
  bool needsInitializer(const Variable &v);
  // Sets `v.has_constant_destruction`. `v.has_dynamic_init` must be set before.
  void noteDestruction(Variable &v);
  // The variable has its value. `out`: the statements of the block that it is in, or null.
  void defineStatic(const Cx &cx, Variable &v, SourceLoc loc, SmallVector<NodeId> *out);
  // To be called when the linkage is known. With the keyword of C++, every use may be the one that has to initialize
  // the variable.
  void setThread(Variable &v, const Specifiers &spec);
  // Whether the initializer is a constant if the variable is __thread.
  bool checkThread(const Cx &cx, Variable &v, const Specifiers &spec);
  // The number of a static variable, class or lambda among those of the function that have the name.
  uint32_t nextLocalNumber(const Function *f, const Identifier *name);
  // Whether an attribute asks for the function, so that it needs no use.
  static bool isRoot(const Function &f) { return f.attrs.used || f.attrs.is_constructor || f.attrs.is_destructor; }
  bool isEmittedAtOnce(const Function &f) const;
  // C: another file has the definition that programs use.
  bool isInlineOnly(const Function &f) const;
  // Of a function that was emitted, or is never.
  void freeBody(Function &f);
  // A constant expression is not emitted, but the variables that it names are initialized.
  void noteConstantExpression(const Body &b, NodeId e);
  // Whether a variable of a template was named that findDynamicInitializers() has yet to look at.
  bool hasNewNames() const { return num_initialized_names != named_variables.size(); }
  // Set while unused functions are checked, whose names of variables of templates are then collected here.
  bool is_checking_unused = false;
  std::vector<const Var *> named_by_unused;
  // `v` is initialized if it is of a template, even if nothing reads it: "(void)is_registered;".
  void noteName(Var &v);

private:
  friend class Unit;
  void findDynamicInitializers(size_t &num_done);
  // The variables of templates that expressions name, in the order of first naming: that of their initializers.
  std::vector<Var *> named_variables;
  // Those at the start of it have been looked at.
  size_t num_initialized_names = 0;
  bool emitInitializers();
  void defineInitializer(const Cx &cx, const SmallVector<NodeId> &statements, uint32_t priority);
  void defineThreadInitializer(const Cx &cx, const SmallVector<NodeId> &variables, bool has_guard = true);
};
} // namespace lamvil::front
