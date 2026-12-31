//===- VTable.cpp - Virtual tables ----------------------------------------===//
// The order of everything is that of the Itanium C++ ABI, 2.5.2 and 2.6.2.
#include "HIR/VTable.h"
#include "Support/DenseMap.h"

namespace lamvil::hir {
bool isSameSignature(const Function &a, const Function &b) {
  if (a.function_kind == FunctionKind::Destructor || b.function_kind == FunctionKind::Destructor)
    return a.function_kind == b.function_kind;
  if (a.name != b.name || a.type->params.size() != b.type->params.size() ||
      a.type->method_quals != b.type->method_quals || a.type->ref_qualifier != b.type->ref_qualifier ||
      a.type->is_variadic != b.type->is_variadic)
    return false;
  if (a.function_kind == FunctionKind::Conversion && (a.type.element()->canonical != b.type.element()->canonical ||
                                                      a.type.element().quals() != b.type.element().quals()))
    return false;
  for (size_t i = 0; i != a.type->params.size(); ++i)
    if (a.type->canonical->params[i] != b.type->canonical->params[i])
      return false;
  return true;
}

bool isDerivedFrom(const Record &r, const Record &base) {
  for (const BaseClass &b : r.bases)
    if (b.record == &base || isDerivedFrom(*b.record, base))
      return true;
  return false;
}

const VirtualBase *findVirtualBase(const Record &r, const Record *base) {
  for (const VirtualBase &b : r.virtual_bases)
    if (b.record == base)
      return &b;
  return nullptr;
}

namespace {
// The way from a class to a base: the last virtual base on it, and the bytes from there, or from the class.
struct BasePath {
  const Record *virtual_base = nullptr;
  int64_t offset = 0;
};

class GroupBuilder {
  // The class whose functions are in the tables, and where it is in an object of the class `layout`.
  const Record &most_derived;
  const uint64_t own_offset;
  const bool is_virtual;
  const Record &layout;
  VTableGroup &out;
  DenseSet<const Record *> primary_virtuals;

  struct OffsetSlots {
    // From the address point outwards.
    std::vector<int64_t> values;
    std::vector<std::pair<const Function *, int64_t>> vcalls;
    std::vector<std::pair<const Record *, int64_t>> vbases;
  };

  uint64_t virtualOffset(const Record *base) const { return findVirtualBase(layout, base)->offset; }
  template <class Fn> void visitPaths(const Record &from, const Record &to, BasePath path, Fn fn);
  Adjustment objectAdjustment(const Function &f, uint64_t base_offset, const Overrider &to);
  void addVBaseOffsets(const Record &r, uint64_t offset, OffsetSlots &slots);
  void addVCallOffsets(Subobject b, uint64_t vbase_offset, bool has_overriders, OffsetSlots &slots);
  void addOffsets(Subobject b, bool is_virtual, uint64_t offset, bool has_overriders, OffsetSlots &slots);
  void addTables(Subobject b, bool is_morally_virtual, bool is_virtual);
  void addSecondaryTables(Subobject b, bool is_morally_virtual);
  void addDerivedThunks(Subobject s);
  void findPrimaryVirtuals(const Record &r, uint64_t offset, DenseSet<const Record *> &visited);
  void addVirtualBases(const Record &r, DenseSet<const Record *> &visited);
  bool isUsed(const Function &overrider, uint64_t offset, Subobject first) const;

public:
  GroupBuilder(const Record &most_derived, uint64_t own_offset, bool is_virtual, const Record &layout, VTableGroup &out)
      : most_derived(most_derived), own_offset(own_offset), is_virtual(is_virtual), layout(layout), out(out) {}
  void run();
  Overrider overrider(const Function &f, Subobject b) const;
  // The entries for virtual bases, for a class whose table is not wanted yet.
  static void setVBaseOffsets(Record &r);
  static Adjustment resultAdjustment(const Function &from, const Function &to);
};
} // namespace

//===----------------------------------------------------------------------===//
// Overriders
//===----------------------------------------------------------------------===//

static const Function *findOverride(const Record &r, const Function &f) {
  for (const std::span<Function *const> functions : {r.virtual_functions, r.immediate_functions})
    for (const Function *g : functions)
      if (g->parent == &r && isSameSignature(*g, f))
        return g;
  return nullptr;
}

Overrider GroupBuilder::overrider(const Function &f, Subobject target) const {
  // The classes on the ways from the object to the base that have such a function, each the first on its way.
  struct Candidate {
    const Function *function;
    Subobject object;
  };
  std::vector<Candidate> candidates;
  auto contains = [&](auto &self, Subobject s, Subobject part) -> bool {
    if (s == part)
      return true;
    for (const BaseClass &b : s.record->bases)
      if (self(self, {b.record, b.is_virtual ? virtualOffset(b.record) : s.offset + b.offset}, part))
        return true;
    return false;
  };
  auto visit = [&](auto &self, Subobject s) -> void {
    if (!contains(contains, s, target))
      return;
    if (const Function *g = findOverride(*s.record, f)) {
      if (std::none_of(candidates.begin(), candidates.end(), [&](const Candidate &c) { return c.object == s; }))
        candidates.push_back({g, s});
      return;
    }
    for (const BaseClass &b : s.record->bases)
      self(self, {b.record, b.is_virtual ? virtualOffset(b.record) : s.offset + b.offset});
  };
  visit(visit, {&most_derived, own_offset});
  for (const Candidate &c : candidates)
    if (std::all_of(candidates.begin(), candidates.end(),
                    [&](const Candidate &o) { return contains(contains, c.object, o.object); }))
      return {c.function, c.object.offset};
  if (candidates.empty())
    return {&f, target.offset};
  return {candidates[0].function, candidates[0].object.offset, /*is_ambiguous=*/true};
}

Overrider finalOverrider(const Record &r, const Function &f, Subobject base) {
  VTableGroup none;
  return GroupBuilder(r, 0, false, r, none).overrider(f, base);
}

template <class Fn> void GroupBuilder::visitPaths(const Record &from, const Record &to, BasePath path, Fn fn) {
  if (&from == &to)
    return fn(path);
  for (const BaseClass &b : from.bases)
    visitPaths(*b.record, to,
               b.is_virtual ? BasePath{b.record, 0} : BasePath{path.virtual_base, path.offset + int64_t(b.offset)}, fn);
}

// What the pointer to the base at `base_offset` needs so that it points to the object of the overrider.
Adjustment GroupBuilder::objectAdjustment(const Function &f, uint64_t base_offset, const Overrider &to) {
  Adjustment result;
  if (to.function->is_pure)
    return result;
  bool is_found = false;
  visitPaths(*to.function->parent, *f.parent, {}, [&](BasePath p) {
    const uint64_t offset = p.offset + (p.virtual_base ? virtualOffset(p.virtual_base) : to.offset);
    if (is_found || offset != base_offset)
      return;
    is_found = true;
    result.constant = -p.offset;
    if (!p.virtual_base)
      return;
    OffsetSlots slots;
    addOffsets({p.virtual_base, 0}, true, 0, false, slots);
    for (auto [g, at] : slots.vcalls)
      if (isSameSignature(*g, f))
        result.table_offset = at;
  });
  return result;
}

// The class of a result that can be covariant, or null.
static const Record *recordOfResult(const Function &f) {
  const QualType t = f.type.element();
  return (t->isPointer() || t->isReference()) && t.element()->isRecord() ? t.element()->record : nullptr;
}

// Between covariant types of results.
Adjustment GroupBuilder::resultAdjustment(const Function &from, const Function &to) {
  const Record *derived = recordOfResult(from), *base = recordOfResult(to);
  Adjustment result;
  if (!derived || !base || derived == base)
    return result;
  VTableGroup none;
  bool is_found = false;
  GroupBuilder(*derived, 0, false, *derived, none).visitPaths(*derived, *base, {}, [&](BasePath p) {
    if (std::exchange(is_found, true))
      return;
    result.constant = p.offset;
    if (p.virtual_base)
      result.table_offset = findVirtualBase(*derived, p.virtual_base)->vbase_offset;
  });
  return result;
}

//===----------------------------------------------------------------------===//
// Offsets in front of the address point
//===----------------------------------------------------------------------===//

// Bytes from the address point of the next one: the type and the offset to the top are between them.
static int64_t nextOffset(size_t count) { return -8 * int64_t(3 + count); }

void GroupBuilder::addVBaseOffsets(const Record &r, uint64_t offset, OffsetSlots &slots) {
  for (const BaseClass &b : r.bases) {
    if (b.is_virtual &&
        std::none_of(slots.vbases.begin(), slots.vbases.end(), [&](const auto &v) { return v.first == b.record; })) {
      slots.vbases.push_back({b.record, nextOffset(slots.values.size())});
      slots.values.push_back(int64_t(virtualOffset(b.record)) - int64_t(offset));
    }
    addVBaseOffsets(*b.record, offset, slots);
  }
}

void GroupBuilder::addVCallOffsets(Subobject s, uint64_t vbase_offset, bool has_overriders, OffsetSlots &slots) {
  const Record &r = *s.record;
  const Record *primary = r.is_primary_virtual ? nullptr : r.primary;
  if (primary)
    addVCallOffsets({primary, s.offset}, vbase_offset, has_overriders, slots);
  // As they are declared; in the table those of the primary base are first.
  std::vector<const Function *> functions(r.virtual_functions.begin(), r.virtual_functions.end());
  std::ranges::stable_sort(functions, {}, [](const Function *f) { return std::pair(f->is_implicit, f->first_loc); });
  for (const Function *f : functions) {
    if (f->parent != &r || std::any_of(slots.vcalls.begin(), slots.vcalls.end(),
                                       [&](const auto &v) { return isSameSignature(*v.first, *f); }))
      continue;
    slots.vcalls.push_back({f, nextOffset(slots.values.size())});
    slots.values.push_back(has_overriders ? int64_t(overrider(*f, s).offset) - int64_t(vbase_offset) : 0);
  }
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && b.record != primary)
      addVCallOffsets({b.record, s.offset + b.offset}, vbase_offset, has_overriders, slots);
}

void GroupBuilder::addOffsets(Subobject s, bool is_base_virtual, uint64_t offset, bool has_overriders,
                              OffsetSlots &slots) {
  const Record &r = *s.record;
  if (r.primary)
    addOffsets({r.primary, r.is_primary_virtual && has_overriders ? virtualOffset(r.primary) : s.offset},
               r.is_primary_virtual, offset, has_overriders, slots);
  addVBaseOffsets(r, offset, slots);
  if (is_base_virtual)
    addVCallOffsets(s, offset, has_overriders, slots);
}

void GroupBuilder::setVBaseOffsets(Record &r) {
  VTableGroup none;
  OffsetSlots slots;
  GroupBuilder(r, 0, false, r, none).addOffsets({&r, 0}, false, 0, false, slots);
  for (VirtualBase &b : r.virtual_bases)
    for (auto [record, at] : slots.vbases)
      if (record == b.record)
        b.vbase_offset = at;
}

//===----------------------------------------------------------------------===//
// Tables
//===----------------------------------------------------------------------===//

bool numberVirtualFunctions(Record &r, std::span<Function *const> own, Arena &arena) {
  // A function may return a pointer to the class itself.
  if (!r.virtual_bases.empty())
    GroupBuilder::setVBaseOffsets(r);
  std::vector<Function *> slots;
  if (r.primary)
    slots.assign(r.primary->virtual_functions.begin(), r.primary->virtual_functions.end());
  bool is_known = true;
  for (Function *f : own) {
    // It takes the place of the nearest function that it overrides, unless its result has to be adjusted.
    Function **nearest = nullptr;
    for (Function *&g : slots)
      // Two of the class itself are an error, and each keeps a slot.
      if (g->parent != &r && isSameSignature(*g, *f) && (!nearest || isDerivedFrom(*g->parent, *(*nearest)->parent)))
        nearest = &g;
    const Record *const result = nearest ? recordOfResult(*f) : nullptr;
    if (result && result != &r && !result->is_complete && result != recordOfResult(**nearest))
      is_known = false, nearest = nullptr;
    if (nearest && !GroupBuilder::resultAdjustment(*f, **nearest))
      *nearest = f;
    else
      slots.push_back(f);
  }
  r.virtual_functions = arena.copy(std::span<Function *const>(slots));
  int32_t offset = 0;
  for (Function *f : slots) {
    if (f->parent == &r)
      f->vtable_index = offset;
    offset += f->function_kind == FunctionKind::Destructor ? 16 : 8;
  }
  return is_known;
}

// Whether a function can be called over the table that begins with `first`. Not if it belongs to a virtual base that
// is somewhere else in the object.
bool GroupBuilder::isUsed(const Function &f, uint64_t offset, Subobject first) const {
  if (offset == first.offset || f.parent == first.record)
    return true;
  std::vector<const Record *> chain{first.record};
  for (const Record *r = first.record; r->primary; r = r->primary) {
    if (r->is_primary_virtual && virtualOffset(r->primary) != first.offset)
      break;
    chain.push_back(r->primary);
  }
  return std::any_of(chain.begin(), chain.end(), [&](const Record *r) {
    return f.parent == r || (isDerivedFrom(*f.parent, *r) && findOverride(*r, f));
  });
}

void GroupBuilder::addTables(Subobject s, bool is_morally_virtual, bool is_base_virtual) {
  OffsetSlots slots;
  addOffsets(s, is_base_virtual, s.offset, true, slots);
  for (size_t i = slots.values.size(); i--;)
    out.slots.push_back({.kind = VTableSlot::Offset, .value = slots.values[i]});
  out.slots.push_back({.kind = VTableSlot::Offset, .value = int64_t(own_offset) - int64_t(s.offset)});
  out.slots.push_back({.kind = VTableSlot::TypeInfo});
  const uint32_t address_point = out.slots.size();

  // The bases that share the table, and where they are.
  std::vector<Subobject> chain{s};
  while (const Record *primary = chain.back().record->primary)
    chain.push_back({primary, chain.back().record->is_primary_virtual ? virtualOffset(primary) : chain.back().offset});
  for (const Subobject &c : chain)
    if (c.offset == s.offset)
      out.address_points.push_back({c, address_point});

  for (const Function *f : s.record->virtual_functions) {
    const Subobject owner =
        *std::find_if(chain.begin(), chain.end(), [&](const Subobject &c) { return c.record == f->parent; });
    const Overrider o = overrider(*f, owner);
    VTableSlot slot{.kind = VTableSlot::Function, .function = o.function};
    if (!isUsed(*o.function, owner.offset, s)) {
      slot.function = nullptr;
    } else {
      if (!o.function->is_pure)
        slot.result = resultAdjustment(*o.function, *f);
      if (owner.offset != o.offset || slot.result)
        slot.object = objectAdjustment(*f, owner.offset, o);
    }
    out.slots.push_back(slot);
    if (f->function_kind == FunctionKind::Destructor) {
      slot.variant = Variant::Deleting;
      out.slots.push_back(slot);
    }
  }
  if (&most_derived == &layout && !layout.virtual_bases.empty())
    for (const Subobject &c : chain)
      addDerivedThunks(c);
  addSecondaryTables(s, is_morally_virtual);
}

// The functions of `s` that take the places of others in the table of its primary base.
void GroupBuilder::addDerivedThunks(Subobject s) {
  if (!s.record->primary)
    return;
  const std::span<Function *const> own = s.record->virtual_functions;
  for (const Function *f : own) {
    if (f->parent != s.record)
      continue;
    const Overrider o = overrider(*f, s);
    if (o.function->parent != &layout)
      continue;
    for (const Function *g : s.record->primary->virtual_functions) {
      if (!isSameSignature(*g, *f) || std::find(own.begin(), own.end(), g) != own.end())
        continue;
      VTableSlot thunk{.kind = VTableSlot::Function, .function = o.function};
      thunk.object = objectAdjustment(*g, s.offset, o), thunk.result = resultAdjustment(*o.function, *f);
      if (!thunk.object.table_offset)
        continue;
      out.derived_thunks.push_back(thunk);
      thunk.variant = Variant::Deleting;
      if (f->function_kind == FunctionKind::Destructor)
        out.derived_thunks.push_back(thunk);
    }
  }
}

void GroupBuilder::addSecondaryTables(Subobject s, bool is_morally_virtual) {
  const Record &r = *s.record;
  for (const BaseClass &b : r.bases) {
    if (b.is_virtual || !b.record->is_dynamic)
      continue;
    // The table of the complete object does for a base without virtual bases during its construction.
    if (&most_derived != &layout && !is_morally_virtual && b.record->virtual_bases.empty())
      continue;
    const Subobject base{b.record, s.offset + b.offset};
    if (b.record == r.primary)
      addSecondaryTables(base, is_morally_virtual);
    else
      addTables(base, is_morally_virtual, false);
  }
}

void GroupBuilder::findPrimaryVirtuals(const Record &r, uint64_t offset, DenseSet<const Record *> &visited) {
  if (r.is_primary_virtual && (&most_derived == &layout || virtualOffset(r.primary) == offset))
    primary_virtuals.insert(r.primary);
  for (const BaseClass &b : r.bases) {
    if (b.is_virtual && !visited.insert(b.record).second)
      continue;
    findPrimaryVirtuals(*b.record, b.is_virtual ? virtualOffset(b.record) : offset + b.offset, visited);
  }
}

void GroupBuilder::addVirtualBases(const Record &r, DenseSet<const Record *> &visited) {
  for (const BaseClass &b : r.bases) {
    if (b.is_virtual && b.record->is_dynamic && !primary_virtuals.contains(b.record) && visited.insert(b.record).second)
      addTables({b.record, virtualOffset(b.record)}, true, true);
    if (!b.record->virtual_bases.empty())
      addVirtualBases(*b.record, visited);
  }
}

void GroupBuilder::run() {
  addTables({&most_derived, own_offset}, false, is_virtual);
  DenseSet<const Record *> visited;
  findPrimaryVirtuals(most_derived, own_offset, visited);
  visited.clear();
  addVirtualBases(most_derived, visited);
}

uint32_t VTableGroup::addressPoint(Subobject base) const {
  for (const AddressPoint &a : address_points)
    if (a.base == base)
      return a.slot;
  assert(false && "a base without a virtual table");
  return 0;
}

VTableGroup vtableGroup(const Record &r) {
  VTableGroup group;
  GroupBuilder(r, 0, false, r, group).run();
  return group;
}

VTableGroup constructionGroup(const Record &complete, Subobject base, bool is_virtual) {
  VTableGroup group;
  GroupBuilder(*base.record, base.offset, is_virtual, complete, group).run();
  return group;
}

//===----------------------------------------------------------------------===//
// Tables of tables
//===----------------------------------------------------------------------===//

namespace {
class VTTBuilder {
  const Record &complete;
  VTTLayout &out;
  using Visited = DenseSet<const Record *>;

  uint64_t virtualOffset(const Record *base) const { return findVirtualBase(complete, base)->offset; }

  void addPointer(Subobject base, Subobject group, bool is_group_virtual) {
    if (group.record == &complete)
      out.pointers.push_back({base, uint32_t(out.entries.size())});
    out.entries.push_back({group, is_group_virtual, base});
  }

  void addSecondaryPointers(Subobject s, bool is_morally_virtual, Subobject group, bool is_group_virtual,
                            Visited &visited) {
    const Record &r = *s.record;
    if (r.virtual_bases.empty() && !is_morally_virtual)
      return;
    for (const BaseClass &b : r.bases) {
      if (!b.record->is_dynamic || (b.is_virtual && !visited.insert(b.record).second))
        continue;
      const Subobject base{b.record, b.is_virtual ? virtualOffset(b.record) : s.offset + b.offset};
      const bool is_primary = !b.is_virtual && !r.is_primary_virtual && r.primary == b.record;
      const bool is_base_virtual = is_morally_virtual || b.is_virtual;
      if (!is_primary && (!b.record->virtual_bases.empty() || is_base_virtual))
        addPointer(base, group, is_group_virtual);
      addSecondaryPointers(base, is_base_virtual, group, is_group_virtual, visited);
    }
  }

  void addVirtualParts(const Record &r, Visited &visited) {
    for (const BaseClass &b : r.bases) {
      if (b.is_virtual) {
        if (!visited.insert(b.record).second)
          continue;
        run({b.record, virtualOffset(b.record)}, true);
      }
      if (!b.record->virtual_bases.empty())
        addVirtualParts(*b.record, visited);
    }
  }

public:
  VTTBuilder(const Record &complete, VTTLayout &out) : complete(complete), out(out) {}

  void run(Subobject s, bool is_virtual) {
    const Record &r = *s.record;
    if (r.virtual_bases.empty())
      return;
    if (&r != &complete)
      out.parts.push_back({s, uint32_t(out.entries.size())});
    addPointer(s, s, is_virtual);
    for (const BaseClass &b : r.bases)
      if (!b.is_virtual)
        run({b.record, s.offset + b.offset}, false);
    Visited visited;
    addSecondaryPointers(s, false, s, is_virtual, visited);
    if (&r == &complete) {
      visited.clear();
      addVirtualParts(r, visited);
    }
  }
};
} // namespace

VTTLayout vttLayout(const Record &r) {
  VTTLayout layout;
  VTTBuilder(r, layout).run({&r, 0}, false);
  return layout;
}

static uint32_t find(const std::vector<std::pair<Subobject, uint32_t>> &list, Subobject base) {
  for (auto [b, index] : list)
    if (b == base)
      return index;
  assert(false && "a base without an entry in the VTT");
  return 0;
}
uint32_t VTTLayout::partOf(Subobject base) const { return find(parts, base); }
uint32_t VTTLayout::pointerOf(Subobject base) const { return find(pointers, base); }

std::vector<VTablePointer> vtablePointers(const Record &r) {
  std::vector<VTablePointer> result;
  DenseSet<const Record *> visited;
  auto visit = [&](auto &self, Subobject s, const Record *nearest, uint64_t from_nearest, bool is_primary) -> void {
    if (!is_primary)
      result.push_back({s, nearest, from_nearest});
    for (const BaseClass &b : s.record->bases) {
      if (!b.record->is_dynamic)
        continue;
      if (b.is_virtual) {
        if (visited.insert(b.record).second)
          self(self, {b.record, findVirtualBase(r, b.record)->offset}, b.record, 0, false);
        continue;
      }
      self(self, {b.record, s.offset + b.offset}, nearest, from_nearest + b.offset, b.record == s.record->primary);
    }
  };
  if (r.is_dynamic)
    visit(visit, {&r, 0}, nullptr, 0, false);
  return result;
}
} // namespace lamvil::hir
