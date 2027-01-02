//===- DebugInfo.cpp - What debuggers see of the source --------------------===//
#include "Lower/DebugInfo.h"
#include "HIR/Evaluate.h"
#include "HIR/VTable.h"

namespace lamvil::hir {
using Entry = DebugEntry;

static Entry::EncodingTy encodingOf(QualType t) {
  if (t->isBool())
    return Entry::Bool;
  if (t->isFloat() || t->kind == TypeKind::BFloat16)
    return Entry::Float;
  if (t->isComplex())
    return t.element()->isFloat() ? Entry::Complex : Entry::ComplexInt;
  if (t->kind == TypeKind::Char8 || t->kind == TypeKind::Char16 || t->kind == TypeKind::Char32)
    return Entry::Character;
  const bool is_char = t->kind == TypeKind::Char || t->kind == TypeKind::SChar || t->kind == TypeKind::UChar;
  if (isSigned(t))
    return is_char ? Entry::SignedChar : Entry::Signed;
  return is_char ? Entry::UnsignedChar : Entry::Unsigned;
}

std::string_view DebugInfo::nameOf(const Decl &d, const Instance *instance) {
  if (!d.name)
    return {};
  return arena.save(std::string(d.name->name) +
                    (instance && instance->from ? print(instance->args, /*has_types=*/true) : ""));
}

uint32_t DebugInfo::namespaceEntry(const NamespaceDecl &n) {
  if (auto it = namespaces.find(&n); it != namespaces.end())
    return it->second;
  const uint32_t parent = scopeOf(n);
  return namespaces[&n] = add({.kind = Entry::Namespace,
                               .flags = uint16_t(n.is_inline ? Entry::IsInline : 0),
                               .parent = parent,
                               .name = nameOf(n)});
}

uint32_t DebugInfo::scopeOf(const Decl &d) {
  const Decl *owner = d.scope ? d.scope->owner : nullptr;
  if (!owner)
    return 0;
  return owner->kind == DeclKind::Namespace ? namespaceEntry(as<NamespaceDecl>(*owner)) : typeEntry(owner->type);
}

uint32_t DebugInfo::scopeOfType(const Decl &d, const Function *f) {
  if (!f || d.scope)
    return scopeOf(d);
  if (auto it = functions.find(f); it != functions.end())
    return it->second.entry;
  local_types.push_back({uint32_t(m.debug_entries.size()), f});
  return 0;
}

uint32_t DebugInfo::derivedType(Entry::KindTy kind, uint32_t type) {
  auto [it, is_new] = derived_types.try_emplace(uint64_t(kind) << 32 | type, 0);
  if (is_new)
    it->second = add({.kind = kind, .type = type});
  return it->second;
}

uint32_t DebugInfo::qualified(uint32_t type, unsigned quals) {
  if (quals & QualType::Restrict)
    type = derivedType(Entry::Restrict, type);
  if (quals & QualType::Volatile)
    type = derivedType(Entry::Volatile, type);
  if (quals & QualType::Const)
    type = derivedType(Entry::Const, type);
  return type;
}

void DebugInfo::setPlace(Entry &e, SourceLoc loc) {
  if (loc)
    std::tie(e.file, e.line) = place_of(loc);
}

uint32_t DebugInfo::typedefEntry(const Decl &alias) {
  if (auto it = typedefs.find(&alias); it != typedefs.end())
    return it->second;
  Entry e{.kind = Entry::Typedef, .parent = scopeOf(alias), .type = typeEntry(alias.type, written.of(alias))};
  e.name = nameOf(alias);
  setPlace(e, alias.loc);
  return typedefs[&alias] = add(e);
}

uint32_t DebugInfo::typeEntry(QualType t, const WrittenType *w) {
  if (w && w->alias)
    return qualified(typedefEntry(*w->alias), t.quals() & ~w->alias->type.quals());
  if (t.quals())
    return qualified(typeEntry(t.unqualified(), w), t.quals());
  if (t->isVoid())
    return 0;
  if (w)
    return describe(t, w);
  t = t.raw()->canonical;
  if (auto it = types.find(t.opaque()); it != types.end())
    return it->second;
  const uint32_t entry = describe(t, nullptr);
  return types[t.opaque()] = entry;
}

// `w` is null or has no alias. Only classes lead back to themselves, and their members come later.
uint32_t DebugInfo::describe(QualType t, const WrittenType *w) {
  Entry e{};
  const WrittenType *const element = w ? w->element : nullptr;
  switch (t->kind) {
  case TypeKind::Pointer:
    return derivedType(Entry::Pointer, typeEntry(t.element(), element));
  case TypeKind::LValueReference:
    return derivedType(Entry::LValueReference, typeEntry(t.element(), element));
  case TypeKind::RValueReference:
    return derivedType(Entry::RValueReference, typeEntry(t.element(), element));
  case TypeKind::Atomic:
    return derivedType(Entry::Atomic, typeEntry(t.element(), element));
  case TypeKind::Array:
  case TypeKind::Vector: {
    e.kind = t->isArray() ? Entry::Array : Entry::Vector;
    // The type of the elements, which may be a typedef of an array.
    QualType part = t;
    uint32_t dimensions = 0;
    do {
      part = part.element(), w = w ? w->element : nullptr;
      ++dimensions;
    } while (t->isArray() && part->isArray() && !(w && w->alias));
    e.type = typeEntry(part, w);
    const uint32_t entry = add(e);
    addRanges(t, dimensions, entry);
    return entry;
  }
  case TypeKind::Function: {
    e.kind = Entry::FunctionType;
    e.flags = t->has_prototype ? Entry::HasPrototype : 0;
    e.type = typeEntry(t.element(), element);
    const uint32_t entry = add(e);
    addParameterTypes(t, w, {}, entry);
    return entry;
  }
  case TypeKind::MemberPointer: {
    const QualType object = t->params[0], member = t.element();
    e.kind = Entry::MemberPointer;
    e.extra = typeEntry(object);
    if (member->isFunction() && !(element && element->alias)) {
      const uint32_t result = typeEntry(member.element(), element ? element->element : nullptr);
      e.type = add({.kind = Entry::FunctionType, .flags = Entry::HasPrototype, .type = result});
      addParameterTypes(member, element, object, e.type);
    } else {
      e.type = typeEntry(member, element);
    }
    return add(e);
  }
  case TypeKind::Record: {
    const Record &r = *t->record;
    e.kind = r.is_union ? Entry::Union : r.is_class_keyword ? Entry::Class : Entry::Struct;
    e.flags = Entry::Declaration;
    e.name = nameOf(r, r.instance);
    e.parent = scopeOfType(r, r.function);
    break;
  }
  case TypeKind::Enum:
    e.kind = Entry::Enum;
    e.flags = Entry::Declaration;
    e.name = nameOf(*t->enumeration);
    e.parent = scopeOfType(*t->enumeration, t->enumeration->function);
    break;
  case TypeKind::NullPtr:
    e.kind = Entry::Unspecified;
    e.name = "decltype(nullptr)";
    return add(e);
  default:
    e.kind = Entry::Base;
    e.name = arena.save(print(t, is_cxx));
    e.value = sizeOf(t);
    e.extra = encodingOf(t);
    return add(e);
  }
  const uint32_t entry = add(e);
  incomplete.push_back({t.raw(), entry});
  return entry;
}

void DebugInfo::addRanges(QualType t, uint32_t dimensions, uint32_t parent) {
  for (; dimensions--; t = t.element()) {
    const bool has_count = !t->is_unbounded && !t->is_variable;
    const uint32_t range = add({.kind = Entry::Range,
                                .flags = uint16_t(has_count ? Entry::HasValue : 0),
                                .parent = parent,
                                .value = t->count});
    if (t->is_variable && t->size_variable)
      variable_ranges.push_back({range, t->size_variable});
  }
}

void DebugInfo::addParameterTypes(QualType function, const WrittenType *w, QualType object, uint32_t parent) {
  if (object) {
    const uint32_t type = typeEntry({object.raw(), function->method_quals & ~unsigned(QualType::Restrict)});
    add({.kind = Entry::Parameter,
         .flags = Entry::Artificial,
         .parent = parent,
         .type = derivedType(Entry::Pointer, type)});
  }
  for (size_t i = 0; i != function->params.size(); ++i) {
    const uint32_t type = typeEntry(function->params[i], w && i < w->params.size() ? w->params[i] : nullptr);
    add({.kind = Entry::Parameter, .parent = parent, .type = type});
  }
  if (function->is_variadic)
    add({.kind = Entry::Ellipsis, .parent = parent});
}

void DebugInfo::addTemplateArguments(const Instance &instance, uint32_t parent) {
  // The member of a class that is explicitly instantiated has none.
  if (!instance.from)
    return;
  const TemplateParams params = instance.from->params;
  auto add_argument = [&](auto &self, const TemplateArg &a, std::string_view name) -> void {
    // LLDB tells instances apart by these entries. It takes the elements of a pack without a DIE around them.
    if (a.kind == TemplateArg::Pack)
      for (const TemplateArg &element : std::span(a.pack, a.count))
        self(self, element, name);
    if (a.kind != TemplateArg::Type && a.kind != TemplateArg::Integer)
      return;
    Entry e{.kind = a.kind == TemplateArg::Type ? Entry::TypeArgument : Entry::ValueArgument};
    e.parent = parent, e.type = typeEntry(a.type), e.name = name;
    if (a.kind == TemplateArg::Integer)
      e.value = uint64_t(a.value), e.extra = !isSigned(a.type);
    add(e);
  };
  for (size_t i = 0; i != std::min(params.size(), instance.args.size()); ++i)
    add_argument(add_argument, instance.args[i],
                 params[i].name ? arena.save(params[i].name->name) : std::string_view());
}

void DebugInfo::describeBases(const Record &r, uint32_t entry) {
  for (const BaseClass &b : r.bases) {
    const uint32_t type = typeEntry(b.record->type);
    if (b.is_virtual)
      add({.kind = Entry::VirtualBase,
           .flags = Entry::Virtual,
           .parent = entry,
           .type = type,
           .value = uint64_t(-findVirtualBase(r, b.record)->vbase_offset)});
    else
      add({.kind = Entry::BaseClass, .parent = entry, .type = type, .value = b.offset});
  }
  if (!r.is_dynamic || r.primary)
    return;
  // Debuggers know the pointer to the virtual table by its name.
  const uint32_t function = add({.kind = Entry::FunctionType});
  const uint32_t table = derivedType(Entry::Pointer, derivedType(Entry::Pointer, function));
  add({.kind = Entry::Field,
       .flags = Entry::Artificial,
       .parent = entry,
       .type = table,
       .name = arena.save("_vptr$" + std::string(nameOf(r)))});
}

// Those of its own. The others are only described where the file has their code.
void DebugInfo::describeVirtualFunctions(const Record &r, uint32_t entry) {
  for (const Function *f : r.virtual_functions) {
    if (f->parent != &r)
      continue;
    Entry e{.kind = Entry::Function, .flags = Entry::Declaration | Entry::External | Entry::Virtual, .parent = entry};
    if (f->is_implicit)
      e.flags |= Entry::Artificial;
    const WrittenType *const w = written.of(*f);
    e.type = typeEntry(f->type.element(), w ? w->element : nullptr);
    e.extra = f->vtable_index / 8;
    e.name = functionName(*f);
    setPlace(e, f->loc);
    const uint32_t function = members[f] = add(e);
    addParameterTypes(f->type, w, r.type, function);
  }
}

void DebugInfo::describeRecord(const Record &r, uint32_t entry) {
  m.debug_entries[entry].flags = !is_cxx ? 0 : r.is_passed_as_bytes ? Entry::PassedAsBytes : Entry::PassedByAddress;
  m.debug_entries[entry].value = r.size;
  // A lambda has only `loc`.
  setPlace(m.debug_entries[entry], r.definition_loc ? r.definition_loc : r.loc);
  if (r.instance)
    addTemplateArguments(*r.instance, entry);
  if (auto it = written.members.find(&r); it != written.members.end())
    for (const Decl *alias : it->second)
      typedefEntry(*alias);
  describeBases(r, entry);
  for (const Field *f : r.fields) {
    if (f->is_bit_field && !f->name)
      continue;
    Entry e{.kind = Entry::Field, .parent = entry, .type = typeEntry(f->type, written.of(*f)), .name = nameOf(*f)};
    if (f->is_bit_field)
      e.kind = Entry::BitField, e.value = f->bit_offset, e.extra = f->bit_width;
    else
      e.value = f->bit_offset / 8;
    for (const Capture &c : r.captures)
      if (c.field == f)
        e.name = c.is_this ? "this" : nameOf(*c.variable);
    setPlace(e, f->loc);
    add(e);
  }
  if (auto it = written.static_members.find(&r); it != written.static_members.end())
    for (const Variable *v : it->second)
      declareStaticMember(*v, entry);
  describeVirtualFunctions(r, entry);
}

uint32_t DebugInfo::declareStaticMember(const Variable &v, uint32_t record) {
  Entry e{.kind = Entry::Variable, .flags = Entry::Declaration | Entry::External, .parent = record};
  e.type = typeEntry(v.type, written.of(v));
  e.name = nameOf(v, v.instance);
  setPlace(e, v.loc);
  ConstantValue value;
  if (v.type.isConst() && v.type->isInteger() && v.body && v.init != NodeId::None &&
      Evaluator(*v.body).evaluate(v.init, value) && value.kind == ConstantValue::Int)
    e.flags |= Entry::HasValue, e.value = uint64_t(value.bits), e.extra = !isSigned(v.type);
  return members[&v] = add(e);
}

void DebugInfo::describeEnum(const Enum &e, uint32_t entry) {
  const uint32_t type = typeEntry(e.underlying);
  m.debug_entries[entry].flags = e.is_scoped ? Entry::IsScoped : 0;
  m.debug_entries[entry].value = sizeOf(e.underlying);
  setPlace(m.debug_entries[entry], e.definition_loc ? e.definition_loc : e.loc);
  m.debug_entries[entry].type = type;
  for (const EnumConstant *c : e.constants)
    add({.kind = Entry::Enumerator,
         .parent = entry,
         .extra = !isSigned(e.underlying),
         .name = nameOf(*c),
         .value = uint64_t(c->value)});
}

std::string_view DebugInfo::functionName(const Function &f) {
  if (f.function_kind == FunctionKind::Constructor || f.function_kind == FunctionKind::Destructor)
    return arena.save((f.function_kind == FunctionKind::Destructor ? "~" : "") + std::string(nameOf(*f.parent)));
  if (f.function_kind == FunctionKind::Conversion)
    return arena.save("operator " + print(f.type.element(), is_cxx, /*has_types=*/true));
  return nameOf(f, f.instance);
}

uint32_t DebugInfo::addFunction(const Function &f, const Body &body, uint32_t subprogram) {
  Entry e{.kind = Entry::Function, .value = subprogram + 1};
  if (f.is_virtual) {
    // typeEntry() has the class described.
    typeEntry(f.parent->type);
    definitions.push_back({uint32_t(m.debug_entries.size()), &f});
  } else {
    e.parent = scopeOf(f);
    const WrittenType *const w = written.of(f);
    e.type = typeEntry(f.type.element(), w ? w->element : nullptr);
    e.flags = f.type->has_prototype && !is_cxx ? Entry::HasPrototype : 0;
    if (f.is_implicit)
      e.flags |= Entry::Artificial;
  }
  const bool has_block = body.root != NodeId::None && body[body.root].is(NodeKind::Block);
  current = {add(e), has_block ? uint32_t(body[body.root].a) : 0};
  functions.try_emplace(&f, current);
  for (uint32_t i = 1; i < body.scopes.size(); ++i)
    add({.kind = Entry::Block, .parent = scopeEntry(body.scopes[i].parent)});
  if (f.instance)
    addTemplateArguments(*f.instance, current.entry);
  return current.entry;
}

uint32_t DebugInfo::addLocal(const Variable &v, uint32_t scope) {
  Entry e{.kind = v.is_parameter ? Entry::Parameter : Entry::Variable, .parent = scopeEntry(scope)};
  e.type = typeEntry(v.type, written.of(v));
  setPlace(e, v.loc);
  e.name = nameOf(v);
  e.extra = v.type->isReference() ? 8 : sizeOf(v.type);
  const uint32_t entry = add(e);
  // The front end puts names that the source does not have in angle brackets. The object of a structured binding has
  // that of its symbol.
  if (e.name.starts_with('<') || !bindingsOf(v).empty()) {
    m.debug_entries[entry].flags = Entry::Artificial;
    m.debug_entries[entry].name = {};
  } else if (v.function && &v == v.function->this_param) {
    m.debug_entries[entry].flags = Entry::Artificial;
    m.debug_entries[entry].name = "this";
  } else if (e.name.empty() && !v.is_parameter) {
    m.debug_entries[entry].flags = Entry::Artificial;
    sizes.push_back({&v, entry});
  }
  return entry;
}

void DebugInfo::addGlobal(const Variable &v, const Function *function, uint32_t symbol) {
  if (v.is_static_member) {
    definitions.push_back({add({.kind = Entry::Variable, .value = symbol + 1}), &v});
    return;
  }
  Entry e{.kind = Entry::Variable, .name = nameOf(v, v.instance), .value = symbol + 1};
  setPlace(e, v.loc);
  if (e.name.empty())
    return;
  if (function) {
    auto it = functions.find(function);
    if (it == functions.end())
      return;
    const auto [entry, outermost_block] = it->second;
    e.parent = entry + (v.local_scope == outermost_block ? 0 : v.local_scope);
  } else {
    e.parent = scopeOf(v);
  }
  e.type = typeEntry(v.type, written.of(v));
  e.flags = v.linkage == Linkage::External ? Entry::External : 0;
  add(e);
}

void DebugInfo::finishFunction() {
  for (const auto &[range, variable] : variable_ranges)
    for (const auto &[size, entry] : sizes)
      if (size == variable)
        m.debug_entries[range].extra = entry;
  variable_ranges.clear();
  sizes.clear();
}

void DebugInfo::finish() {
  // Members have types that may be incomplete, too.
  for (size_t i = 0; i != incomplete.size(); ++i) {
    const auto [type, entry] = incomplete[i];
    if (type->isEnum() && type->enumeration->is_complete)
      describeEnum(*type->enumeration, entry);
    else if (type->isRecord() && type->record->is_complete)
      describeRecord(*type->record, entry);
  }
  for (const auto &[scope, n] : written.using_directives) {
    const uint32_t parent = scope ? namespaceEntry(*scope) : 0;
    add({.kind = Entry::UsingNamespace, .parent = parent, .type = namespaceEntry(*n)});
  }
  for (const auto &[entry, f] : local_types)
    if (auto it = functions.find(f); it != functions.end())
      m.debug_entries[entry].parent = it->second.entry;
  for (const auto &[entry, entity] : definitions) {
    auto it = members.find(entity);
    uint32_t declaration = it != members.end() ? it->second : 0;
    // The front end does not list the instances of variable templates.
    if (!declaration && entity->kind == DeclKind::Variable)
      declaration = declareStaticMember(*as<Variable>(entity), scopeOf(*entity));
    if (declaration)
      m.debug_entries[entry].type = declaration, m.debug_entries[entry].flags |= Entry::Definition;
  }
}
} // namespace lamvil::hir
