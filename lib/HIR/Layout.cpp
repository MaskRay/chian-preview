//===- Layout.cpp - Where the fields and bases of a record are ------------===//
#include "HIR/Layout.h"
#include "Support/DenseMap.h"
#include <unordered_map>

namespace lamvil::hir {
static uint64_t alignTo(uint64_t v, uint64_t align) { return (v + align - 1) & -align; }

namespace {
constexpr uint64_t max_bits = uint64_t(1) << 60;

// A base in the hierarchy of the class that is laid out. A virtual one exists once.
struct BaseObject {
  const Record *record;
  bool is_virtual = false;
  std::vector<BaseObject *> bases = {};
  // The virtual base at its beginning, and whose beginning it is.
  BaseObject *primary = nullptr, *derived = nullptr;
};

class LayoutBuilder {
  Record &r;
  const bool is_packed;
  const uint32_t pack;
  const Triple &target;
  // In bits. size may go beyond data_size because of empty objects.
  uint64_t data_size = 0, size = 0;
  // With the padding of fields that others may use, which the size as a base does not have.
  uint64_t padded_size = 0;
  uint32_t align = 1;
  // Of the first field, in bytes.
  uint64_t fields_begin = 0;

  std::vector<std::unique_ptr<BaseObject>> objects;
  DenseMap<const Record *, BaseObject *> virtual_objects;
  std::vector<std::pair<const Record *, uint64_t>> virtual_offsets;
  DenseSet<const Record *> indirect_primaries, visited;
  std::unordered_multimap<uint64_t, const Record *> empty_objects;
  // Behind the last of them.
  uint64_t empty_end = 0;
  // Objects from this offset on do not matter for the current walk.
  uint64_t walk_end = 0;

  template <class Fn> bool visitEmpty(const BaseObject &b, uint64_t offset, Fn fn);
  template <class Fn> bool visitEmpty(const Record &c, uint64_t offset, bool is_complete, Fn fn);
  template <class Fn> bool visitEmptyField(const Field &f, uint64_t offset, Fn fn);
  bool isFree(const Record *c, uint64_t offset) {
    auto [begin, end] = empty_objects.equal_range(offset);
    return std::none_of(begin, end, [&](const auto &e) { return e.second == c; });
  }
  // Whether no object of the same empty class is there; then takes the place. As clang does, those further away than
  // the size of the largest empty class are only remembered if `is_overlapping`: others can be at the same address.
  template <class Visit> bool placeEmpty(bool is_overlapping, Visit visit) {
    walk_end = empty_end;
    if (!visit([&](const Record *c, uint64_t offset) { return isFree(c, offset); }))
      return false;
    walk_end = is_overlapping ? ~uint64_t(0) : r.largest_empty;
    return visit([&](const Record *c, uint64_t offset) {
      addEmpty(c, offset);
      return true;
    });
  }
  void addEmpty(const Record *c, uint64_t offset) {
    empty_objects.insert({offset, c});
    empty_end = std::max(empty_end, offset + 1);
  }

  BaseObject *makeObject(const Record *base, bool is_virtual);
  void collectIndirectPrimaries(const Record &c);
  const Record *findPrimaryVirtual(const Record &c, const Record *&first);
  uint64_t layOutBase(const BaseObject &b);
  void addPrimaryOffsets(const BaseObject &b, uint64_t offset);
  void layOutBases();
  void layOutVirtualBases(const Record &c);
  void layOutBitField(Field &f);
  void layOutField(Field &f);
  void setUnits();

public:
  LayoutBuilder(Record &r, uint32_t align, bool is_packed, uint32_t pack, const Triple &target)
      : r(r), is_packed(is_packed), pack(pack), target(target), align(align ? align : 1) {}
  bool run(bool is_cxx);
};
} // namespace

//===----------------------------------------------------------------------===//
// Empty classes
//===----------------------------------------------------------------------===//

template <class Fn> bool LayoutBuilder::visitEmptyField(const Field &f, uint64_t offset, Fn fn) {
  QualType type = f.type;
  uint64_t count = 1;
  for (; type->isArray(); type = type.element())
    count *= type->is_unbounded ? 0 : type->count;
  if (!type->isRecord() || !type->record->largest_empty)
    return true;
  for (uint64_t i = 0; i != count; ++i) {
    if (offset + i * type->record->size >= walk_end)
      break;
    if (!visitEmpty(*type->record, offset + i * type->record->size, true, fn))
      return false;
  }
  return true;
}

template <class Fn> bool LayoutBuilder::visitEmpty(const Record &c, uint64_t offset, bool is_complete, Fn fn) {
  if (!c.largest_empty || offset >= walk_end)
    return true;
  if (c.is_empty && !fn(&c, offset))
    return false;
  for (const BaseClass &b : c.bases)
    if (!b.is_virtual && !visitEmpty(*b.record, offset + b.offset, false, fn))
      return false;
  if (is_complete)
    for (const VirtualBase &b : c.virtual_bases)
      if (!visitEmpty(*b.record, offset + b.offset, false, fn))
        return false;
  for (const Field *f : c.fields)
    if (!f->is_bit_field && !visitEmptyField(*f, offset + f->offset, fn))
      return false;
  return true;
}

template <class Fn> bool LayoutBuilder::visitEmpty(const BaseObject &b, uint64_t offset, Fn fn) {
  const Record &c = *b.record;
  if (!c.largest_empty || offset >= walk_end)
    return true;
  if (c.is_empty && !fn(&c, offset))
    return false;
  for (size_t i = 0; i != b.bases.size(); ++i)
    if (!b.bases[i]->is_virtual && !visitEmpty(*b.bases[i], offset + c.bases[i].offset, fn))
      return false;
  if (b.primary && b.primary->derived == &b && !visitEmpty(*b.primary, offset, fn))
    return false;
  for (const Field *f : c.fields)
    if (!f->is_bit_field && !visitEmptyField(*f, offset + f->offset, fn))
      return false;
  return true;
}

//===----------------------------------------------------------------------===//
// Bases
//===----------------------------------------------------------------------===//

BaseObject *LayoutBuilder::makeObject(const Record *base, bool is_virtual) {
  if (is_virtual)
    if (auto it = virtual_objects.find(base); it != virtual_objects.end())
      return it->second;
  objects.push_back(std::make_unique<BaseObject>(BaseObject{base, is_virtual}));
  BaseObject *object = objects.back().get();
  if (is_virtual)
    virtual_objects[base] = object;
  auto take = [&](BaseObject *primary) {
    object->primary = primary;
    primary->derived = object;
  };
  const Record *primary = base->is_primary_virtual ? base->primary : nullptr;
  bool is_known = false;
  if (primary)
    if (auto it = virtual_objects.find(primary); it != virtual_objects.end()) {
      is_known = true;
      // It may be the beginning of another base already.
      if (!it->second->derived)
        take(it->second);
    }
  for (const BaseClass &b : base->bases)
    object->bases.push_back(makeObject(b.record, b.is_virtual));
  if (primary && !is_known)
    take(virtual_objects.lookup(primary));
  return object;
}

void LayoutBuilder::collectIndirectPrimaries(const Record &c) {
  for (const BaseClass &b : c.bases) {
    if (b.record->virtual_bases.empty())
      continue;
    if (b.record->is_primary_virtual)
      indirect_primaries.insert(b.record->primary);
    collectIndirectPrimaries(*b.record);
  }
}

const Record *LayoutBuilder::findPrimaryVirtual(const Record &c, const Record *&first) {
  for (const BaseClass &b : c.bases) {
    const bool is_nearly_empty = b.record->is_dynamic && b.record->nonvirtual_size == 8;
    if (b.is_virtual && is_nearly_empty) {
      if (!indirect_primaries.contains(b.record))
        return b.record;
      if (!first)
        first = b.record;
    }
    if (const Record *found = findPrimaryVirtual(*b.record, first))
      return found;
  }
  return nullptr;
}

// Returns the offset in bytes.
uint64_t LayoutBuilder::layOutBase(const BaseObject &b) {
  const Record &c = *b.record;
  // Apple clang keeps the ABI of clang 6, where `packed` also applies to bases.
  uint32_t base_align = is_packed && target.isMacOS() ? 1 : c.nonvirtual_align;
  auto place = [&](uint64_t offset) {
    return placeEmpty(c.is_empty, [&](auto fn) { return visitEmpty(b, offset, fn); });
  };
  if (c.is_empty && place(0)) {
    size = std::max(size, 8 * c.size);
    align = std::max(align, base_align);
    return 0;
  }
  if (pack)
    base_align = std::min(base_align, pack);
  uint64_t offset = alignTo((data_size + 7) / 8, base_align);
  while (!place(offset))
    offset += base_align;
  if (!c.is_empty) {
    data_size = 8 * (offset + c.nonvirtual_size);
    size = std::max(size, data_size);
  } else {
    size = std::max(size, 8 * (offset + c.size));
  }
  align = std::max(align, base_align);
  return offset;
}

void LayoutBuilder::addPrimaryOffsets(const BaseObject &b, uint64_t offset) {
  if (b.record->virtual_bases.empty())
    return;
  if (b.primary && b.primary->derived == &b) {
    virtual_offsets.push_back({b.primary->record, offset});
    addPrimaryOffsets(*b.primary, offset);
  }
  for (size_t i = 0; i != b.bases.size(); ++i)
    if (!b.bases[i]->is_virtual)
      addPrimaryOffsets(*b.bases[i], offset + b.record->bases[i].offset);
}

void LayoutBuilder::layOutBases() {
  r.primary = nullptr, r.is_primary_virtual = false;
  if (r.is_dynamic) {
    collectIndirectPrimaries(r);
    for (const BaseClass &b : r.bases)
      if (!b.is_virtual && b.record->is_dynamic) {
        r.primary = b.record;
        break;
      }
    if (!r.primary && !r.virtual_bases.empty()) {
      const Record *first = nullptr;
      r.primary = findPrimaryVirtual(r, first);
      if (!r.primary)
        r.primary = first;
      r.is_primary_virtual = r.primary;
    }
  }
  std::vector<BaseObject *> direct;
  for (const BaseClass &b : r.bases)
    direct.push_back(makeObject(b.record, b.is_virtual));
  if (r.is_primary_virtual) {
    BaseObject &b = *virtual_objects.lookup(r.primary);
    b.derived = nullptr;
    indirect_primaries.insert(r.primary);
    visited.insert(r.primary);
    const uint64_t offset = layOutBase(b);
    virtual_offsets.push_back({r.primary, offset});
    addPrimaryOffsets(b, offset);
  } else if (!r.primary && r.is_dynamic) {
    // Its own pointer to a virtual table.
    align = std::max(align, is_packed ? 1u : pack ? std::min(8u, pack) : 8u);
    data_size = size = 64;
  }
  for (int pass = 0; pass != 2; ++pass)
    for (size_t i = 0; i != r.bases.size(); ++i) {
      BaseClass &b = r.bases[i];
      const bool is_primary = !r.is_primary_virtual && b.record == r.primary;
      if (b.is_virtual || is_primary != !pass)
        continue;
      b.offset = layOutBase(*direct[i]);
      addPrimaryOffsets(*direct[i], b.offset);
    }
}

void LayoutBuilder::layOutVirtualBases(const Record &c) {
  for (const BaseClass &b : c.bases) {
    if (b.is_virtual && !(c.is_primary_virtual && c.primary == b.record) && !indirect_primaries.contains(b.record)) {
      if (!visited.insert(b.record).second)
        continue;
      const BaseObject &object = *virtual_objects.lookup(b.record);
      const uint64_t offset = layOutBase(object);
      virtual_offsets.push_back({b.record, offset});
      addPrimaryOffsets(object, offset);
    }
    if (!b.record->virtual_bases.empty())
      layOutVirtualBases(*b.record);
  }
}

//===----------------------------------------------------------------------===//
// Fields
//===----------------------------------------------------------------------===//

// Chooses what an access to each bit-field reads and writes: never a byte of a field that is no bit-field. Neighbours
// share it where they can, as a load of bytes from two stores is slow.
void LayoutBuilder::setUnits() {
  constexpr uint64_t max_unit = 8;
  const uint64_t end_of_fields = std::min(r.size, r.nonvirtual_size);
  auto is_member = [&](size_t i) { return r.fields[i]->is_bit_field && r.fields[i]->bit_width; };
  auto end_byte = [&](size_t i) { return (r.fields[i]->bit_offset + r.fields[i]->bit_width + 7) / 8; };
  for (size_t i = 0; i != r.fields.size();) {
    if (!is_member(i)) {
      ++i;
      continue;
    }
    // The end of the first of its fields that share no byte with a later one, and then of more of them.
    const uint64_t begin = r.fields[i]->bit_offset / 8;
    size_t unit_end = i;
    uint64_t unit_size = 0;
    for (size_t j = i + 1;; ++j) {
      const bool is_last = r.is_union || j == r.fields.size() || !is_member(j);
      if (!is_last && r.fields[j]->bit_offset % 8)
        continue;
      size_t next = r.is_union ? r.fields.size() : j;
      while (next != r.fields.size() && r.fields[next]->is_bit_field && !r.fields[next]->bit_width)
        ++next;
      const uint64_t limit = next == r.fields.size() ? end_of_fields : r.fields[next]->bit_offset / 8;
      const uint64_t size = end_byte(j - 1) - begin;
      if (unit_end == i)
        unit_end = j, unit_size = size <= max_unit ? size : 0;
      else if (size > max_unit)
        break;
      if (size <= max_unit && begin + std::bit_ceil(size) <= limit)
        unit_end = j, unit_size = std::bit_ceil(size);
      if (is_last)
        break;
    }
    for (; i != unit_end; ++i)
      r.fields[i]->unit_offset = begin, r.fields[i]->unit_size = unit_size;
  }
}

void LayoutBuilder::layOutBitField(Field &f) {
  uint64_t offset = r.is_union ? 0 : data_size;
  const uint64_t type_align = alignOf(f.type), bits = 8 * sizeOf(f.type);
  if (f.bit_width > bits) {
    // C++: aligned like the largest integer of no more bits; what the type does not have is padding.
    const uint64_t unit = 8 * std::min<uint64_t>(std::bit_floor(f.bit_width / 8u), 8);
    f.bit_offset = alignTo(offset, unit), f.offset = f.bit_offset / 8;
    data_size = std::max(r.is_union ? data_size : 0, f.bit_offset + f.bit_width);
    size = std::max(size, data_size);
    align = std::max<uint32_t>(align, unit / 8);
    f.bit_width = bits;
    return;
  }
  uint64_t align_bits = (is_packed || f.is_packed) && f.bit_width ? 1 : 8 * type_align;
  align_bits = std::max<uint64_t>(align_bits, 8 * f.align);
  // The pragma wins over the attribute "packed".
  if (pack && f.bit_width)
    align_bits = 8 * std::min<uint64_t>(std::max<uint64_t>(type_align, f.align), pack);
  if (!f.bit_width || (!pack && (offset & (align_bits - 1)) + f.bit_width > bits))
    offset = alignTo(offset, align_bits);
  else if (f.align && (!pack || f.align <= pack))
    offset = alignTo(offset, 8 * f.align);
  f.bit_offset = offset;
  f.offset = offset / 8;
  data_size = std::max(r.is_union ? data_size : 0, offset + f.bit_width);
  size = std::max(size, data_size);
  // One without a name does not count for the alignment.
  if (f.name && align_bits >= 8)
    align = std::max<uint32_t>(align, align_bits / 8);
}

void LayoutBuilder::layOutField(Field &f) {
  const Record *c = f.type->isRecord() ? f.type->record : nullptr;
  const bool is_empty_object = f.is_no_unique_address && c && c->is_empty;
  const bool packed = f.is_packed || (is_packed && (!c || c->is_pod || c->is_packed || target.isMacOS()));
  uint64_t field_align = std::max<uint64_t>(packed ? 1 : alignOf(f.type), f.align);
  if (pack)
    field_align = std::min<uint64_t>(field_align, pack);
  const uint64_t end = (data_size + 7) / 8;
  uint64_t offset = r.is_union || is_empty_object ? 0 : alignTo(end, field_align);
  if (!r.is_union)
    while (!placeEmpty(f.is_no_unique_address, [&](auto fn) { return visitEmptyField(f, offset, fn); }))
      offset = !offset && end ? alignTo(end, field_align) : offset + field_align;
  f.offset = offset;
  f.bit_offset = 8 * offset;
  const uint64_t field_size = f.type->isArray() && f.type->is_unbounded ? 0 : sizeOf(f.type);
  if (field_size > max_bits / 8) {
    size = max_bits + 1;
    return;
  }
  // What follows may use the padding at its end.
  const uint64_t used = f.is_no_unique_address && c ? std::max(c->nonvirtual_size, c->data_size) : field_size;
  // A bit-field after it begins a new byte in any case.
  if (is_empty_object)
    data_size = 8 * end;
  else
    data_size = std::max(r.is_union ? data_size : 0, 8 * (offset + used));
  size = std::max(size, is_empty_object ? 8 * (offset + field_size) : data_size);
  padded_size = std::max(padded_size, 8 * (offset + field_size));
  align = std::max<uint32_t>(align, field_align);
}

bool LayoutBuilder::run(bool is_cxx) {
  if (is_cxx) {
    r.largest_empty = 0;
    for (const BaseClass &b : r.bases)
      r.largest_empty = std::max(r.largest_empty, b.record->largest_empty);
    for (const Field *f : r.fields) {
      QualType type = f->type;
      while (type->isArray())
        type = type.element();
      if (type->isRecord())
        r.largest_empty = std::max(r.largest_empty, type->record->largest_empty);
    }
    layOutBases();
    fields_begin = (data_size + 7) / 8;
  }
  for (Field *f : r.fields) {
    f->is_bit_field ? layOutBitField(*f) : layOutField(*f);
    if (size > max_bits)
      return false;
  }
  r.nonvirtual_size = (size + 7) / 8;
  r.nonvirtual_align = align;
  if (!r.virtual_bases.empty()) {
    layOutVirtualBases(r);
    for (auto [base, offset] : virtual_offsets)
      for (VirtualBase &b : r.virtual_bases)
        if (b.record == base)
          b.offset = offset;
    for (BaseClass &b : r.bases)
      if (b.is_virtual)
        for (const VirtualBase &v : r.virtual_bases)
          if (v.record == b.record)
            b.offset = v.offset;
  }
  r.align = align;
  r.data_size = (data_size + 7) / 8;
  r.size = alignTo((std::max(size, padded_size) + 7) / 8, align);
  if (is_cxx && !r.size && r.is_empty)
    r.size = align;
  if (!is_cxx || (!target.isMacOS() && r.is_pod))
    r.data_size = r.nonvirtual_size = r.size;
  if (r.is_empty)
    r.largest_empty = r.size;
  setUnits();
  return true;
}

bool layOut(Record &r, uint32_t align, bool is_packed, uint32_t pack, bool is_cxx, const Triple &target) {
  r.is_packed = is_packed;
  return LayoutBuilder(r, align, is_packed, pack, target).run(is_cxx);
}

bool hasMemberPointer(QualType t) {
  t = elementOf(t);
  if (t->kind == TypeKind::Atomic)
    return hasMemberPointer(t.element());
  if (t->isMemberPointer())
    return !isMethodPointer(t);
  if (!t->isRecord())
    return false;
  return std::any_of(t->record->fields.begin(), t->record->fields.end(),
                     [](const hir::Field *f) { return hasMemberPointer(f->type); }) ||
         std::any_of(t->record->bases.begin(), t->record->bases.end(),
                     [](const BaseClass &b) { return hasMemberPointer(b.record->type); });
}

void markValueBits(QualType t, uint64_t at, std::span<uint8_t> bits, bool is_base) {
  auto mark = [&](uint64_t size) { std::fill_n(bits.begin() + at, size, 0xff); };
  auto mark_bits = [&](uint64_t begin, uint64_t n) {
    for (uint64_t i = begin; i != begin + n; ++i)
      bits[at + i / 8] |= 1 << i % 8;
  };
  switch (t->kind) {
  case TypeKind::Atomic:
    return markValueBits(t.element(), at, bits);
  case TypeKind::LongDouble:
    return mark(10);
  case TypeKind::Vector:
    return t.element()->isBool() ? mark_bits(0, t->count) : mark(t->count * sizeOf(t.element()));
  case TypeKind::Complex:
  case TypeKind::Array: {
    const uint64_t size = sizeOf(t.element());
    for (uint64_t i = 0, count = t->isArray() ? t->count : 2; i != count; ++i)
      markValueBits(t.element(), at + i * size, bits);
    return;
  }
  case TypeKind::Record: {
    const Record &r = *t->record;
    if (r.is_dynamic)
      mark(8);
    for (const BaseClass &b : r.bases)
      if (!b.is_virtual)
        markValueBits(b.record->type, at + b.offset, bits, true);
    if (!is_base)
      for (const VirtualBase &b : r.virtual_bases)
        markValueBits(b.record->type, at + b.offset, bits, true);
    for (const hir::Field *f : r.fields)
      if (!f->is_bit_field)
        markValueBits(f->type, at + f->offset, bits);
      else if (f->name)
        mark_bits(f->bit_offset, std::min<uint64_t>(f->bit_width, 8 * sizeOf(f->type)));
    return;
  }
  default:
    return mark(sizeOf(t));
  }
}

void forEachMemberPointer(QualType t, uint64_t at, const std::function<void(uint64_t)> &fn) {
  if (!hasMemberPointer(t))
    return;
  if (t->kind == TypeKind::Atomic) {
    forEachMemberPointer(t.element(), at, fn);
  } else if (t->isArray()) {
    const uint64_t size = sizeOf(t.element());
    for (uint64_t i = 0; i != t->count; ++i)
      forEachMemberPointer(t.element(), at + i * size, fn);
  } else if (t->isRecord()) {
    const Record &r = *t->record;
    for (const BaseClass &b : r.bases)
      if (!b.is_virtual)
        forEachMemberPointer(b.record->type, at + b.offset, fn);
    for (const VirtualBase &b : r.virtual_bases)
      forEachMemberPointer(b.record->type, at + b.offset, fn);
    for (const hir::Field *f : r.fields) {
      forEachMemberPointer(f->type, at + f->offset, fn);
      if (r.is_union)
        return;
    }
  } else {
    fn(at);
  }
}

static const Field *fieldIn(const Record &r, int64_t offset, const Type *type) {
  for (const Field *f : r.fields)
    if (f->is_anonymous) {
      if (const Field *found = fieldIn(*f->type->record, offset - int64_t(f->offset), type))
        return found;
    } else if (!f->is_bit_field && int64_t(f->offset) == offset && f->type->canonical == type) {
      return f;
    }
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual)
      if (const Field *found = fieldIn(*b.record, offset - int64_t(b.offset), type))
        return found;
  return nullptr;
}

const Field *fieldAt(QualType pointer, int64_t offset) {
  return fieldIn(*pointer->params[0]->record, offset, pointer.element()->canonical);
}

const Field *anonymousMember(const Record &r) {
  if (r.name || !r.scope || r.scope->kind != DeclScope::Class)
    return nullptr;
  const std::span<Field *const> fields = as<Record>(r.scope->owner)->fields;
  const auto it = std::ranges::find_if(fields, [&](const Field *f) { return f->is_anonymous && f->type->record == &r; });
  return it == fields.end() ? nullptr : *it;
}

std::pair<const Record *, uint64_t> memberClass(const Field &f) {
  const Record *r = as<Record>(f.scope->owner);
  uint64_t offset = f.offset;
  while (const Field *const m = anonymousMember(*r))
    offset += m->offset, r = as<Record>(m->scope->owner);
  return {r, offset};
}

unsigned findBasePath(const Record &from, const Record &to, SmallVector<uint32_t> &path) {
  SmallVector<uint32_t> current;
  SmallVector<const Record *> virtual_ends;
  unsigned count = 0;
  auto visit = [&](auto &self, const Record &r, const Record *last_virtual, size_t since_virtual) -> void {
    if (&r == &to) {
      // The same virtual base over two ways is one object.
      if (last_virtual && since_virtual == current.size()) {
        if (std::find(virtual_ends.begin(), virtual_ends.end(), last_virtual) != virtual_ends.end())
          return;
        virtual_ends.push_back(last_virtual);
      }
      if (!count++)
        path = current;
      return;
    }
    for (uint32_t i = 0; i != r.bases.size(); ++i) {
      const BaseClass &b = r.bases[i];
      if (b.is_virtual && std::find(virtual_ends.begin(), virtual_ends.end(), b.record) != virtual_ends.end())
        continue;
      current.push_back(i);
      const size_t found = count;
      self(self, *b.record, b.is_virtual ? b.record : last_virtual, b.is_virtual ? current.size() : since_virtual);
      current.pop_back();
      if (b.is_virtual && count != found)
        virtual_ends.push_back(b.record);
    }
  };
  visit(visit, from, nullptr, 0);
  return std::min(count, 2u);
}
} // namespace lamvil::hir
