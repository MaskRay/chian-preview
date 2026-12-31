//===- DebugInfo.cpp - What debuggers see of the source --------------------===//
#include "Lower/DebugInfo.h"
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

uint32_t DebugInfo::scopeOf(const Decl &d) {
  const Decl *owner = d.scope ? d.scope->owner : nullptr;
  if (!owner)
    return 0;
  if (owner->kind != DeclKind::Namespace)
    return typeEntry(owner->type);
  const NamespaceDecl &n = as<NamespaceDecl>(*owner);
  if (auto it = namespaces.find(&n); it != namespaces.end())
    return it->second;
  const uint32_t parent = scopeOf(n);
  return namespaces[&n] = add({.kind = Entry::Namespace,
                               .flags = uint16_t(n.is_inline ? Entry::IsInline : 0),
                               .parent = parent,
                               .name = nameOf(n)});
}

uint32_t DebugInfo::scopeOfType(const Decl &d, const Function *f) {
  if (!f || d.scope)
    return scopeOf(d);
  if (auto it = functions.find(f); it != functions.end())
    return it->second.entry;
  local_types.push_back({uint32_t(m.debug_entries.size()), f});
  return 0;
}

uint32_t DebugInfo::typeEntry(QualType t) {
  const QualType canonical(t.raw()->canonical, t.quals());
  if (!t.quals() && t->isVoid())
    return 0;
  if (auto it = types.find(canonical.opaque()); it != types.end())
    return it->second;
  return describe(canonical);
}

uint32_t DebugInfo::describe(QualType t) {
  Entry e{};
  if (t.quals()) {
    // One qualifier for each entry.
    const unsigned first = t.quals() & -t.quals();
    e.kind = first == QualType::Const ? Entry::Const : first == QualType::Volatile ? Entry::Volatile : Entry::Restrict;
    e.type = typeEntry({t.raw(), t.quals() & ~first});
    return types[t.opaque()] = add(e);
  }
  switch (t->kind) {
  case TypeKind::Pointer:
    e.kind = Entry::Pointer;
    break;
  case TypeKind::LValueReference:
    e.kind = Entry::LValueReference;
    break;
  case TypeKind::RValueReference:
    e.kind = Entry::RValueReference;
    break;
  case TypeKind::MemberPointer:
    e.kind = Entry::MemberPointer;
    break;
  case TypeKind::Atomic:
    e.kind = Entry::Atomic;
    break;
  case TypeKind::Array:
    e.kind = Entry::Array;
    break;
  case TypeKind::Vector:
    e.kind = Entry::Vector;
    break;
  case TypeKind::Function:
    e.kind = Entry::FunctionType;
    e.flags = t->has_prototype ? Entry::HasPrototype : 0;
    break;
  case TypeKind::Record:
    e.kind = t->record->is_union ? Entry::Union : t->record->is_class_keyword ? Entry::Class : Entry::Struct;
    e.flags = Entry::Declaration;
    e.name = nameOf(*t->record, t->record->instance);
    e.parent = scopeOfType(*t->record, t->record->function);
    break;
  case TypeKind::Enum:
    e.kind = Entry::Enum;
    e.flags = Entry::Declaration;
    e.name = nameOf(*t->enumeration);
    e.parent = scopeOfType(*t->enumeration, t->enumeration->function);
    break;
  case TypeKind::NullPtr:
    e.kind = Entry::Unspecified;
    e.name = "decltype(nullptr)";
    return types[t.opaque()] = add(e);
  default:
    e.kind = Entry::Base;
    e.name = arena.save(print(t, is_cxx));
    e.value = sizeOf(t);
    e.extra = encodingOf(t);
    return types[t.opaque()] = add(e);
  }
  // The type may lead back to itself.
  const uint32_t entry = types[t.opaque()] = add(e);
  if (t->isRecord() || t->isEnum()) {
    incomplete.push_back({t.raw(), entry});
  } else if (t->isArray() || t->isVector()) {
    describeArray(t, entry);
  } else if (t->isMemberPointer()) {
    const QualType object = t->params[0], member = t.element();
    const uint32_t record = typeEntry(object);
    uint32_t type;
    if (member->isFunction()) {
      const uint32_t result = typeEntry(member.element());
      type = add({.kind = Entry::FunctionType, .flags = Entry::HasPrototype, .type = result});
      addParameterTypes(member, object, type);
    } else {
      type = typeEntry(member);
    }
    m.debug_entries[entry].type = type, m.debug_entries[entry].extra = record;
  } else {
    const uint32_t type = typeEntry(t.element());
    m.debug_entries[entry].type = type;
  }
  if (t->isFunction())
    addParameterTypes(t, {}, entry);
  return entry;
}

uint32_t DebugInfo::objectPointer(QualType object) {
  if (auto it = object_pointers.find(object.opaque()); it != object_pointers.end())
    return it->second;
  const uint32_t type = typeEntry(object);
  return object_pointers[object.opaque()] = add({.kind = Entry::Pointer, .type = type});
}

void DebugInfo::addParameterTypes(QualType function, QualType object, uint32_t parent) {
  if (object) {
    const uint32_t type = objectPointer({object.raw(), function->method_quals & ~unsigned(QualType::Restrict)});
    add({.kind = Entry::Parameter, .flags = Entry::Artificial, .parent = parent, .type = type});
  }
  for (QualType p : function->params) {
    const uint32_t type = typeEntry(p);
    add({.kind = Entry::Parameter, .parent = parent, .type = type});
  }
  if (function->is_variadic)
    add({.kind = Entry::Ellipsis, .parent = parent});
}

void DebugInfo::describeArray(QualType t, uint32_t entry) {
  const TypeKind kind = t->kind;
  for (; t->kind == kind; t = t.element()) {
    const bool has_count = !t->is_unbounded && !t->is_variable;
    const uint32_t range = add(
        {.kind = Entry::Range, .flags = uint16_t(has_count ? Entry::HasValue : 0), .parent = entry, .value = t->count});
    if (t->is_variable && t->size_variable)
      variable_ranges.push_back({range, t->size_variable});
    if (t->isVector()) {
      t = t.element();
      break;
    }
  }
  const uint32_t type = typeEntry(t);
  m.debug_entries[entry].type = type;
}

void DebugInfo::addTemplateArguments(const Instance &instance, uint32_t parent) {
  // The member of a class that is explicitly instantiated has none.
  if (!instance.from)
    return;
  const TemplateParams params = instance.from->params;
  for (size_t i = 0; i != std::min(params.size(), instance.args.size()); ++i) {
    const TemplateArg &a = instance.args[i];
    if (a.kind != TemplateArg::Type && a.kind != TemplateArg::Integer)
      continue;
    Entry e{.kind = a.kind == TemplateArg::Type ? Entry::TypeArgument : Entry::ValueArgument};
    e.parent = parent, e.type = typeEntry(a.type);
    if (params[i].name)
      e.name = arena.save(params[i].name->name);
    if (a.kind == TemplateArg::Integer)
      e.value = uint64_t(a.value), e.extra = !isSigned(a.type);
    add(e);
  }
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
  const uint32_t pointer = add({.kind = Entry::Pointer, .type = function});
  const uint32_t table = add({.kind = Entry::Pointer, .type = pointer});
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
    e.type = typeEntry(f->type.element());
    e.extra = f->vtable_index / 8;
    e.name = functionName(*f);
    const uint32_t function = members[f] = add(e);
    addParameterTypes(f->type, r.type, function);
  }
}

void DebugInfo::describeRecord(const Record &r, uint32_t entry) {
  m.debug_entries[entry].flags = !is_cxx ? 0 : r.is_passed_as_bytes ? Entry::PassedAsBytes : Entry::PassedByAddress;
  m.debug_entries[entry].value = r.size;
  if (r.instance)
    addTemplateArguments(*r.instance, entry);
  describeBases(r, entry);
  for (const Field *f : r.fields) {
    if (f->is_bit_field && !f->name)
      continue;
    Entry e{.kind = Entry::Field, .parent = entry, .type = typeEntry(f->type), .name = nameOf(*f)};
    if (f->is_bit_field)
      e.kind = Entry::BitField, e.value = f->bit_offset, e.extra = f->bit_width;
    else
      e.value = f->bit_offset / 8;
    for (const Capture &c : r.captures)
      if (c.field == f)
        e.name = c.is_this ? "this" : nameOf(*c.variable);
    add(e);
  }
  describeVirtualFunctions(r, entry);
}

void DebugInfo::describeEnum(const Enum &e, uint32_t entry) {
  const uint32_t type = typeEntry(e.underlying);
  m.debug_entries[entry].flags = e.is_scoped ? Entry::IsScoped : 0;
  m.debug_entries[entry].value = sizeOf(e.underlying);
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
    e.type = typeEntry(f.type.element());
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

uint32_t DebugInfo::addLocal(const Variable &v, uint32_t scope, uint32_t file, uint32_t line) {
  Entry e{.kind = v.is_parameter ? Entry::Parameter : Entry::Variable, .parent = scopeEntry(scope)};
  e.type = typeEntry(v.type);
  e.file = file, e.line = line;
  e.name = nameOf(v);
  const uint32_t entry = add(e);
  // The front end puts names that the source does not have in angle brackets.
  if (e.name.starts_with('<')) {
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

void DebugInfo::addGlobal(const Variable &v, const Function *function, uint32_t symbol, uint32_t file, uint32_t line) {
  Entry e{.kind = Entry::Variable, .file = file, .line = line, .name = nameOf(v, v.instance), .value = symbol + 1};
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
  e.type = typeEntry(v.type);
  e.flags = v.linkage == Linkage::External ? Entry::External : 0;
  if (v.is_static_member) {
    e.flags |= Entry::Declaration;
    e.value = 0;
    e = {.kind = Entry::Variable, .flags = Entry::Definition, .type = add(e), .value = symbol + 1};
  }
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
  for (const auto &[entry, f] : local_types)
    if (auto it = functions.find(f); it != functions.end())
      m.debug_entries[entry].parent = it->second.entry;
  for (const auto &[entry, f] : definitions)
    if (auto it = members.find(f); it != members.end())
      m.debug_entries[entry].type = it->second, m.debug_entries[entry].flags |= Entry::Definition;
}
} // namespace lamvil::hir
