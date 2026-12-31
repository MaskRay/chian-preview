//===- VariablePlaces.cpp - Finds where variables are in the code ---------===//
// The state is what each register and word of the frame has, and for each part
// of a variable the last record. A variable has a place where one has the value
// of its record. At a label, only what holds on all ways to it holds.
#include "CodeGen/VariablePlaces.h"

namespace lamvil {
static bool overlap(const DebugRecord &a, const DebugRecord &b) {
  return !a.fragment_size || !b.fragment_size ||
         (a.fragment_begin < b.fragment_begin + b.fragment_size &&
          b.fragment_begin < a.fragment_begin + a.fragment_size);
}

static bool isSamePlace(const DebugRecord &a, const DebugRecord &b) {
  return a.value == b.value && a.offset == b.offset && a.is_indirect == b.is_indirect &&
         a.pointee_offset == b.pointee_offset;
}

// The bytes that the value of `r` must have, or 0 if they are not known.
static uint64_t bytesNeeded(const Func &f, const ModuleInfo &m, const DebugRecord &r) {
  return r.is_indirect     ? 8
         : r.fragment_size ? r.fragment_size / 8
                           : m.debug_entries[f.instance(r.instance).variable].extra;
}

uint64_t bytesOfValue(const Func &f, const ModuleInfo &m, const DebugRecord &r) {
  if (r.is_erased || r.is_address || r.value == OpId::None || isConstant(f[r.value].opc))
    return 0;
  const uint64_t size = bytesNeeded(f, m, r);
  return m.types[f[r.value].type].bits >= 8 * size ? size : 0;
}

bool needsValueEvents(const Func &f) {
  return std::ranges::any_of(f.allRecords(), [](const DebugRecord &r) { return !r.is_erased && !r.is_address; });
}

namespace {
// Arrays of numbers that share what is the same in them: a copy costs nothing, and comparing two as much as they
// differ. An array is the number of a node; `none` is one that only has `none`.
class SharedArrays {
  static constexpr uint32_t log2_width = 4, width = 1 << log2_width;
  static constexpr uint32_t max_nodes = 1 << 19;
  struct Node {
    uint32_t elements[width];
  };
  OwnedVec<Node> nodes;
  // Of the inner nodes above the leaves.
  uint32_t num_levels = 0;
  // The nodes from here on belong to one array only.
  uint32_t first_own = 0;

  uint32_t set(uint32_t node, uint32_t level, uint32_t i, uint32_t x);
  template <class Fn> uint32_t merge(uint32_t a, uint32_t b, uint32_t level, uint32_t i, Fn is_same);

public:
  static constexpr uint32_t none = ~0u;
  void start(uint32_t size) {
    for (num_levels = 0; size > uint64_t(width) << (log2_width * num_levels);)
      ++num_levels;
  }
  bool isFull() const { return nodes.size() > max_nodes; }
  // An array that is in two places is not changed after this. The result of merge() is only in one.
  void share() { first_own = nodes.size(); }
  uint32_t get(uint32_t array, uint32_t i) const {
    for (uint32_t level = num_levels + 1; level-- && array != none;)
      array = nodes[array].elements[i >> (log2_width * level) & (width - 1)];
    return array;
  }
  void set(uint32_t &array, uint32_t i, uint32_t x) { array = set(array, num_levels, i, x); }
  // Returns an array with the elements of `a` that are the same in `b`, or `a` if all are.
  template <class Fn> uint32_t merge(uint32_t a, uint32_t b, Fn is_same) { return merge(a, b, num_levels, 0, is_same); }
  // Calls `fn` with the number of each of the first 64 elements that is not `none`.
  template <class Fn> void forEachOfFirst(uint32_t array, Fn fn) const {
    for (uint32_t level = num_levels; level > 1 && array != none; --level)
      array = nodes[array].elements[0];
    for (uint32_t i = 0; i != 64 && array != none; i += width)
      compare(num_levels ? nodes[array].elements[i / width] : array, none, 0, i, fn);
  }
  // Calls `fn` with the number of each element that differs.
  template <class Fn> void forEachDifference(uint32_t a, uint32_t b, Fn fn) const { compare(a, b, num_levels, 0, fn); }

private:
  template <class Fn> void compare(uint32_t a, uint32_t b, uint32_t level, uint32_t i, Fn &fn) const;
};
} // namespace

uint32_t SharedArrays::set(uint32_t node, uint32_t level, uint32_t i, uint32_t x) {
  uint32_t n = i >> (log2_width * level) & (width - 1);
  const uint32_t old = node == none ? none : nodes[node].elements[n];
  if (level)
    x = set(old, level - 1, i, x);
  if (x == old)
    return node;
  if (node == none || node < first_own) {
    Node copy;
    if (node == none)
      std::fill(std::begin(copy.elements), std::end(copy.elements), none);
    else
      copy = nodes[node];
    node = nodes.push(copy);
  }
  nodes[node].elements[n] = x;
  return node;
}

template <class Fn> uint32_t SharedArrays::merge(uint32_t a, uint32_t b, uint32_t level, uint32_t i, Fn is_same) {
  if (a == b || a == none || b == none)
    return a == b ? a : none;
  Node result;
  bool is_less = false;
  for (uint32_t n = 0; n != width; ++n) {
    const uint32_t x = nodes[a].elements[n], y = nodes[b].elements[n], j = i + (n << (log2_width * level));
    result.elements[n] = level                                                    ? merge(x, y, level - 1, j, is_same)
                         : x == y || (x != none && y != none && is_same(j, x, y)) ? x
                                                                                  : none;
    is_less |= result.elements[n] != x;
  }
  return is_less ? nodes.push(result) : a;
}

template <class Fn> void SharedArrays::compare(uint32_t a, uint32_t b, uint32_t level, uint32_t i, Fn &fn) const {
  if (a == b)
    return;
  for (uint32_t n = 0; n != width; ++n) {
    const uint32_t x = a == none ? none : nodes[a].elements[n], y = b == none ? none : nodes[b].elements[n],
                   j = i + (n << (log2_width * level));
    if (level)
      compare(x, y, level - 1, j, fn);
    else if (x != y)
      fn(j);
  }
}

namespace {
class PlaceFinder {
  static constexpr uint32_t none = ~0u;
  static constexpr uint32_t num_registers = 64;

  const Func &f;
  const ModuleInfo &m;
  OwnedVec<ValueEvent> &events;
  const uint32_t code_size;
  const FrameAddressFn &frame_address;
  const OwnedVec<OpId, OpId> &leaders;
  std::span<const CodeEvent> code_events;
  OwnedVec<VariablePlace> &places;

  // Bits of a variable that records name.
  struct Part {
    // The first record of it.
    uint32_t record;
    // The next one of the same instance.
    uint32_t next;
    // The current place: number of a holder, `fixed`, or none; and since when.
    uint32_t place, begin;
    uint32_t placed_record;
    // The last one in `places`, or none.
    uint32_t last;
  };
  static constexpr uint32_t fixed = ~1u;
  OwnedVec<Part> parts;
  // By instance.
  OwnedVec<uint32_t> first_part;
  // By record: none if it says nothing.
  OwnedVec<uint32_t> part_of;
  // By record: whether it has a knownPlace().
  OwnedVec<bool> is_fixed;
  // By record: the name of its value in the events, or None if it has none.
  OwnedVec<OpId> values;
  // By record: the next one with the same value, and by op the first one.
  OwnedVec<uint32_t> next_of_value;
  OwnedVec<uint32_t, OpId> records_of_value;
  OwnedVec<bool, OpId> is_recorded;

  // By inlined call: where its code ends, or 0 if it has none.
  OwnedVec<uint32_t> call_ends;

  // Holders are registers, and behind them the words of the frame. By op: those that have it somewhere.
  OwnedVec<int32_t> words;
  struct HolderLink {
    uint32_t holder, next;
  };
  OwnedVec<HolderLink> holder_links;
  OwnedVec<uint32_t, OpId> holders_of;

  // The ops of the holders, and behind them the records of the parts, one of `arrays`.
  uint32_t state = none;
  SharedArrays arrays;
  // The code from a label on, up to the next one or the end.
  struct Piece {
    uint32_t first_event, end_event;
    // Of `successors`.
    uint32_t first_successor, end_successor;
    // Whether a way to it was seen, and what holds at the start on all of them.
    bool is_reached, is_changed;
    uint32_t state;
  };
  OwnedVec<Piece> pieces;
  OwnedVec<uint32_t> successors;
  bool writes_places = false;

  uint32_t firstRecord() const { return num_registers + words.size(); }
  uint32_t recordOf(uint32_t part) const { return arrays.get(state, firstRecord() + part); }
  void setRecord(uint32_t part, uint32_t record, uint32_t offset) {
    arrays.set(state, firstRecord() + part, record);
    update(part, offset);
  }
  bool hasValue(const ValueEvent &x) const { return x.value != OpId::None && is_recorded[x.value]; }
  bool isSame(uint32_t record, uint32_t other) const {
    const DebugRecord &a = f.allRecords()[record], &b = f.allRecords()[other];
    return isSamePlace(a, b) ||
           (values[record] != OpId::None && values[record] == values[other] && a.offset == b.offset &&
            a.is_indirect == b.is_indirect && a.pointee_offset == b.pointee_offset);
  }
  uint32_t callOf(uint32_t loc) const {
    return loc < Func::first_inlined_loc ? none : f.inlined_locs[loc - Func::first_inlined_loc].call;
  }
  uint32_t scopeEnd(uint32_t instance) const {
    const uint32_t call = callOf(f.instance(instance).loc);
    return call == none ? VariablePlace::whole_function : call_ends[call];
  }
  void findScopes();
  void findParts();
  void dropEvents();
  void findPieces();
  std::optional<VariablePlace> knownPlace(const DebugRecord &r) const;
  void apply(const ValueEvent &x);
  void flowTo(Piece &p);
  void solve();
  void setState(uint32_t to, uint32_t offset);
  void setHolder(uint32_t holder, uint32_t v, uint32_t offset);
  void update(uint32_t part, uint32_t offset);
  void updateValue(uint32_t v, uint32_t offset);
  void open(uint32_t part, uint32_t offset, uint32_t place, uint32_t record);

public:
  PlaceFinder(const Func &f, const ModuleInfo &m, OwnedVec<ValueEvent> &events, uint32_t code_size,
              const FrameAddressFn &frame_address, FunctionCode &code, const OwnedVec<OpId, OpId> &leaders)
      : f(f), m(m), events(events), code_size(code_size), frame_address(frame_address), leaders(leaders),
        code_events(code.events.begin(), code.events.size()), places(code.variables) {}
  void run();
};
} // namespace

// The place of what a record says if it does not depend on where values are.
std::optional<VariablePlace> PlaceFinder::knownPlace(const DebugRecord &r) const {
  VariablePlace p{f.instance(r.instance),
                  0,
                  VariablePlace::whole_function,
                  r.fragment_begin / 8,
                  r.fragment_size / 8,
                  VariablePlace::Constant,
                  false,
                  0,
                  0};
  p.offset = r.offset + r.pointee_offset;
  p.is_address = r.is_indirect;
  if (r.value == OpId::None)
    return {};
  const Op &def = f[r.value];
  if (r.is_address || !isConstant(def.opc)) {
    const std::optional<int64_t> address = frame_address(r.value);
    if (!address || (!r.is_address && !r.is_indirect && bytesNeeded(f, m, r) != 8))
      return {};
    p.kind = r.is_address && r.is_indirect ? VariablePlace::FrameWord : VariablePlace::FrameAddress;
    p.place = *address;
    if (p.kind == VariablePlace::FrameWord)
      p.place += r.offset, p.offset = r.pointee_offset;
    p.is_address |= r.is_address;
    return p;
  }
  const uint64_t size = bytesNeeded(f, m, r);
  if (!size || size > 8)
    return {};
  switch (def.opc) {
  case Opcode::ConstInt:
  case Opcode::ConstFP:
    if (m.types[def.type].bits < 8 * size)
      return {};
    p.offset += f.constBits(r.value);
    return p;
  case Opcode::ConstNull:
    return p;
  case Opcode::ConstSymbol:
    if (size != 8 || m.symbols[def.extra].tls != TLSModel::None)
      return {};
    p.kind = VariablePlace::Symbol, p.place = def.extra;
    p.offset += f.symbolOffset(r.value);
    return p;
  default:
    return {};
  }
}

void PlaceFinder::findScopes() {
  call_ends.assign(f.inlined_calls.size(), 0);
  uint32_t end = code_size;
  // From the end, so that the first one found for a call is the last one of the code.
  for (uint32_t i = code_events.size(); i--;) {
    const CodeEvent &x = code_events[i];
    if (x.kind != CodeEvent::Loc)
      continue;
    if (x.offset != end)
      for (uint32_t call = callOf(x.value); call != none && !call_ends[call]; call = callOf(f.inlined_calls[call]))
        call_ends[call] = end;
    end = x.offset;
  }
}

void PlaceFinder::findParts() {
  const std::span<const DebugRecord> records = f.allRecords();
  part_of.assign(records.size(), none);
  is_fixed.assign(records.size(), false);
  values.assign(records.size(), OpId::None);
  is_recorded.assign(f.numOps(), false);
  next_of_value.assign(records.size(), none);
  records_of_value.assign(f.numOps(), none);
  first_part.assign(f.numInstances(), none);
  // By instance: whether it has records of memory and others for the same bits.
  OwnedVec<bool> is_mixed;
  is_mixed.assign(f.numInstances(), false);
  // By instance: the last record of memory, and by record the one before.
  OwnedVec<uint32_t> last, previous;
  last.assign(f.numInstances(), none);
  previous.assign(records.size(), none);
  for (uint32_t i = 0; i != records.size(); ++i) {
    const DebugRecord &r = records[i];
    if (r.is_erased || r.fragment_begin % 8 || r.fragment_size % 8 ||
        f.instance(r.instance).variable >= m.debug_entries.size() || !scopeEnd(r.instance))
      continue;
    if (r.is_address) {
      for (uint32_t j = last[r.instance]; j != none; j = previous[j])
        is_mixed[r.instance] |= overlap(r, records[j]) && !isSamePlace(r, records[j]);
      previous[i] = std::exchange(last[r.instance], i);
      continue;
    }
    uint32_t p = first_part[r.instance];
    while (p != none && (records[parts[p].record].fragment_begin != r.fragment_begin ||
                         records[parts[p].record].fragment_size != r.fragment_size))
      p = parts[p].next;
    if (p == none) {
      p = parts.push({i, first_part[r.instance], none, 0, none, none});
      first_part[r.instance] = p;
    }
    part_of[i] = p;
    if (bytesOfValue(f, m, r)) {
      const OpId v = leaders.empty() ? r.value : leaders[r.value];
      if (v == OpId::None)
        continue;
      values[i] = v, is_recorded[v] = true;
      next_of_value[i] = std::exchange(records_of_value[v], i);
    }
  }
  for (uint32_t i = 0; i != f.numInstances(); ++i)
    for (uint32_t j = last[i]; j != none; j = previous[j])
      for (uint32_t p = first_part[i]; p != none; p = parts[p].next)
        is_mixed[i] |= overlap(records[j], records[parts[p].record]);
  for (uint32_t i = 0; i != records.size(); ++i)
    if (is_mixed[records[i].instance])
      part_of[i] = none;
    else if (part_of[i] != none)
      is_fixed[i] = knownPlace(records[i]).has_value();
  for (uint32_t i = 0; i != f.numInstances(); ++i)
    if (!is_mixed[i])
      // Copies of a record are the same.
      for (uint32_t j = last[i]; j != none; j = previous[j]) {
        uint32_t k = previous[j];
        while (k != none && (records[j].fragment_begin != records[k].fragment_begin ||
                             records[j].fragment_size != records[k].fragment_size))
          k = previous[k];
        if (k == none)
          if (const std::optional<VariablePlace> place = knownPlace(records[j]))
            places.push(*place);
      }
}

// Numbers the holders, and drops the events that change nothing.
void PlaceFinder::dropEvents() {
  for (const ValueEvent &x : events)
    if (x.kind == ValueEvent::Frame && hasValue(x))
      words.push(x.place);
  std::sort(words.begin(), words.end());
  words.shrink(std::unique(words.begin(), words.end()) - words.begin());
  holders_of.assign(f.numOps(), none);
  struct ScopeEnd {
    uint32_t offset, instance;
  };
  OwnedVec<ScopeEnd> ends;
  for (uint32_t i = 0; i != f.numInstances(); ++i)
    if (first_part[i] != none && scopeEnd(i) < code_size)
      ends.push({scopeEnd(i), i});
  std::ranges::sort(ends, {}, &ScopeEnd::offset);
  uint32_t num_ended = 0;
  OwnedVec<ValueEvent> kept;
  // Bit r: register r may have a value.
  uint64_t used = 0;
  for (ValueEvent x : events) {
    const bool has_value = hasValue(x);
    switch (x.kind) {
    case ValueEvent::Define:
      if (!has_value)
        continue;
      break;
    case ValueEvent::Frame: {
      const int32_t *w = std::lower_bound(words.begin(), words.end(), x.place);
      if (w == words.end() || *w != x.place)
        continue;
      x.place = num_registers + (w - words.begin());
      break;
    }
    case ValueEvent::Register:
      if (!has_value && !(used >> x.place & 1))
        continue;
      used = (used & ~(uint64_t(1) << x.place)) | uint64_t(has_value) << x.place;
      break;
    case ValueEvent::Clobber:
      if (!(used & ~uint64_t(uint32_t(x.place))))
        continue;
      used &= uint32_t(x.place);
      break;
    case ValueEvent::Record:
      if (part_of[x.place < 0 ? ~x.place : x.place] == none)
        continue;
      break;
    case ValueEvent::End:
      // The next label may be reached with any register.
      used = ~uint64_t(0);
      break;
    case ValueEvent::Label:
    case ValueEvent::Jump:
    case ValueEvent::EndOfScope:
      break;
    }
    // Behind the labels there, to which the code may jump.
    for (; num_ended != ends.size() && ends[num_ended].offset <= x.offset && x.kind != ValueEvent::Label; ++num_ended)
      kept.push({x.offset, ValueEvent::EndOfScope, OpId::None, int32_t(ends[num_ended].instance)});
    kept.push(x);
    if ((x.kind != ValueEvent::Frame && x.kind != ValueEvent::Register) || !has_value)
      continue;
    uint32_t link = holders_of[x.value];
    while (link != none && holder_links[link].holder != uint32_t(x.place))
      link = holder_links[link].next;
    if (link == none) {
      link = holder_links.push({uint32_t(x.place), holders_of[x.value]});
      holders_of[x.value] = link;
    }
  }
  std::swap(events, kept);
}

// Jumps get the number of their piece. Labels without a jump are only where the code before goes on.
void PlaceFinder::findPieces() {
  OwnedVec<uint32_t> piece_of_label;
  for (const ValueEvent &x : events)
    if (x.kind == ValueEvent::Jump) {
      while (piece_of_label.size() <= uint32_t(x.place))
        piece_of_label.push(none);
      piece_of_label[x.place] = 0;
    }
  pieces.push({0, 0, 0, 0, false, false, none});
  bool is_reached = true;
  uint32_t kept = 0;
  for (ValueEvent x : events) {
    if (x.kind == ValueEvent::Label) {
      const bool is_target = uint32_t(x.place) < piece_of_label.size() && piece_of_label[x.place] != none;
      if (!is_target && is_reached)
        continue;
      pieces.back().end_event = kept;
      const uint32_t p = pieces.push({kept, 0, 0, 0, false, false, none});
      if (is_target)
        piece_of_label[x.place] = p;
      is_reached = true;
    }
    is_reached &= x.kind != ValueEvent::End;
    events[kept++] = x;
  }
  events.shrink(kept);
  pieces.back().end_event = kept;
  for (uint32_t i = 0; i != pieces.size(); ++i) {
    Piece &p = pieces[i];
    p.first_successor = successors.size();
    bool goes_on = i + 1 != pieces.size();
    for (uint32_t e = p.first_event; e != p.end_event; ++e) {
      goes_on &= events[e].kind != ValueEvent::End;
      if (events[e].kind == ValueEvent::Jump) {
        // A loop inside an op has no label: 0.
        events[e].place = piece_of_label[events[e].place];
        successors.push(events[e].place);
      }
    }
    if (goes_on)
      successors.push(i + 1);
    p.end_successor = successors.size();
  }
}

// The current state is that on another way to `p`.
void PlaceFinder::flowTo(Piece &p) {
  const uint32_t old = p.state;
  if (p.is_reached)
    p.state = arrays.merge(old, state,
                           [&](uint32_t i, uint32_t a, uint32_t b) { return i >= firstRecord() && isSame(a, b); });
  else
    p.state = state, arrays.share();
  p.is_changed |= !p.is_reached || p.state != old;
  p.is_reached = true;
}

// Finds the states of the pieces. In reverse postorder, most are final at the first visit.
void PlaceFinder::solve() {
  OwnedVec<uint32_t> postorder;
  struct Visit {
    uint32_t piece, next;
  };
  OwnedVec<Visit> stack;
  OwnedVec<bool> is_visited;
  is_visited.assign(pieces.size(), false);
  is_visited[0] = true;
  stack.push({0, pieces[0].first_successor});
  while (!stack.empty()) {
    Visit &v = stack.back();
    if (v.next == pieces[v.piece].end_successor) {
      postorder.push(v.piece);
      stack.pop();
    } else if (const uint32_t s = successors[v.next++]; !std::exchange(is_visited[s], true)) {
      stack.push({s, pieces[s].first_successor});
    }
  }
  pieces[0].is_reached = pieces[0].is_changed = true;
  for (bool changed = true; changed && !arrays.isFull();) {
    changed = false;
    for (uint32_t i = postorder.size(); i--;) {
      Piece &p = pieces[postorder[i]];
      if (!std::exchange(p.is_changed, false))
        continue;
      changed = true;
      state = p.state;
      arrays.share();
      bool goes_on = postorder[i] + 1 != pieces.size();
      for (uint32_t e = p.first_event; e != p.end_event; ++e) {
        goes_on &= events[e].kind != ValueEvent::End;
        if (events[e].kind != ValueEvent::Jump)
          apply(events[e]);
        else if (events[e].place)
          flowTo(pieces[events[e].place]);
      }
      if (goes_on)
        flowTo(pieces[postorder[i] + 1]);
    }
  }
  if (arrays.isFull())
    for (Piece &p : pieces)
      p.state = none;
}

void PlaceFinder::setState(uint32_t to, uint32_t offset) {
  const uint32_t from = std::exchange(state, to);
  if (writes_places)
    arrays.forEachDifference(from, to, [&](uint32_t i) {
      if (i >= firstRecord())
        return update(i - firstRecord(), offset);
      updateValue(arrays.get(from, i), offset);
      updateValue(arrays.get(to, i), offset);
    });
}

void PlaceFinder::open(uint32_t part, uint32_t offset, uint32_t place, uint32_t record) {
  Part &p = parts[part];
  // A jump may leave the scope while the variable has a place.
  const uint32_t end = std::min(offset, scopeEnd(f.allRecords()[p.record].instance));
  if (p.place != none && p.begin < end) {
    const DebugRecord &r = f.allRecords()[p.placed_record];
    VariablePlace x{};
    if (p.place == fixed) {
      x = *knownPlace(r);
    } else {
      const bool is_register = p.place < num_registers;
      x = {f.instance(r.instance),
           0,
           0,
           r.fragment_begin / 8,
           r.fragment_size / 8,
           is_register ? VariablePlace::Register : VariablePlace::FrameWord,
           r.is_indirect,
           is_register ? int32_t(p.place) : words[p.place - num_registers],
           int64_t(r.offset + r.pointee_offset)};
    }
    x.begin = p.begin, x.end = end;
    VariablePlace *last = p.last != none ? &places[p.last] : nullptr;
    if (last && last->end == x.begin && last->kind == x.kind && last->place == x.place && last->offset == x.offset &&
        last->is_address == x.is_address)
      last->end = end;
    else
      p.last = places.push(x);
  }
  p.place = place, p.begin = offset, p.placed_record = record;
}

// Finds the place of a part after a change.
void PlaceFinder::update(uint32_t part, uint32_t offset) {
  if (!writes_places)
    return;
  const Part &p = parts[part];
  const uint32_t record = recordOf(part);
  uint32_t place = none;
  if (record != none) {
    const uint32_t v = uint32_t(values[record]);
    const bool is_same = p.place != none && (record == p.placed_record || isSame(record, p.placed_record));
    if (is_same && (p.place == fixed || arrays.get(state, p.place) == v))
      return;
    if (is_fixed[record]) {
      place = fixed;
    } else {
      // The words come first: they are right for longer.
      for (uint32_t link = holders_of[OpId(v)]; link != none; link = holder_links[link].next)
        if (const uint32_t h = holder_links[link].holder;
            arrays.get(state, h) == v && (place == none || (place < num_registers && h >= num_registers)))
          place = h;
    }
  }
  if (place != p.place || place != none)
    open(part, offset, place, record);
}

void PlaceFinder::updateValue(uint32_t v, uint32_t offset) {
  if (v == none || !writes_places)
    return;
  for (uint32_t r = records_of_value[OpId(v)]; r != none; r = next_of_value[r])
    if (part_of[r] != none && recordOf(part_of[r]) == r)
      update(part_of[r], offset);
}

void PlaceFinder::setHolder(uint32_t holder, uint32_t v, uint32_t offset) {
  const uint32_t old = arrays.get(state, holder);
  if (old == v)
    return;
  arrays.set(state, holder, v);
  updateValue(old, offset);
  updateValue(v, offset);
}

void PlaceFinder::apply(const ValueEvent &x) {
  const std::span<const DebugRecord> records = f.allRecords();
  const uint32_t v = hasValue(x) ? uint32_t(x.value) : none;
  switch (x.kind) {
  case ValueEvent::Define:
    for (uint32_t link = holders_of[x.value]; link != none; link = holder_links[link].next)
      if (const uint32_t h = holder_links[link].holder; arrays.get(state, h) == v)
        arrays.set(state, h, none);
    for (uint32_t r = records_of_value[x.value]; r != none; r = next_of_value[r])
      if (const uint32_t p = part_of[r]; p != none && recordOf(p) == r)
        setRecord(p, none, x.offset);
    break;
  case ValueEvent::Register:
  case ValueEvent::Frame:
    setHolder(x.place, v, x.offset);
    break;
  case ValueEvent::Clobber:
    arrays.forEachOfFirst(state, [&](uint32_t r) {
      if (r >= 32 || !(uint32_t(x.place) >> r & 1))
        setHolder(r, none, x.offset);
    });
    break;
  case ValueEvent::Record: {
    const uint32_t i = x.place < 0 ? ~x.place : x.place;
    const DebugRecord &r = records[i];
    for (uint32_t p = first_part[r.instance]; p != none; p = parts[p].next)
      if (p != part_of[i] && overlap(records[parts[p].record], r))
        setRecord(p, none, x.offset);
    const bool is_known = x.place >= 0 && (is_fixed[i] || (values[i] != OpId::None && holders_of[values[i]] != none));
    setRecord(part_of[i], is_known ? i : none, x.offset);
    break;
  }
  case ValueEvent::EndOfScope:
    for (uint32_t p = first_part[x.place]; p != none; p = parts[p].next)
      setRecord(p, none, x.offset);
    break;
  case ValueEvent::Label:
  case ValueEvent::Jump:
  case ValueEvent::End:
    break;
  }
}

void PlaceFinder::run() {
  findScopes();
  // The common case at -O0: each variable has its memory.
  if (!needsValueEvents(f) && f.allRecords().size() == f.numInstances()) {
    for (const DebugRecord &r : f.allRecords())
      if (!r.is_erased && scopeEnd(r.instance))
        if (const std::optional<VariablePlace> place = knownPlace(r))
          places.push(*place);
    return;
  }
  findParts();
  if (parts.empty())
    return;
  dropEvents();
  findPieces();
  arrays.start(firstRecord() + parts.size());
  solve();
  state = none;
  writes_places = true;
  for (const Piece &p : pieces) {
    arrays.share();
    if (p.first_event != p.end_event)
      setState(p.state, events[p.first_event].offset);
    for (uint32_t e = p.first_event; e != p.end_event; ++e)
      apply(events[e]);
  }
  setState(none, code_size);
}

void findVariablePlaces(const Func &f, const ModuleInfo &m, OwnedVec<ValueEvent> &events, uint32_t code_size,
                        const FrameAddressFn &frame_address, FunctionCode &code, const OwnedVec<OpId, OpId> &leaders) {
  PlaceFinder(f, m, events, code_size, frame_address, code, leaders).run();
}
} // namespace lamvil
