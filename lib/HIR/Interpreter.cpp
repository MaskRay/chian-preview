//===- Interpreter.cpp - Runs a program in the compiler -------------------===//
#include "HIR/Interpreter.h"
#include "HIR/Layout.h"
#include <algorithm>

using namespace lamvil;
using namespace lamvil::hir;

using Int = unsigned __int128;

constexpr uint32_t max_depth = 512;
constexpr uint64_t max_object = 1 << 28;

// One run of a program, from which nothing stays but the values of variables.
class Interpreter::Evaluation {
  Interpreter &i;
  Frame *outer;
  size_t num_own;
  uint32_t num_steps, num_heap;
  bool is_beyond_rules, asks_if_constant, is_folding, is_gnu_folding, is_in_pointer;

public:
  Evaluation(Interpreter &i, Frame &frame)
      : i(i), outer(std::exchange(i.frame, &frame)), num_own(i.own.size()), num_steps(std::exchange(i.num_steps, 0)),
        num_heap(std::exchange(i.num_heap, 0)), is_beyond_rules(std::exchange(i.is_beyond_rules, false)),
        asks_if_constant(std::exchange(i.asks_if_constant, false)), is_folding(i.is_folding),
        is_gnu_folding(i.is_gnu_folding), is_in_pointer(std::exchange(i.is_in_pointer, false)) {
    if (!outer)
      i.forgetProvisional();
  }
  ~Evaluation() {
    i.frame = outer, i.own.resize(num_own), i.num_steps = num_steps, i.num_heap = num_heap;
    i.has_asked_if_constant = i.asks_if_constant;
    i.is_beyond_rules = is_beyond_rules, i.asks_if_constant = asks_if_constant;
    i.is_folding = is_folding, i.is_gnu_folding = is_gnu_folding, i.is_in_pointer = is_in_pointer;
  }
};

bool Interpreter::fail(SourceLoc loc, std::string message) {
  if (reason.empty()) {
    reason = std::move(message), reason_loc = loc;
    reason_calls.clear();
    for (const Frame *f = frame; f && f->function; f = f->caller)
      reason_calls.push({f->function, f->loc});
  }
  return false;
}

bool Interpreter::step(SourceLoc loc) {
  return ++num_steps != max_steps || fail(loc, "the evaluation has too many steps");
}

//===----------------------------------------------------------------------===//
// Objects
//===----------------------------------------------------------------------===//

ConstantObject::ConstantObject(Kind kind, uint64_t size) : kind(kind), size(size) {
  if (size)
    allocate();
}

void ConstantObject::allocate() {
  storage = std::make_unique<uint8_t[]>(2 * size);
  bytes = storage.get(), is_set = bytes + size;
}

std::vector<ConstantObject::Relocation>::iterator ConstantObject::firstFrom(uint64_t offset) {
  return std::lower_bound(relocations.begin(), relocations.end(), offset,
                          [](const Relocation &r, uint64_t offset) { return r.offset < offset; });
}

std::vector<ActiveMember>::iterator ConstantObject::firstActiveFrom(uint64_t offset) {
  return std::lower_bound(active_members.begin(), active_members.end(), offset,
                          [](const ActiveMember &m, uint64_t offset) { return m.offset < offset; });
}

const Field *ConstantObject::activeMember(uint64_t offset, const Record &r) {
  for (auto m = firstActiveFrom(offset); m != active_members.end() && m->offset == offset; ++m)
    if (m->record == &r)
      return m->field;
  return nullptr;
}

void ConstantObject::setActive(uint64_t offset, const Record &r, const Field &field) {
  auto m = firstActiveFrom(offset);
  for (; m != active_members.end() && m->offset == offset; ++m)
    if (m->record == &r) {
      if (std::exchange(m->field, &field) != &field) {
        // Those in the member that was active are gone, those around the union and in `field` stay.
        const auto last = firstActiveFrom(offset + r.size);
        active_members.erase(std::remove_if(firstActiveFrom(offset), last,
                                            [&](const ActiveMember &m) {
                                              return m.record != &r && !mayHaveObject(m.record->type, 0, r) &&
                                                     !mayHaveObject(field.type, m.offset - offset, *m.record);
                                            }),
                             last);
      }
      return;
    }
  active_members.insert(m, {offset, &r, &field});
  max_union_size = std::max(max_union_size, r.size);
}

void ConstantObject::forgetActive(uint64_t offset, uint64_t size) {
  const auto last = firstActiveFrom(offset + size);
  active_members.erase(std::remove_if(firstActiveFrom(offset - std::min(offset, max_union_size)), last,
                                      [&](const ActiveMember &m) { return offset < m.offset + m.record->size; }),
                       last);
}

ConstantObject *Interpreter::create(ConstantObject::Kind kind, uint64_t size) {
  if (size > max_object) {
    fail(0, "an object is too large");
    size = 0;
  }
  own.push_back(std::make_unique<ConstantObject>(kind, size));
  return own.back().get();
}

ConstantObject &Interpreter::functionObject(const Function &f) {
  std::unique_ptr<ConstantObject> &o = shared[&f];
  if (!o) {
    o = std::make_unique<ConstantObject>(ConstantObject::Function);
    o->is_own = false, o->decl = &f;
  }
  return *o;
}

ConstantObject &Interpreter::stringObject(const StringLiteral &s) {
  std::unique_ptr<ConstantObject> &o = shared[s.bytes.data()];
  if (!o) {
    o = std::make_unique<ConstantObject>(ConstantObject::String, s.bytes.size());
    o->is_own = false, o->literal = s;
    std::copy(s.bytes.begin(), s.bytes.end(), o->bytes);
    std::fill_n(o->is_set, o->size, 1);
  }
  return *o;
}

void Interpreter::forgetProvisional() {
  for (ConstantObject *const o : provisional)
    o->state = ConstantObject::Unknown;
  provisional.clear(), lacks_layout = false;
}

ConstantObject &Interpreter::variableObject(const Variable &v) {
  if (!frame)
    forgetProvisional();
  std::unique_ptr<ConstantObject> &o = shared[&v];
  if (!o) {
    o = std::make_unique<ConstantObject>(ConstantObject::Variable);
    o->is_own = false, o->decl = &v, o->type = o->mutable_in = v.type;
    o->state = ConstantObject::Unknown;
  }
  // The type may be completed after something names the variable.
  if (!o->size && isComplete(v.type) && !isVariable(v.type))
    o->size = std::max(sizeOf(v.type), v.flexible_end());
  return *o;
}

bool Interpreter::beginEvaluation(ConstantObject &o, SourceLoc loc) {
  if (o.size > max_object) {
    o.state = ConstantObject::Failed;
    return fail(loc, "an object is too large");
  }
  // An evaluation before this one can have left a value.
  if (o.bytes)
    std::fill_n(o.bytes, 2 * o.size, 0), o.relocations.clear(), o.active_members.clear(), o.max_union_size = 0;
  else
    o.allocate();
  o.state = ConstantObject::Evaluating;
  return true;
}

uint64_t Interpreter::sizeOfForeign(QualType type) const {
  return !type->isFunction() && isComplete(type) && !isVariable(type) ? sizeOf(type) : 0;
}

// Of another object each time.
ConstantValue Interpreter::foreignAddress(QualType pointer) {
  ConstantObject *const o = create(ConstantObject::Foreign, 0);
  o->size = sizeOfForeign(pointer.element());
  return {.kind = ConstantValue::Address, .object = o};
}

// What the variable at `p` denotes, if it is a reference or "this" of code that does not run now. Otherwise null.
ConstantObject *Interpreter::foreignObject(const Place &p, SourceLoc loc) {
  ConstantObject &o = *p.object;
  if (o.kind != ConstantObject::Variable || o.is_own || o.state == ConstantObject::Known || p.offset)
    return nullptr;
  const auto &v = as<Variable>(*o.decl);
  if (v.is_constexpr || !(has_foreign || has_foreign_this) ||
      !(v.type->isReference() ? has_foreign : v.name && v.name->name == "this"))
    return nullptr;
  if (o.state == ConstantObject::Evaluating || (o.state == ConstantObject::Unknown && evaluateVariable(o, loc)))
    return nullptr;
  reason.clear();
  std::unique_ptr<ConstantObject> &object = foreign[&v];
  if (!object) {
    object = std::make_unique<ConstantObject>(ConstantObject::Foreign);
    object->size = sizeOfForeign(v.type.element());
  }
  return object.get();
}

// What a pointer to a virtual table points to: that of the part `base` of an object of the class `r`.
ConstantObject &Interpreter::tableObject(const Record &r, Subobject base) {
  std::unique_ptr<ConstantObject> &o = tables[{&r, base.offset}];
  if (!o) {
    o = std::make_unique<ConstantObject>(ConstantObject::VTable);
    o->is_own = false, o->table = {&r, base.offset}, o->complete = {&r, 0}, o->place = base.offset;
  }
  return *o;
}

ConstantObject &Interpreter::typeInfoObject(QualType type) {
  std::unique_ptr<ConstantObject> &o = shared[type->canonical];
  if (!o) {
    o = std::make_unique<ConstantObject>(ConstantObject::TypeInfo);
    o->is_own = false, o->type = type;
  }
  return *o;
}

ConstantValue Interpreter::pointerTo(const Place &p) {
  return {.kind = ConstantValue::Address, .bits = Int(__int128(p.offset)), .object = p.object};
}

bool Interpreter::pointee(const ConstantValue &v, Place &out, SourceLoc loc) {
  if (v.kind != ConstantValue::Address || !v.object)
    return fail(loc, v.bits ? "use of an address that is a number" : "dereferencing a null pointer");
  out = {v.object, int64_t(v.bits)};
  return true;
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// Whether constant expressions may read a variable that they do not create.
bool Interpreter::isUsable(const Variable &v) const {
  if (v.type->isReference() || (v.is_constexpr && !v.type.isVolatile()))
    return true;
  QualType element = v.type;
  while (element->isArray())
    element = element.element();
  if (!element.isConst() || element.isVolatile() || v.attrs.weak)
    return false;
  // const P &p = {1};  p.x is a constant, whatever the type of the temporary is.
  return v.is_temporary || is_folding || is_gnu_folding || (reads_const && v.type->isInteger());
}

bool Interpreter::isInObject(const Place &p, QualType type) {
  const ConstantObject &o = *p.object;
  return o.kind == ConstantObject::Foreign || (p.offset >= 0 && (!o.size || uint64_t(p.offset) < o.size)) ||
         !sizeOf(type);
}

// Whether `fn` holds for a base class subobject of an object of the class; `fn` gets its class and offset.
// `is_base`: the object is itself a base, so that its virtual bases belong to the complete object.
template <class Fn> static bool anyBase(const Record &r, bool is_base, Fn fn) {
  return std::ranges::any_of(r.bases, [&](const BaseClass &b) { return !b.is_virtual && fn(*b.record, b.offset); }) ||
         (!is_base &&
          std::ranges::any_of(r.virtual_bases, [&](const VirtualBase &b) { return fn(*b.record, b.offset); }));
}

// Whether the bytes [begin, end) of an object of type `t` overlap a mutable member. For an array, the bytes can be in
// several elements. `bit_field`: the member that is accessed, which can share bytes with mutable ones, or null.
static bool overlapsMutable(QualType t, uint64_t begin, uint64_t end, const Field *bit_field, bool is_base = false) {
  while (t->isArray())
    t = t.element();
  if (!t->isRecord() || !t->record->has_mutable_field)
    return false;
  if (const uint64_t size = sizeOf(t); end - begin < size)
    end -= begin - begin % size, begin %= size;
  else
    begin = 0, end = size;
  auto has_it = [&](uint64_t first, uint64_t last, QualType part, bool is_mutable, bool is_base = false) {
    const uint64_t from = std::max(begin, first), to = std::min(end, last);
    return from < to && (is_mutable || overlapsMutable(part, from - first, to - first, bit_field, is_base));
  };
  const Record &r = *t->record;
  return anyBase(r, is_base,
                 [&](const Record &b, uint64_t offset) {
                   return has_it(offset, offset + std::min(b.data_size, b.nonvirtual_size), b.type, false, true);
                 }) ||
         std::ranges::any_of(r.fields, [&](const Field *f) {
           return f->is_bit_field
                      ? (!bit_field || f == bit_field) &&
                            has_it(f->bit_offset / 8, (f->bit_offset + f->bit_width + 7) / 8, f->type, f->is_mutable)
                      : has_it(f->offset, f->offset + sizeOf(f->type), f->type, f->is_mutable);
         });
}

// The object may be read or written if it returns true.
bool Interpreter::access(const Place &p, uint64_t size, bool is_write, SourceLoc loc) {
  ConstantObject &o = *p.object;
  if (o.kind == ConstantObject::Function || o.kind == ConstantObject::VTable || o.kind == ConstantObject::TypeInfo)
    return fail(loc, "access to something that is no object");
  if (o.kind == ConstantObject::Foreign)
    return fail(loc, "access to an object that is not known");
  if (!o.is_alive)
    return fail(loc, "access to an object outside its lifetime");
  if (o.state != ConstantObject::Evaluating && o.state != ConstantObject::Known) {
    if (is_write)
      return fail(loc, "modification of an object that is no part of the evaluation");
    if (!mayEvaluate(o) || !evaluateVariable(o, loc))
      return fail(loc, "read of a variable that is no constant");
  } else if (!o.is_own && o.kind == ConstantObject::Variable && o.state == ConstantObject::Known) {
    const auto &v = as<Variable>(*o.decl);
    if (is_write)
      return fail(loc, "modification of an object that is no part of the evaluation");
    if (!isUsable(v))
      return fail(loc, "read of a variable that is no constant");
  } else if (is_write && o.kind == ConstantObject::String) {
    return fail(loc, "modification of a string literal");
  }
  if (!o.is_own && o.kind == ConstantObject::Variable && o.state == ConstantObject::Known) {
    const auto &v = as<Variable>(*o.decl);
    // const double d = 6.5;  int i = d;
    const bool is_beyond = (is_folding || is_gnu_folding) && !v.is_constexpr && !v.is_temporary &&
                           !v.type->isReference() && !v.type->isInteger();
    if ((o.is_folded || is_beyond) &&
        !(is_gnu_folding ? foldBeyondRules(loc) : failIfStrict(loc, "read of a variable that is no constant")))
      return false;
  }
  if (p.offset < 0 || uint64_t(p.offset) > o.size || size > o.size - uint64_t(p.offset))
    return fail(loc, "access outside of the bounds of an object");
  if (o.mutable_in && o.state != ConstantObject::Evaluating &&
      overlapsMutable(o.mutable_in, uint64_t(p.offset), uint64_t(p.offset) + size, p.bit_field))
    return fail(loc, "access to a mutable member");
  return true;
}

// The bytes of a value; the others are padding.
static uint64_t bytesOf(QualType t) { return t->kind == TypeKind::LongDouble ? 10 : sizeOf(t); }

static Int readBytes(const uint8_t *p, uint64_t size) {
  Int v = 0;
  memcpy(&v, p, size);
  return v;
}

bool hir::mayHaveNumber(QualType whole, uint64_t at, QualType type) {
  if (whole->isReference() || !isComplete(whole))
    return true;
  if (at >= sizeOf(whole))
    return false;
  while (whole->isArray()) {
    whole = whole.element();
    at %= std::max<uint64_t>(sizeOf(whole), 1);
  }
  if (!whole->isRecord())
    return !whole->isScalar() || (!at && sizeOf(whole) == sizeOf(type) && whole->isFloat() == type->isFloat());
  const Record &r = *whole->record;
  auto has_it = [&](uint64_t offset, QualType part) { return at >= offset && mayHaveNumber(part, at - offset, type); };
  return std::ranges::any_of(r.fields, [&](const Field *f) { return f->is_bit_field || has_it(f->offset, f->type); }) ||
         anyBase(r, false, [&](const Record &b, uint64_t offset) { return has_it(offset, b.type); });
}

// Whether the bytes of a number are in a member of a union, and not in the active one.
static bool isInactive(ConstantObject &o, uint64_t offset, QualType type) {
  if (o.active_members.empty() || !type->isScalar())
    return false;
  const auto end = o.firstActiveFrom(offset + 1);
  return std::any_of(o.firstActiveFrom(offset - std::min(offset, o.max_union_size)), end, [&](const auto &m) {
    const uint64_t at = offset - m.offset;
    // Other objects can be in the padding at the end.
    return at < m.record->data_size && !m.field->is_bit_field && !mayHaveNumber(m.field->type, at, type) &&
           mayHaveNumber(m.record->type, at, type);
  });
}

bool Interpreter::load(const Place &p, QualType type, ConstantValue &out, SourceLoc loc) {
  if (p.is_inactive)
    return fail(loc, "read of a member of a union that is not active");
  if (type->kind == TypeKind::Atomic)
    type = type.element();
  if (type->kind == TypeKind::NullPtr) {
    out = {};
    return true;
  }
  if (type.isVolatile())
    return fail(loc, "read of a volatile object");
  if (type->isVector() || type->isVoid() || type->isAggregate())
    return fail(loc, "read of an object of this type");
  ConstantObject &o = *p.object;
  if (p.bit_field) {
    const Field &f = *p.bit_field;
    const uint64_t begin = f.bit_offset / 8, end = (f.bit_offset + f.bit_width + 7) / 8;
    const Place unit{p.object, p.offset + int64_t(begin), p.bit_field};
    if (!access(unit, end - begin, false, loc))
      return false;
    if (std::find(&o.is_set[unit.offset], &o.is_set[unit.offset] + (end - begin), 0) !=
        &o.is_set[unit.offset] + (end - begin))
      return fail(loc, "read of an object without a value");
    // It can cover 17 bytes.
    Int v = 0;
    for (uint32_t b = 0; b != f.bit_width; ++b) {
      const uint64_t at = 8 * uint64_t(p.offset) + f.bit_offset + b;
      v |= Int(o.bytes[at / 8] >> at % 8 & 1) << b;
    }
    if (isSigned(type) && f.bit_width && f.bit_width < 128 && v >> (f.bit_width - 1) & 1)
      v |= ~Int(0) << f.bit_width;
    out = {.bits = wrap(v, type)};
    return true;
  }
  const QualType element = type->isComplex() ? type.element() : type;
  const uint64_t size = sizeOf(type), part = bytesOf(element);
  if (!access(p, size, false, loc))
    return false;
  if (isInactive(o, uint64_t(p.offset), type) && !failIfStrict(loc, "read of a member of a union that is not active"))
    return false;
  const uint8_t *bytes = o.bytes + p.offset, *is_set = o.is_set + p.offset;
  if (std::find(is_set, is_set + part, 0) != is_set + part)
    return fail(loc, "read of an object without a value");
  if (auto r = o.firstFrom(p.offset < 8 ? 0 : p.offset - 7);
      r != o.relocations.end() && r->offset < uint64_t(p.offset) + size) {
    if (size != 8 || r->offset != uint64_t(p.offset) || element->isFloat())
      return fail(loc, "read of a part of an address");
    out = {.kind = ConstantValue::Address, .bits = Int(__int128(int64_t(readBytes(bytes, 8)))), .object = r->base};
    return true;
  }
  auto read_part = [&](const uint8_t *from) {
    const Int v = readBytes(from, part);
    return element->isInteger() ? wrap(v, element) : v;
  };
  out = {.kind = element->isFloat() ? ConstantValue::Float : ConstantValue::Int, .bits = read_part(bytes)};
  if (type->isComplex())
    out.kind = ConstantValue::Complex, out.imaginary = read_part(bytes + sizeOf(element));
  return true;
}

bool Interpreter::read(ConstantObject &o, uint64_t offset, QualType type, ConstantValue &out) {
  return readObject({&o, int64_t(offset)}, type, out);
}

// From outside of an evaluation: what a variable has at the start may be read although it can change later.
bool Interpreter::readObject(const Place &p, QualType type, ConstantValue &out) {
  reason.clear();
  const bool was_own = std::exchange(p.object->is_own, true);
  const QualType mutable_in = std::exchange(p.object->mutable_in, QualType());
  const bool is_known = load(p, type.unqualified(), out, 0);
  p.object->is_own = was_own, p.object->mutable_in = mutable_in;
  return is_known;
}

bool Interpreter::readField(ConstantObject &o, uint64_t offset, const Field &field, ConstantValue &out) {
  return readObject({&o, int64_t(offset), &field}, field.type, out);
}

// `base`: null for a number.
static void setRelocation(ConstantObject &o, uint64_t offset, uint64_t size, ConstantObject *base) {
  if (!o.relocations.empty() || base) {
    auto first = o.firstFrom(offset < 8 ? 0 : offset - 7), last = first;
    while (last != o.relocations.end() && last->offset < offset + size)
      ++last;
    first = o.relocations.erase(first, last);
    if (base)
      o.relocations.insert(first, {offset, base});
  }
}

bool Interpreter::store(const Place &p, QualType type, const ConstantValue &v, SourceLoc loc) {
  if (type->kind == TypeKind::Atomic)
    type = type.element();
  ConstantObject &o = *p.object;
  if (p.bit_field) {
    const Field &f = *p.bit_field;
    if (v.kind != ConstantValue::Int)
      return fail(loc, "a value for a bit-field that is no number");
    const uint64_t begin = f.bit_offset / 8, end = (f.bit_offset + f.bit_width + 7) / 8;
    if (!access({p.object, p.offset + int64_t(begin)}, end - begin, true, loc))
      return false;
    for (uint32_t b = 0; b != f.bit_width; ++b) {
      const uint64_t at = 8 * uint64_t(p.offset) + f.bit_offset + b;
      o.bytes[at / 8] = (o.bytes[at / 8] & ~(1 << at % 8)) | (v.bits >> b & 1) << at % 8;
      o.is_set[at / 8] = 1;
    }
    return true;
  }
  if (type->isVector() || type->isVoid() || type->isAggregate())
    return fail(loc, "a value of this type");
  const uint64_t size = sizeOf(type);
  if (!access(p, size, true, loc))
    return false;
  if (v.kind == ConstantValue::Address && size != 8)
    return fail(loc, "an address as a number");
  setRelocation(o, p.offset, size, v.kind == ConstantValue::Address ? v.object : nullptr);
  const uint64_t part = type->isComplex() ? size / 2 : size;
  memcpy(o.bytes + p.offset, &v.bits, std::min<uint64_t>(part, 16));
  if (type->isComplex())
    memcpy(o.bytes + p.offset + part, &v.imaginary, part);
  std::fill_n(o.is_set + p.offset, size, 1);
  return true;
}

bool Interpreter::copyBytes(const Place &to, const Place &from, uint64_t size, SourceLoc loc) {
  if (!size)
    return true;
  if (!access(from, size, false, loc) || !access(to, size, true, loc))
    return false;
  ConstantObject &a = *to.object, &b = *from.object;
  std::vector<ConstantObject::Relocation> moved;
  for (auto r = b.firstFrom(from.offset); r != b.relocations.end() && r->offset + 8 <= uint64_t(from.offset) + size;
       ++r)
    moved.push_back({r->offset - uint64_t(from.offset) + uint64_t(to.offset), r->base});
  memmove(a.bytes + to.offset, b.bytes + from.offset, size);
  memmove(a.is_set + to.offset, b.is_set + from.offset, size);
  a.forgetActive(to.offset, size);
  setRelocation(a, to.offset, size, nullptr);
  a.relocations.insert(a.firstFrom(to.offset), moved.begin(), moved.end());
  return true;
}

// Whether objects of the type have no value: a class with only such members.
static bool hasNoValue(QualType type) {
  type = elementOf(type);
  if (!type->isRecord() || type->record->is_union || type->record->is_dynamic)
    return false;
  const Record &r = *type->record;
  return std::ranges::all_of(r.bases, [](const BaseClass &b) { return hasNoValue(b.record->type); }) &&
         std::ranges::all_of(r.fields, [](const Field *f) { return hasNoValue(f->type); });
}

uint64_t hir::copiedSize(QualType type) {
  if (type->isRecord())
    return hasNoValue(type) ? 0 : type->record->data_size;
  return sizeOf(type);
}

// Whether an object of the class is at the beginning of one of the type.
static bool beginsWith(QualType type, const Record &r) {
  type = elementOf(type);
  if (!type->isRecord())
    return false;
  const Record &whole = *type->record;
  auto has_it = [&](const auto &part, QualType t) { return !part.offset && beginsWith(t, r); };
  return &whole == &r ||
         std::any_of(whole.bases.begin(), whole.bases.end(), [&](auto &b) { return has_it(b, b.record->type); }) ||
         std::any_of(whole.fields.begin(), whole.fields.end(), [&](auto *f) { return has_it(*f, f->type); });
}

// Whether all parts of an object of the type have a value, or with `is_copied`, whether a copy reads only those that
// do.
static bool hasValue(ConstantObject &o, uint64_t offset, QualType type, bool is_base = false, bool is_copied = false) {
  const uint64_t size = is_base ? type->record->nonvirtual_size : sizeOf(type);
  if (!size || offset + size > o.size || !memchr(o.is_set + offset, 0, size))
    return true;
  if (type->isArray()) {
    const uint64_t step = sizeOf(type.element());
    for (uint64_t at = 0; at < size; at += step)
      if (!hasValue(o, offset + at, type.element(), false, is_copied))
        return false;
    return true;
  }
  if (type->isVector())
    return !memchr(o.is_set + offset, 0,
                   type.element()->isBool() ? (type->count + 7) / 8 : type->count * sizeOf(type.element()));
  // [basic.indet]/2: a copy of an unsigned char or std::byte without a value has none either.
  if (is_copied && type->isInteger() && sizeOf(type) == 1 && !isSigned(type) && !type->isBool())
    return true;
  if (!type->isRecord())
    return !memchr(o.is_set + offset, 0, bytesOf(type->isComplex() ? type.element() : type));
  const Record &r = *type->record;
  if (r.is_union) {
    const Field *const f = o.activeMember(offset, r);
    return !f || f->is_bit_field || hasValue(o, offset, f->type, false, is_copied);
  }
  return !anyBase(r, is_base, [&](const Record &b, uint64_t at) {
    return !hasValue(o, offset + at, b.type, /*is_base=*/true, is_copied);
  }) && std::ranges::all_of(r.fields, [&](const Field *f) {
    return !f->is_bit_field ? hasValue(o, offset + f->offset, f->type, false, is_copied) || hasNoValue(f->type)
                            : !f->name || o.is_set[offset + f->bit_offset / 8];
  });
}

bool Interpreter::copyObject(const Place &to, const Place &from, QualType type, SourceLoc loc) {
  if (from.is_inactive)
    return fail(loc, "read of a member of a union that is not active");
  const uint64_t size = copiedSize(type), begin = uint64_t(from.offset);
  // This evaluates a variable, before which it has no active members.
  if (size && !access(from, size, false, loc))
    return false;
  if (size && type->isRecord() && !hasValue(*from.object, begin, type, /*is_base=*/true, /*is_copied=*/true))
    return fail(loc, "copy of an object with a member without a value");
  std::vector<ActiveMember> copied;
  const auto end = from.object->firstActiveFrom(begin + size);
  for (auto m = from.object->firstActiveFrom(begin); m != end; ++m)
    // At the same offset there can also be a union around the object.
    if (m->offset != begin || beginsWith(type, *m->record))
      copied.push_back({m->offset - begin + uint64_t(to.offset), m->record, m->field});
  if (!copyBytes(to, from, size, loc))
    return false;
  ConstantObject &o = *to.object;
  o.active_members.insert(o.firstActiveFrom(uint64_t(to.offset)), copied.begin(), copied.end());
  if (!copied.empty())
    o.max_union_size = std::max(o.max_union_size, from.object->max_union_size);
  return true;
}

// After a value was given to the object that the expression names: the members of unions on the way to it are active.
bool Interpreter::activate(NodeId id, Place &p, bool is_assignment) {
  p.is_inactive = false;
  int64_t at = p.offset;
  Node n = node(id);
  for (; n.is(NodeKind::Member) || n.is(NodeKind::ToBase); n = node(n.a)) {
    const Record &r = *typeOf(n.a)->record;
    if (n.is(NodeKind::ToBase)) {
      if (r.bases[uint32_t(n.b)].is_virtual)
        return true;
      at -= int64_t(r.bases[uint32_t(n.b)].offset);
      continue;
    }
    const auto &field = as<Field>(*n.decl);
    at -= field.is_bit_field ? 0 : int64_t(field.offset);
    if (!r.is_union)
      continue;
    // [class.union.general]/5: an assignment only begins the lifetime of a class if its default constructor is trivial.
    const QualType type = elementOf(field.type);
    const Field *const active = p.object->activeMember(uint64_t(at), r);
    if (is_assignment && active && active != &field && type->isRecord() &&
        !(type->record->trivial_members & bitOf(SpecialMember::DefaultConstructor)))
      return fail(n.loc, "assignment to a member of a union that is not active");
    p.object->setActive(uint64_t(at), r, field);
  }
  // The array can be a member of a union, too.
  if (n.is(NodeKind::Deref) && node(n.a).is(NodeKind::PointerAdd) && node(node(n.a).a).is(NodeKind::Decay))
    p.object->forgetActive(uint64_t(p.offset), 1);
  return true;
}

bool hir::mayHaveObject(QualType whole, uint64_t at, const Record &r) {
  while (whole->isArray()) {
    whole = whole.element();
    at %= std::max<uint64_t>(sizeOf(whole), 1);
  }
  if (!whole->isRecord())
    return false;
  auto has_it = [&](uint64_t offset, QualType part) {
    return at >= offset && at <= offset + sizeOf(part) && mayHaveObject(part, at - offset, r);
  };
  return (!at && whole->record == &r) ||
         anyBase(*whole->record, false, [&](const Record &b, uint64_t offset) { return has_it(offset, b.type); }) ||
         std::ranges::any_of(whole->record->fields,
                             [&](auto *f) { return !f->is_bit_field && has_it(f->offset, f->type); });
}

bool Interpreter::isInTransition(const ConstantObject &o, uint64_t at, QualType type) const {
  for (const Transition *t = transitions; t; t = t->outer)
    if (t->place.object == &o && uint64_t(t->place.offset) >= at &&
        mayHaveObject(type, uint64_t(t->place.offset) - at, t->record))
      return true;
  return false;
}

// Goes from the whole object to the part of the type, as far as it is clear which one it is.
bool Interpreter::isConst(const Place &p, QualType type) const {
  const ConstantObject &o = *p.object;
  if (!o.type)
    return false;
  const uint64_t offset = uint64_t(p.offset);
  QualType t = o.type;
  uint64_t at = o.is_array && sizeOf(t) ? offset / sizeOf(t) * sizeOf(t) : 0;
  for (bool is_const = false, is_base = false;;) {
    bool is_declared_const = t.isConst();
    for (; t->isArray(); is_declared_const |= t.isConst()) {
      t = t.element();
      if (const uint64_t size = sizeOf(t))
        at += (offset - at) / size * size;
    }
    is_const |= is_declared_const && !(t->isRecord() && isInTransition(o, at, t));
    if (!t->isRecord() || t->record->is_union || t->canonical == type->canonical)
      return is_const;
    const Record &r = *t->record;
    auto has_it = [&](uint64_t begin, uint64_t size) { return offset >= at + begin && offset < at + begin + size; };
    auto enter_base = [&](const Record &b, uint64_t offset) {
      if (b.is_empty || !has_it(offset, std::min(b.data_size, b.nonvirtual_size)))
        return false;
      at += offset, t = b.type;
      return true;
    };
    if (!(p.bit_field && std::find(r.fields.begin(), r.fields.end(), p.bit_field) != r.fields.end()) &&
        anyBase(r, is_base, enter_base)) {
      is_base = true;
      continue;
    }
    auto f = std::find_if(r.fields.begin(), r.fields.end(), [&](const Field *f) {
      return p.bit_field ? f == p.bit_field : !f->is_bit_field && has_it(f->offset, sizeOf(f->type));
    });
    if (f == r.fields.end())
      return is_const;
    if ((*f)->is_mutable)
      is_const = false;
    if (p.bit_field)
      return is_const || (*f)->type.isConst();
    at += (*f)->offset, t = (*f)->type, is_base = false;
  }
}

bool Interpreter::modify(const Place &p, QualType type, SourceLoc loc) {
  return !isConst(p, type) || fail(loc, "modification of a const object");
}

bool Interpreter::setZero(const Place &to, uint64_t size, QualType type, SourceLoc loc) {
  if (!size)
    return true;
  if (!access(to, size, true, loc))
    return false;
  ConstantObject &o = *to.object;
  o.forgetActive(to.offset, size);
  setRelocation(o, to.offset, size, nullptr);
  std::fill_n(o.bytes + to.offset, size, 0);
  std::fill_n(o.is_set + to.offset, size, 1);
  forEachMemberPointer(type, to.offset, [&](uint64_t at) {
    if (at + 8 <= uint64_t(to.offset) + size)
      std::fill_n(o.bytes + at, 8, 0xff);
  });
  return true;
}

//===----------------------------------------------------------------------===//
// Results
//===----------------------------------------------------------------------===//

// Whether nothing in the object refers to one that is gone after the evaluation.
static bool isPermanent(const ConstantObject &o) {
  return std::none_of(o.relocations.begin(), o.relocations.end(), [](const auto &r) { return r.base->is_own; });
}

// `o`: of a variable whose initializer is not evaluated yet.
bool Interpreter::evaluateVariable(ConstantObject &o, SourceLoc loc) {
  const auto &v = as<Variable>(*o.decl);
  if (mayEvaluate(o) && !isUsable(v))
    return fail(loc, "read of a variable that is no constant: '" + std::string(v.name ? v.name->name : "") + "'");
  if (!host.readInitializer(v))
    return fail(loc, "a variable without an initializer");
  if (!mayEvaluate(o))
    return o.state == ConstantObject::Known || o.state == ConstantObject::Evaluating;
  return evaluateVariable(v);
}

ConstantObject *Interpreter::constantVariable(const Variable &v) {
  reason.clear();
  ConstantObject &o = variableObject(v);
  if (o.state == ConstantObject::Known)
    return o.is_folded && reads_const ? nullptr : &o;
  if (o.state != ConstantObject::Unknown || !evaluateVariable(o, v.loc) || o.state != ConstantObject::Known)
    return nullptr;
  return &o;
}

ConstantObject *Interpreter::evaluateVariable(const Variable &v) {
  ConstantObject &o = variableObject(v);
  if (o.state == ConstantObject::Known)
    return &o;
  if (o.state == ConstantObject::Evaluating)
    return nullptr;
  const bool has_init = v.init != NodeId::None && v.body;
  if (!has_init && !v.is_constexpr)
    return nullptr;
  if (!beginEvaluation(o, v.loc))
    return nullptr;
  // The reason can be that of another variable, unless the evaluation of an expression needs this one.
  if (!frame)
    reason.clear();
  if (!has_init) {
    std::fill_n(o.is_set, o.size, 1);
    o.state = ConstantObject::Known;
    return &o;
  }
  Frame f{*v.body};
  f.is_constexpr = v.is_constexpr;
  const Evaluation evaluation(*this, f);
  // The value must not depend on whether an array bound or the initialization of the variable needs it first.
  is_folding |= std::exchange(is_gnu_folding, false);
  bool is_known = initialize({&o, 0}, v.init) && leave(0, v.loc);
  if (is_known && num_heap)
    is_known = fail(v.loc, "allocated memory that is not freed");
  if (is_known && !isPermanent(o))
    is_known = fail(v.loc, "an address of an object that does not stay");
  if (is_known && !hasValue(o, 0, v.type))
    is_known = failIfStrict(v.loc, "a part of the object has no value");
  // A template argument lists all its unions, also those without an active member.
  if (!v.active_members().empty())
    o.active_members.clear();
  for (const ActiveMember &m : v.active_members()) {
    if (m.field)
      o.setActive(m.offset, *m.record, *m.field);
    else
      std::fill_n(o.is_set + m.offset, m.record->size, 0);
  }
  o.state = is_known ? ConstantObject::Known : is_folding ? ConstantObject::Failed : ConstantObject::NotStrict;
  o.is_folded = is_beyond_rules;
  if (lacks_layout)
    provisional.push(&o);
  if (!is_known)
    o.relocations.clear();
  return is_known ? &o : nullptr;
}

bool Interpreter::evaluate(const Body &body, NodeId n, ConstantValue &out) {
  reason.clear();
  Frame f{body};
  const Evaluation evaluation(*this, f);
  if (!scalar(n, out) || !leave(0, body[n].loc))
    return false;
  if (num_heap)
    return fail(body[n].loc, "allocated memory that is not freed");
  return !out.object || !out.object->is_own || fail(body[n].loc, "an address of an object that does not stay");
}

std::unique_ptr<ConstantObject> Interpreter::evaluateObject(const Body &body, NodeId n) {
  reason.clear();
  Frame f{body};
  const Evaluation evaluation(*this, f);
  auto o = std::make_unique<ConstantObject>(ConstantObject::Temporary, std::min(sizeOf(body[n].type), max_object));
  if (initialize({o.get(), 0}, n) && leave(0, body[n].loc) && !num_heap && isPermanent(*o))
    return hasValue(*o, 0, body[n].type) || failIfStrict(body[n].loc, "a part of the object has no value")
               ? std::move(o)
               : nullptr;
  fail(body[n].loc, "the value refers to an object that does not stay");
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

static bool isConstexpr(const Function &f) {
  return f.is_constexpr || f.is_consteval || (f.is_defaulted && !f.is_defaulted_later) || f.is_implicit ||
         f.inherited() || f.is_trivial || (f.parent && f.parent->is_lambda);
}

static bool needsDestructor(QualType t) {
  t = elementOf(t);
  return t->isRecord() && !t->record->has_trivial_destructor;
}

// `first`, `count`: where they are in the lists of the body.
bool Interpreter::passArguments(const Node &n, uint32_t first, uint32_t count, bool is_construct, const Function &f,
                                std::vector<ConstantObject *> &out) {
  const uint32_t begin = uint32_t(is_construct ? n.a : n.b) + first;
  if (count > f.type->params.size() && !f.type->is_variadic)
    return fail(n.loc, "call of a function with a variable number of arguments");
  // The operands of an assignment.
  const bool is_reversed = !is_construct && n.extra && count == 2;
  for (uint32_t i = 0; i != count; ++i) {
    const NodeId a = frame->body.lists[begin + (is_reversed ? 1 - i : i)];
    const QualType type = typeOf(a);
    const Node &arg = frame->body[a];
    const bool is_in_place = arg.is(NodeKind::Load) && arg.extra;
    if (Place p; is_in_place && place(arg.a, p)) {
      out.push_back(p.object);
      continue;
    }
    ConstantObject *o = create(ConstantObject::Variable, type->isVoid() ? 0 : sizeOf(type));
    if (const uint32_t param = is_reversed ? 1 - i : i; param < f.type->params.size())
      o->type = f.type->params[param];
    const size_t num_cleanups = frame->cleanups.size();
    const uint32_t num_allocated = num_heap;
    if (is_in_place || !initialize({o, 0}, a)) {
      // The condition of enable_if may not need this parameter.
      if (!f.is_condition)
        return false;
      std::fill_n(o->is_set, o->size, 0), o->relocations.clear();
      // What the argument had made and allocated until then goes with it.
      frame->cleanups.resize(num_cleanups);
      num_heap = num_allocated;
    }
    out.push_back(o);
  }
  if (is_reversed)
    std::swap(out[0], out[1]);
  return true;
}

// `to`: where a result in memory goes. `out`: another result.
bool Interpreter::invoke(const Function &f, const ConstantValue *self, std::span<ConstantObject *const> args,
                         const Place *to, ConstantValue *out, SourceLoc loc) {
  if (!step(loc))
    return false;
  if (!isConstexpr(f))
    return fail(loc, "call of a function that is not constexpr: '" + qualifiedName(f) + "'");
  if (depth == max_depth)
    return fail(loc, "calls that are nested too deeply");
  const Body *body = host.bodyOf(f);
  if (!body)
    return fail(loc, "call of a function that is not defined: '" + qualifiedName(f) + "'");
  Frame callee{*body, &f, frame, loc};
  if (to)
    callee.result = *to;
  callee.locals.reserve(args.size() + 4);
  if (self && f.this_param) {
    ConstantObject *o = create(ConstantObject::Variable, 8);
    if (!store({o, 0}, f.this_param->type, *self, loc))
      return false;
    callee.locals.push_back({f.this_param, {o, 0}});
  }
  for (size_t i = 0; i != args.size() && i != f.params.size(); ++i) {
    args[i]->type = f.params[i]->type;
    callee.locals.push_back({f.params[i], {args[i], 0}});
  }
  // As in clang, also without trivial_abi, where at run time the caller destroys them after the full-expression.
  for (ConstantObject *o : args) {
    const bool is_destroyed = o->type && needsDestructor(o->type) && !f.passesParametersOn();
    callee.cleanups.push_back({is_destroyed ? o->type : QualType(), {o, 0}});
  }
  ++depth;
  frame = &callee;
  Flow flow = statement(body->root);
  if (flow != Flow::Fail && !leave(0, loc))
    flow = Flow::Fail;
  frame = callee.caller;
  --depth;
  if (flow == Flow::Fail)
    return false;
  if (out && !f.type.element()->isVoid()) {
    if (!callee.has_value)
      return fail(loc, "end of a function without a result");
    *out = callee.value;
  }
  return true;
}

// Whether `part` is at its offset in an object of the class without its virtual bases.
static bool hasNonvirtual(const Record &r, Subobject part) {
  return (&r == part.record && !part.offset) || std::ranges::any_of(r.bases, [&](const BaseClass &b) {
           return !b.is_virtual && part.offset >= b.offset &&
                  hasNonvirtual(*b.record, {part.record, part.offset - b.offset});
         });
}

// Where the part of an object of table.record is in the complete object.
static uint64_t placeOf(const ConstantObject &table, Subobject part) {
  if (!hasNonvirtual(*table.table.record, part))
    for (const VirtualBase &b : table.table.record->virtual_bases)
      if (part.offset >= b.offset && hasNonvirtual(*b.record, {part.record, part.offset - b.offset}))
        return findVirtualBase(*table.complete.record, b.record)->offset + part.offset - b.offset;
  return table.complete.offset + part.offset;
}

const ConstantObject *Interpreter::dynamicType(const Place &p, SourceLoc loc) {
  // Assignments can change the value of a mutable member, but not its dynamic type.
  const QualType mutable_in = std::exchange(p.object->mutable_in, QualType());
  const bool is_known = access(p, 8, false, loc);
  p.object->mutable_in = mutable_in;
  if (!is_known)
    return nullptr;
  auto r = p.object->firstFrom(p.offset);
  if (r != p.object->relocations.end() && r->offset == uint64_t(p.offset) && r->base->kind == ConstantObject::VTable)
    return r->base;
  fail(loc, "use of an object whose dynamic type is not known");
  return nullptr;
}

bool Interpreter::toVirtualBase(Place &p, const Record &base, SourceLoc loc) {
  const ConstantObject *const table = dynamicType(p, loc);
  if (!table)
    return false;
  p.offset += int64_t(findVirtualBase(*table->complete.record, &base)->offset) - int64_t(table->place);
  return true;
}

bool Interpreter::call(const Node &n, const Place *to, ConstantValue *out) {
  const Node pointer = node(n.a);
  const uint32_t count = uint32_t(n.c);
  const Function *f = nullptr, *overridden = nullptr;
  ConstantValue self;
  const bool is_member = pointer.is(NodeKind::MemberCallee) || pointer.is(NodeKind::VirtualCallee);
  if (pointer.is(NodeKind::Decay) && node(pointer.a).is(NodeKind::DeclRef)) {
    f = as<Function>(node(pointer.a).decl);
  } else if (pointer.is(NodeKind::VirtualCallee)) {
    f = as<Function>(pointer.decl);
  } else if (!is_member) {
    ConstantValue v;
    if (!scalar(n.a, v))
      return false;
    if (v.kind != ConstantValue::Address || !v.object || v.object->kind != ConstantObject::Function || v.bits)
      return fail(n.loc, "call of something that is no function");
    f = as<Function>(v.object->decl);
  }
  const bool has_self = is_member || (f->parent && !f->is_static_member);
  std::vector<ConstantObject *> args;
  const bool is_right_first = has_self && n.extra;
  if (is_right_first && !passArguments(n, 1, count - 1, false, *f, args))
    return false;
  if (has_self && !scalar(argument(n, 0), self))
    return false;
  if (is_member) {
    Place object;
    if (!pointee(self, object, n.loc))
      return false;
    if (pointer.is(NodeKind::MemberCallee)) {
      Place method;
      if (!aggregate(pointer.a, method) || !access(method, 16, false, n.loc))
        return false;
      auto r = method.object->firstFrom(method.offset);
      if (r == method.object->relocations.end() || r->offset != uint64_t(method.offset))
        return fail(n.loc, "call through a null pointer to a member");
      f = as<Function>(r->base->decl);
      object.offset += int64_t(readBytes(method.object->bytes + method.offset + 8, 8));
    }
    if (f->is_virtual) {
      const ConstantObject *const table = dynamicType(object, n.loc);
      if (!table)
        return false;
      const Subobject dynamic = table->table;
      const Overrider o = finalOverrider(*dynamic.record, *f, {f->parent, dynamic.offset});
      if (!o.function || o.function->is_pure)
        return fail(n.loc, "call of a pure virtual function");
      const QualType wanted = f->type.element(), given = o.function->type.element();
      if (wanted->canonical != given->canonical && !wanted->isVoid())
        overridden = f;
      f = o.function;
      object.offset += int64_t(placeOf(*table, {o.function->parent, o.offset})) - int64_t(table->place);
    }
    self = pointerTo(object);
  }
  if (has_self) {
    if (self.kind != ConstantValue::Address)
      return fail(n.loc, "call of a member function on a null pointer");
    if (!isInObject({.object = self.object, .offset = int64_t(self.bits)}, f->parent->type))
      return fail(n.loc, "call of a member function on a pointer past the end");
  }
  if (f->function_kind == FunctionKind::Operator && !f->parent && (f->op == Tok::New || f->op == Tok::Delete)) {
    // std::allocator may call it.
    ConstantValue v;
    const Function *user = frame->function;
    if (!user || !user->parent || !user->parent->name || user->parent->name->name != "allocator" ||
        !scalar(argument(n, 0), v))
      return fail(n.loc, "use of memory outside of std::allocator");
    Place p;
    if (f->op == Tok::New) {
      if (v.kind != ConstantValue::Int || v.bits > max_object)
        return fail(n.loc, "the size of the memory");
      p.object = create(ConstantObject::Heap, uint64_t(v.bits));
      p.object->is_raw = true;
      ++num_heap;
      *out = pointerTo(p);
      return true;
    }
    if (v.kind == ConstantValue::Int && !v.bits)
      return true;
    if (!pointee(v, p, n.loc))
      return false;
    if (p.object->kind != ConstantObject::Heap || !p.object->is_raw || !p.object->is_alive || p.offset)
      return fail(n.loc, "freeing memory that was not allocated here");
    p.object->is_alive = false;
    --num_heap;
    return true;
  }
  if (f->builtin && !f->is_defined)
    return libraryCall(Builtin(f->builtin), n, *out);
  if (!is_right_first && !passArguments(n, has_self, count - has_self, false, *f, args))
    return false;
  if (!invoke(*f, has_self ? &self : nullptr, args, to, out, n.loc))
    return false;
  return !overridden || !out || convertResult(*f, *overridden, *out, n.loc);
}

// The address that `f` returned becomes that of the base that the function it overrides returns.
bool Interpreter::convertResult(const Function &f, const Function &overridden, ConstantValue &v, SourceLoc loc) {
  const Record *from = f.type.element().element()->record, *const to = overridden.type.element().element()->record;
  SmallVector<uint32_t> path;
  if (from == to || v.kind != ConstantValue::Address)
    return true;
  if (findBasePath(*from, *to, path) != 1)
    return fail(loc, "a result that is adjusted for the overridden function");
  for (const uint32_t i : path) {
    const BaseClass &b = from->bases[i];
    Place p;
    if (b.is_virtual) {
      if (!pointee(v, p, loc) || !toVirtualBase(p, *b.record, loc))
        return false;
      v = pointerTo(p);
    } else {
      v.bits += b.offset;
    }
    from = b.record;
  }
  return true;
}

// Nothing refers to `to` yet.
bool Interpreter::construct(const Node &n, const Place &to) {
  const Function &f = *as<Function>(n.decl);
  const bool is_base = n.extra & BaseVariant;
  if (n.extra & ZeroFirst)
    if (!f.parent->is_empty && !setZero(to, is_base ? f.parent->nonvirtual_size : f.parent->size, n.type, n.loc))
      return false;
  const uint32_t count = uint32_t(n.b);
  if (f.is_trivial) {
    ConstantValue from;
    Place source;
    if (!count)
      return true;
    return scalar(frame->body.lists[uint32_t(n.a)], from) && pointee(from, source, n.loc) &&
           copyObject(to, source, n.type, n.loc);
  }
  if (!has_virtual_bases && !f.parent->virtual_bases.empty())
    return fail(n.loc, "construction of a class with virtual bases");
  std::vector<ConstantObject *> args;
  if (!passArguments(n, 0, count, true, f, args))
    return false;
  const ConstantValue self = pointerTo(to);
  // A constructor can only construct the whole object at its own place by delegation.
  const Transition *const t = transitions;
  const bool is_delegated = t && t->place.object == to.object && t->place.offset == to.offset && &t->record == f.parent;
  const Transition transition(*this, to, *f.parent, is_base || is_delegated);
  return invoke(f, &self, args, nullptr, nullptr, n.loc);
}

//===----------------------------------------------------------------------===//
// The end of objects
//===----------------------------------------------------------------------===//

bool Interpreter::destroyObject(const Function &destructor, const Place &p, bool is_virtual, SourceLoc loc,
                                bool is_base) {
  const Function *f = &destructor;
  Place object = p;
  if (is_virtual) {
    const ConstantObject *const table = dynamicType(p, loc);
    if (!table)
      return false;
    f = table->table.record->destructor;
    object.offset += int64_t(table->complete.offset) - int64_t(table->place);
  }
  if (!f || f->parent->has_trivial_destructor)
    return true;
  const ConstantValue self = pointerTo(object);
  const Transition transition(*this, object, *f->parent, is_base);
  if (!invoke(*f, &self, {}, nullptr, nullptr, loc))
    return false;
  // Nothing can read the object after its lifetime. The bytes of a base belong to the whole object, which ends with it.
  if (const uint64_t size = copiedSize(f->parent->type), at = uint64_t(object.offset);
      !is_base && at + size <= object.object->size)
    std::fill_n(object.object->is_set + at, size, 0);
  return true;
}

// From the last element to the first.
bool Interpreter::destroy(QualType type, const Place &p, SourceLoc loc, bool is_base) {
  if (type->isArray()) {
    const uint64_t size = sizeOf(type.element());
    for (uint64_t i = type->count; i--;)
      if (!destroy(type.element(), {p.object, p.offset + int64_t(i * size)}, loc))
        return false;
    return true;
  }
  if (!type->isRecord() || type->record->has_trivial_destructor || !type->record->destructor)
    return true;
  return destroyObject(*type->record->destructor, p, false, loc, is_base);
}

bool Interpreter::hasConstantDestruction(const ConstantObject &object, QualType type, SourceLoc loc,
                                         const Variable *variable) {
  if (!needsDestructor(type))
    return true;
  reason.clear();
  const Body body;
  Frame f{body};
  const Evaluation evaluation(*this, f);
  ConstantObject copy(variable ? ConstantObject::Variable : ConstantObject::Temporary, object.size);
  if (variable) {
    copy.decl = variable, copy.mutable_in = type;
    QualType element = type;
    while (element->isArray())
      element = element.element();
    if (!variable->is_constexpr && (!element.isConst() || element.isVolatile()))
      copy.is_own = false, copy.state = ConstantObject::Known;
  }
  std::copy_n(object.bytes, object.size, copy.bytes);
  std::copy_n(object.is_set, object.size, copy.is_set);
  copy.relocations = object.relocations;
  // Like the pointer of a short std::string.
  for (ConstantObject::Relocation &r : copy.relocations)
    if (r.base == &object)
      r.base = &copy;
  return destroy(type, {&copy, 0}, loc);
}

bool Interpreter::leave(size_t num_kept, SourceLoc loc) {
  while (frame->cleanups.size() > num_kept) {
    const Cleanup c = frame->cleanups.back();
    frame->cleanups.pop_back();
    if (c.function) {
      ConstantObject *const argument = create(ConstantObject::Variable, 8);
      if (!store({argument, 0}, c.function->type->params[0], pointerTo(c.place), loc) ||
          !invoke(*c.function, nullptr, {&argument, 1}, nullptr, nullptr, loc))
        return false;
    }
    if (c.type && !destroy(c.type, c.place, loc, c.is_base))
      return false;
    if (!c.is_part)
      c.place.object->is_alive = false;
  }
  return true;
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

Interpreter::Flow Interpreter::block(const Node &n) {
  const size_t outer = frame->cleanups.size();
  Flow flow = Flow::Normal;
  for (uint32_t i = 0; i != uint32_t(n.c) && flow == Flow::Normal; ++i)
    flow = statement(argument(n, i));
  return flow == Flow::Fail || leave(outer, n.loc) ? flow : Flow::Fail;
}

bool Interpreter::declare(const Node &n) {
  const Variable &v = *as<Variable>(n.decl);
  if (isVariable(v.type))
    return fail(n.loc, "a variable of this kind");
  Place p;
  p.object = create(ConstantObject::Variable, sizeOf(v.type));
  p.object->decl = &v, p.object->type = v.type;
  auto it = std::find_if(frame->locals.begin(), frame->locals.end(), [&](const Local &l) { return l.variable == &v; });
  if (it == frame->locals.end())
    frame->locals.push_back({&v, p});
  else
    it->place = p;
  // The initializer is only a FullExpr if a temporary has a destructor.
  const size_t outer = frame->cleanups.size();
  if (n.a != NodeId::None && (!initialize(p, n.a) || !endTemporaries(outer, n.loc)))
    return false;
  frame->cleanups.push_back({needsDestructor(v.type) ? v.type : QualType(), p});
  frame->cleanups.back().function = v.attrs.rare->cleanup;
  return true;
}

// While and Do.
Interpreter::Flow Interpreter::loop(const Node &n) {
  const bool is_while = n.is(NodeKind::While);
  const NodeId body = is_while ? n.b : n.a, condition_node = is_while ? n.a : n.b;
  bool goes_on = true;
  if (frame->target != NodeId::None) {
    // A switch around the loop leads into it.
    const Flow flow = statement(body);
    if (frame->target != NodeId::None || flow == Flow::Return || flow == Flow::Fail)
      return flow;
    if (flow == Flow::Break)
      return Flow::Normal;
    if (!is_while && !condition(condition_node, goes_on))
      return Flow::Fail;
    if (!goes_on)
      return Flow::Normal;
  }
  for (;;) {
    if (!step(n.loc) || (is_while && !condition(condition_node, goes_on)))
      return Flow::Fail;
    if (!goes_on)
      return Flow::Normal;
    const Flow flow = statement(body);
    if (flow == Flow::Return || flow == Flow::Fail)
      return flow;
    if (flow == Flow::Break)
      return Flow::Normal;
    if (!is_while && !condition(condition_node, goes_on))
      return Flow::Fail;
  }
}

Interpreter::Flow Interpreter::loopBody(const Node &n) {
  const Flow flow = statement(n.a);
  const bool is_done = frame->target == NodeId::None && (flow == Flow::Normal || flow == Flow::Continue);
  return is_done ? statement(n.b) : flow;
}

Interpreter::Flow Interpreter::forLoop(const Node &n) {
  const size_t outer = frame->cleanups.size();
  bool is_entered = frame->target != NodeId::None;
  Flow flow = Flow::Normal;
  if (!is_entered && n.a != NodeId::None) {
    // Several declarations are a block, but live as long as the loop.
    const Node init = node(n.a);
    if (!init.is(NodeKind::Block))
      flow = statement(n.a);
    else
      for (uint32_t i = 0; i != uint32_t(init.c) && flow == Flow::Normal; ++i)
        flow = statement(argument(init, i));
  }
  while (flow == Flow::Normal) {
    bool goes_on = true;
    if (!is_entered && (!step(n.loc) || (n.b != NodeId::None && !condition(n.b, goes_on)))) {
      flow = Flow::Fail;
      break;
    }
    if (!goes_on)
      break;
    flow = statement(n.d);
    if (std::exchange(is_entered, false) && frame->target != NodeId::None)
      return flow;
    if (flow == Flow::Break) {
      flow = Flow::Normal;
      break;
    }
    if (flow == Flow::Continue)
      flow = Flow::Normal;
    if (flow == Flow::Normal && n.c != NodeId::None)
      flow = statement(n.c);
  }
  return flow == Flow::Fail || leave(outer, n.loc) ? flow : Flow::Fail;
}

Interpreter::Flow Interpreter::switchOn(const Node &n) {
  ConstantValue v;
  if (!scalar(n.a, v))
    return Flow::Fail;
  if (v.kind != ConstantValue::Int) {
    fail(n.loc, "switch on a value that is no number");
    return Flow::Fail;
  }
  const bool is_signed = isSigned(typeOf(n.a));
  auto is_less = [&](Int a, Int b) { return is_signed ? __int128(a) < __int128(b) : a < b; };
  NodeId target = NodeId::None;
  for (NodeId c = n.c; c != NodeId::None; c = node(c).d) {
    const Node &label = node(c);
    if (label.b == NodeId::None) {
      if (target == NodeId::None)
        target = c;
      continue;
    }
    const Int low = node(label.b).int_value, high = label.c == NodeId::None ? low : node(label.c).int_value;
    if (!is_less(v.bits, low) && !is_less(high, v.bits)) {
      target = c;
      break;
    }
  }
  if (target == NodeId::None)
    return Flow::Normal;
  frame->target = target;
  const Flow flow = statement(n.b);
  if (std::exchange(frame->target, NodeId::None) != NodeId::None) {
    fail(n.loc, "a label in this place");
    return Flow::Fail;
  }
  return flow == Flow::Break ? Flow::Normal : flow;
}

Interpreter::Flow Interpreter::returnValue(const Node &n) {
  if (n.a == NodeId::None)
    return Flow::Return;
  const QualType type = typeOf(n.a);
  bool is_done;
  if (type->isVoid()) {
    is_done = discard(n.a);
  } else if (isEvaluatedInMemory(type)) {
    if (!frame->result.object)
      frame->result.object = create(ConstantObject::Temporary, sizeOf(type));
    is_done = initialize(frame->result, n.a);
  } else {
    is_done = frame->has_value = scalar(n.a, frame->value);
  }
  return is_done ? Flow::Return : Flow::Fail;
}

// The object that a constructor or destructor initializes or destroys with the statement. Returns false if that fails.
bool Interpreter::partOfObject(const Node &n, Place &out) {
  if (!(n.extra & OfVirtualBase))
    return place(n.a, out);
  // There is no table yet that says where it is.
  const Transition &t = *transitions;
  out = {t.place.object, t.complete_offset + int64_t(findVirtualBase(t.complete, typeOf(n.a)->record)->offset)};
  return true;
}

// For the class of the function.
bool Interpreter::setTablePointers(SourceLoc loc) {
  const Function &f = *frame->function;
  const Record &r = *f.parent;
  Place self;
  ConstantValue v;
  if (!load(frame->locals[0].place, f.this_param->type, v, loc) || !pointee(v, self, loc))
    return false;
  // While a base is constructed the object is one of its class, with the virtual bases of the complete object.
  const Transition &t = *transitions;
  for (const VTablePointer &p : vtablePointers(r)) {
    Place to{self.object, self.offset + int64_t(p.base.offset)};
    if (p.nearest_virtual)
      to.offset = t.complete_offset + int64_t(findVirtualBase(t.complete, p.nearest_virtual)->offset) +
                  int64_t(p.offset_from_virtual);
    if (!access(to, 8, true, loc))
      return false;
    ConstantObject *table;
    if (&t.complete == &r || r.virtual_bases.empty()) {
      table = &tableObject(r, p.base);
    } else {
      table = create(ConstantObject::VTable, 0);
      table->table = {&r, p.base.offset};
      table->complete = {&t.complete, uint64_t(self.offset - t.complete_offset)};
      table->place = uint64_t(to.offset - t.complete_offset);
    }
    setRelocation(*to.object, to.offset, 8, table);
    std::fill_n(to.object->bytes + to.offset, 8, 0);
    std::fill_n(to.object->is_set + to.offset, 8, 1);
  }
  return true;
}

Interpreter::Flow Interpreter::statement(NodeId id) {
  const Node n = node(id);
  auto done = [](bool is_done) { return is_done ? Flow::Normal : Flow::Fail; };
  if (frame->target != NodeId::None) {
    // On the way to a label: only statements that can have it inside.
    switch (n.kind) {
    case NodeKind::Block:
      return block(n);
    case NodeKind::Case:
      if (id == frame->target)
        frame->target = NodeId::None;
      return statement(n.a);
    case NodeKind::LabelStatement:
      return statement(n.a);
    case NodeKind::If: {
      Flow flow = statement(n.b);
      if (frame->target != NodeId::None && n.c != NodeId::None)
        flow = statement(n.c);
      return flow;
    }
    case NodeKind::While:
    case NodeKind::Do:
      return loop(n);
    case NodeKind::For:
      return forLoop(n);
    case NodeKind::LoopBody:
      return loopBody(n);
    case NodeKind::Try:
      return statement(n.a);
    case NodeKind::Declare:
      // A jump may lead past a variable without an initializer.
      return n.a != NodeId::None || !as<Variable>(*n.decl).is_local ? Flow::Normal : done(declare(n));
    default:
      return Flow::Normal;
    }
  }
  if (!step(n.loc))
    return Flow::Fail;
  if (isExpression(n.kind))
    return done(discard(id));
  switch (n.kind) {
  case NodeKind::Null:
  case NodeKind::ForScope:
    return Flow::Normal;
  case NodeKind::Block:
    return block(n);
  case NodeKind::If: {
    bool is_true;
    if (!condition(n.a, is_true))
      return Flow::Fail;
    return is_true ? statement(n.b) : n.c != NodeId::None ? statement(n.c) : Flow::Normal;
  }
  case NodeKind::While:
  case NodeKind::Do:
    return loop(n);
  case NodeKind::For:
    return forLoop(n);
  case NodeKind::LoopBody:
    return loopBody(n);
  case NodeKind::Switch:
    return switchOn(n);
  case NodeKind::Case:
  case NodeKind::LabelStatement:
  case NodeKind::Try:
    return statement(n.a);
  case NodeKind::Break:
    return Flow::Break;
  case NodeKind::Continue:
    return Flow::Continue;
  case NodeKind::Return:
    return returnValue(n);
  case NodeKind::Declare:
    if (const auto &v = as<Variable>(*n.decl); v.is_local)
      return done(declare(n));
    else
      return done(v.storage == Storage::Extern || isUsable(v) || fail(n.loc, "a variable with static storage"));
  case NodeKind::Initialize: {
    Place part;
    if (n.extra & OfVirtualBase && &transitions->complete != &transitions->record)
      return Flow::Normal;
    if (!partOfObject(n, part) || !initialize(part, n.b))
      return Flow::Fail;
    activate(n.a, part, /*is_assignment=*/false);
    return Flow::Normal;
  }
  case NodeKind::SetVPtrs:
    return done(setTablePointers(n.loc));
  case NodeKind::DestroyLater: {
    // In a constructor only exceptions need it.
    if (frame->function->function_kind != FunctionKind::Destructor ||
        (n.extra & OfVirtualBase && &transitions->complete != &transitions->record))
      return Flow::Normal;
    Place part;
    if (!partOfObject(n, part))
      return Flow::Fail;
    frame->cleanups.push_back({typeOf(n.a), part, false, /*is_part=*/true, bool(n.extra & OfBase)});
    return Flow::Normal;
  }
  default:
    return done(fail(n.loc, "a statement that constant expressions cannot have"));
  }
}
