//===- VariablePlaces.cpp - Finds where variables are in the code ---------===//
// The state is a set of facts: which register or word of the frame has which
// value, and what the last record of a part of a variable says. A variable has a
// place where one has the value of its record. At a label, only the facts that
// hold on all ways to it hold.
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
class PlaceFinder {
  static constexpr uint32_t none = ~0u;
  static constexpr uint32_t num_registers = 64;

  const Func &f;
  const ModuleInfo &m;
  OwnedVec<ValueEvent> &events;
  const uint32_t code_size;
  const FrameAddressFn &frame_address;
  const ValueHistory &history;
  FunctionCode &code;
  std::span<const CodeEvent> code_events;
  OwnedVec<VariablePlace> &places;

  // Bits of a variable that records name.
  struct Part {
    // The first record of it.
    uint32_t record;
    // The next one of the same instance.
    uint32_t next;
    // Its facts.
    uint32_t first_claim, end_claim;
    // The current place: a fact about a holder, `fixed`, `known`, or none; and since when.
    uint32_t place, begin;
    // The fact that led to it.
    uint32_t placed_claim;
    // The last one in `places`, or none.
    uint32_t last;
  };
  static constexpr uint32_t fixed = ~1u, known = ~2u;
  OwnedVec<Part> parts;
  // By instance.
  OwnedVec<uint32_t> first_part;
  // By record: none if it says nothing.
  OwnedVec<uint32_t> part_of;
  // By record: whether it has a knownPlace().
  OwnedVec<bool> is_fixed;
  // By record: the name of its value in the events, or None if it has none.
  OwnedVec<OpId> values;
  OwnedVec<bool, OpId> is_recorded;
  // By value: one of ValueHistory::known, or none.
  OwnedVec<uint32_t, OpId> known_of;
  // By value: one of ValueHistory::sums, or none.
  OwnedVec<uint32_t, OpId> sum_of;

  // By inlined call: where its code ends, or 0 if it has none.
  OwnedVec<uint32_t> call_ends;

  // Holders are registers, and behind them the words of the frame.
  OwnedVec<int32_t> words;
  // The first facts, sorted by holder: one has a value. Then come the claims, sorted by part: `record` or one that says
  // the same is the last one of the part.
  struct Holding {
    uint32_t holder;
    OpId value;
    // The next one with the same value.
    uint32_t next;
  };
  OwnedVec<Holding> holdings;
  struct Claim {
    uint32_t record, part, next;
  };
  OwnedVec<Claim> claims;
  // By holder and behind the last one: its first fact.
  OwnedVec<uint32_t> holder_begin;
  // By op: the first one with this value.
  OwnedVec<uint32_t, OpId> holdings_of, claims_of;
  // By record: its fact, or none.
  OwnedVec<uint32_t> claim_of;

  uint32_t num_words = 0;
  static constexpr uint64_t max_words = 1 << 23;
  OwnedVec<uint64_t> state, previous;
  // By piece: what holds at the start on all ways to it that were seen. Empty if that is too much.
  OwnedVec<uint64_t> states;
  // The code from a label on, up to the next one or the end.
  struct Piece {
    uint32_t first_event, end_event;
    // Of `successors`.
    uint32_t first_successor, end_successor;
    // Whether a way to it was seen, and whether its state is new since the last visit.
    bool is_reached, is_changed;
  };
  OwnedVec<Piece> pieces;
  OwnedVec<uint32_t> successors;
  bool has_loop = false, writes_places = false;

  bool isSet(uint32_t fact) const { return state[fact / 64] >> fact % 64 & 1; }
  // Word `i` of the state, with only the facts from `begin` to `end`, some of which are in it.
  uint64_t wordOf(uint32_t i, uint32_t begin, uint32_t end) const {
    uint64_t bits = state[i];
    if (begin > i * 64)
      bits &= ~uint64_t(0) << begin % 64;
    if (end - i * 64 < 64)
      bits &= ~(~uint64_t(0) << end % 64);
    return bits;
  }
  // The place of the value of record `i` that does not depend on the code, or null. Expressions have 8 bytes.
  const ValuePlace *knownValue(uint32_t i) const {
    const DebugRecord &r = f.allRecords()[i];
    const uint32_t k = bytesOfValue(f, m, r) <= 8 ? known_of[values[i]] : none;
    // For a variable of an inlined call, gdb 18 evaluates what the caller passed in the frame of this function and not
    // in that of the caller (push_dwarf_reg_entry_value()), which gives a wrong value.
    if (k == none ||
        (history.known[k].place.kind == ValuePlace::EntryValue && callOf(f.instance(r.instance).loc) != none))
      return nullptr;
    return &history.known[k].place;
  }
  bool hasValue(const ValueEvent &x) const { return x.value != OpId::None && is_recorded[x.value]; }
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
  void findClaims();
  ValuePlace placeOfHolder(uint32_t holder) const;
  void addCall(const ValueEvent &x);
  void clear(uint32_t begin, uint32_t end, uint32_t kept, uint32_t offset);
  void set(uint32_t fact, uint32_t offset);
  void apply(const ValueEvent &x);
  void flowTo(uint32_t piece);
  void walk(uint32_t piece, bool flows);
  void solve();
  void setState(const uint64_t *to, uint32_t offset);
  void hasChanged(uint32_t fact, uint32_t offset);
  void update(uint32_t part, uint32_t offset);
  void open(uint32_t part, uint32_t offset, uint32_t place, uint32_t claim);

public:
  PlaceFinder(const Func &f, const ModuleInfo &m, ValueHistory &history, uint32_t code_size,
              const FrameAddressFn &frame_address, FunctionCode &code)
      : f(f), m(m), events(history.events), code_size(code_size), frame_address(frame_address), history(history),
        code(code), code_events(code.events.begin(), code.events.size()), places(code.variables) {}
  void run();
};
} // namespace

// The place of what a record says if it does not depend on where values are.
std::optional<VariablePlace> PlaceFinder::knownPlace(const DebugRecord &r) const {
  VariablePlace p{{VariablePlace::Constant, false, 0, 0}, f.instance(r.instance), 0,
                  VariablePlace::whole_function,          r.fragment_begin / 8,   r.fragment_size / 8};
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
  is_recorded.assign(history.num_values, !history.calls.empty());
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
      p = parts.push({i, first_part[r.instance], 0, 0, none, 0, none, none});
      first_part[r.instance] = p;
    }
    part_of[i] = p;
    if (bytesOfValue(f, m, r)) {
      const OpId v = history.leaders.empty() ? r.value : history.leaders[r.value];
      if (v == OpId::None)
        continue;
      values[i] = v, is_recorded[v] = true;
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
  holdings_of.assign(history.num_values, none);
  known_of.assign(history.num_values, none);
  for (uint32_t i = history.known.size(); i--;)
    known_of[history.known[i].value] = i;
  sum_of.assign(history.num_values, none);
  for (uint32_t i = 0; i != history.sums.size(); ++i)
    sum_of[history.sums[i].value] = i;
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
    case ValueEvent::Call:
    case ValueEvent::EndOfScope:
      break;
    }
    // Behind the labels there, to which the code may jump, and behind its last jump, which may lead back into it.
    for (; num_ended != ends.size() && x.kind != ValueEvent::Label &&
           ends[num_ended].offset + (x.kind == ValueEvent::Jump) <= x.offset;
         ++num_ended)
      kept.push({x.offset, ValueEvent::EndOfScope, OpId::None, int32_t(ends[num_ended].instance)});
    if (x.kind == ValueEvent::Frame || x.kind == ValueEvent::Register) {
      uint32_t i = none;
      if (has_value) {
        i = holdings_of[x.value];
        while (i != none && holdings[i].holder != uint32_t(x.place))
          i = holdings[i].next;
        if (i == none) {
          i = holdings.push({uint32_t(x.place), x.value, holdings_of[x.value]});
          holdings_of[x.value] = i;
        }
      }
      x.value = OpId(i);
    }
    kept.push(x);
  }
  std::swap(events, kept);

  holder_begin.assign(num_registers + words.size() + 2, 0);
  for (const Holding &h : holdings)
    ++holder_begin[h.holder + 2], holdings_of[h.value] = none;
  for (uint32_t i = 1; i != holder_begin.size(); ++i)
    holder_begin[i] += holder_begin[i - 1];
  OwnedVec<uint32_t> number;
  OwnedVec<Holding> sorted;
  sorted.extend(holdings.size());
  for (const Holding &h : holdings) {
    const uint32_t i = holder_begin[h.holder + 1]++;
    number.push(i);
    sorted[i] = h;
  }
  std::swap(holdings, sorted);
  // The words come first: they are right for longer.
  for (uint32_t i = 0; i != holdings.size(); ++i)
    holdings[i].next = std::exchange(holdings_of[holdings[i].value], i);
  for (ValueEvent &x : events)
    if ((x.kind == ValueEvent::Frame || x.kind == ValueEvent::Register) && x.value != OpId::None)
      x.value = OpId(number[uint32_t(x.value)]);
}

void PlaceFinder::findClaims() {
  const std::span<const DebugRecord> records = f.allRecords();
  // Those that are equal here have the same place wherever they have one.
  auto key = [&](uint32_t i) {
    const DebugRecord &r = records[i];
    const bool is_named = values[i] != OpId::None;
    return std::tuple(part_of[i], is_named, is_named ? values[i] : r.value, r.offset, r.is_indirect, r.pointee_offset);
  };
  OwnedVec<uint32_t> order;
  for (uint32_t i = 0; i != records.size(); ++i)
    if (part_of[i] != none &&
        (is_fixed[i] || (values[i] != OpId::None && (holdings_of[values[i]] != none || knownValue(i)))))
      order.push(i);
  std::ranges::sort(order, [&](uint32_t a, uint32_t b) {
    const auto x = key(a), y = key(b);
    return x != y ? x < y : a < b;
  });
  claim_of.assign(records.size(), none);
  claims_of.assign(history.num_values, none);
  for (uint32_t i : order) {
    if (claims.empty() || key(claims.back().record) != key(i)) {
      const uint32_t c = claims.push({i, part_of[i], none}), fact = holdings.size() + c;
      if (values[i] != OpId::None)
        claims[c].next = std::exchange(claims_of[values[i]], c);
      Part &p = parts[part_of[i]];
      if (!p.end_claim)
        p.first_claim = fact;
      p.end_claim = fact + 1;
    }
    claim_of[i] = holdings.size() + claims.size() - 1;
  }
  num_words = (holdings.size() + claims.size() + 63) / 64;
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
  pieces.push({0, 0, 0, 0, false, false});
  bool is_reached = true;
  uint32_t kept = 0;
  for (ValueEvent x : events) {
    if (x.kind == ValueEvent::Label) {
      const bool is_target = uint32_t(x.place) < piece_of_label.size() && piece_of_label[x.place] != none;
      if (!is_target && is_reached)
        continue;
      pieces.back().end_event = kept;
      const uint32_t p = pieces.push({kept, 0, 0, 0, false, false});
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
        has_loop |= events[e].place && events[e].place <= int32_t(i);
      }
    }
    if (goes_on)
      successors.push(i + 1);
    p.end_successor = successors.size();
  }
}

// The current state is that on another way to `piece`.
void PlaceFinder::flowTo(uint32_t piece) {
  Piece &p = pieces[piece];
  uint64_t *const to = &states[piece * num_words];
  if (!p.is_reached) {
    std::copy(state.begin(), state.end(), to);
    p.is_reached = p.is_changed = true;
    return;
  }
  uint64_t lost = 0;
  for (uint32_t i = 0; i != num_words; ++i)
    lost |= to[i] & ~state[i], to[i] &= state[i];
  p.is_changed |= lost != 0;
}

void PlaceFinder::walk(uint32_t piece, bool flows) {
  bool goes_on = piece + 1 != pieces.size();
  for (uint32_t e = pieces[piece].first_event; e != pieces[piece].end_event; ++e) {
    goes_on &= events[e].kind != ValueEvent::End;
    if (events[e].kind != ValueEvent::Jump)
      apply(events[e]);
    else if (flows && events[e].place)
      flowTo(events[e].place);
  }
  if (flows && goes_on)
    flowTo(piece + 1);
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
  pieces[0].is_changed = true;
  for (bool changed = true; changed;) {
    changed = false;
    for (uint32_t i = postorder.size(); i--;)
      if (const uint32_t piece = postorder[i]; std::exchange(pieces[piece].is_changed, false)) {
        changed = true;
        const uint64_t *const from = &states[piece * num_words];
        std::copy(from, from + num_words, state.begin());
        walk(piece, true);
      }
  }
}

// `to`: null if nothing holds.
void PlaceFinder::setState(const uint64_t *to, uint32_t offset) {
  std::swap(state, previous);
  for (uint32_t i = 0; i != num_words; ++i)
    state[i] = to ? to[i] : 0;
  for (uint32_t i = 0; i != num_words; ++i)
    for (uint64_t bits = state[i] ^ previous[i]; bits; bits &= bits - 1)
      hasChanged(i * 64 + std::countr_zero(bits), offset);
}

void PlaceFinder::open(uint32_t part, uint32_t offset, uint32_t place, uint32_t claim) {
  Part &p = parts[part];
  // A jump may leave the scope while the variable has a place.
  const uint32_t end = std::min(offset, scopeEnd(f.allRecords()[p.record].instance));
  if (p.place != none && p.begin < end) {
    const DebugRecord &r = f.allRecords()[claims[p.placed_claim - holdings.size()].record];
    VariablePlace x{};
    if (p.place == fixed) {
      x = *knownPlace(r);
    } else {
      x = {p.place == known ? *knownValue(claims[p.placed_claim - holdings.size()].record)
                            : placeOfHolder(holdings[p.place].holder),
           f.instance(r.instance),
           0,
           0,
           r.fragment_begin / 8,
           r.fragment_size / 8};
      x.is_address = r.is_indirect, x.offset += r.offset + r.pointee_offset;
    }
    x.begin = p.begin, x.end = end;
    VariablePlace *last = p.last != none ? &places[p.last] : nullptr;
    if (last && last->end == x.begin && last->kind == x.kind && last->place == x.place && last->offset == x.offset &&
        last->is_address == x.is_address)
      last->end = end;
    else
      p.last = places.push(x);
  }
  p.place = place, p.begin = offset, p.placed_claim = claim;
}

// Finds the place of a part after a change.
void PlaceFinder::update(uint32_t part, uint32_t offset) {
  const Part &p = parts[part];
  uint32_t claim = none, place = none;
  for (uint32_t i = p.first_claim / 64; claim == none && i * 64 < p.end_claim; ++i)
    if (const uint64_t bits = wordOf(i, p.first_claim, p.end_claim))
      claim = i * 64 + std::countr_zero(bits);
  if (claim != none) {
    if (claim == p.placed_claim && p.place != none && (p.place == fixed || (p.place != known && isSet(p.place))))
      return;
    const uint32_t record = claims[claim - holdings.size()].record;
    if (is_fixed[record])
      place = fixed;
    else
      for (place = holdings_of[values[record]]; place != none && !isSet(place);)
        place = holdings[place].next;
    if (place == none && knownValue(record))
      place = known;
  }
  if (place != p.place || place != none)
    open(part, offset, place, claim);
}

void PlaceFinder::hasChanged(uint32_t fact, uint32_t offset) {
  if (fact >= holdings.size())
    return update(claims[fact - holdings.size()].part, offset);
  for (uint32_t c = claims_of[holdings[fact].value]; c != none; c = claims[c].next)
    if (isSet(holdings.size() + c))
      update(claims[c].part, offset);
}

ValuePlace PlaceFinder::placeOfHolder(uint32_t holder) const {
  return holder < num_registers ? ValuePlace{ValuePlace::Register, false, int32_t(holder), 0}
                                : ValuePlace{ValuePlace::FrameWord, false, words[holder - num_registers], 0};
}

// Describes the arguments by what the function that is called does not change. Before a tail call, the frame is gone.
void PlaceFinder::addCall(const ValueEvent &x) {
  const ValueHistory::Call &call = history.calls[x.place];
  CallSite site{x.offset + 1, call.symbol, call.is_tail, false, code.call_arguments.size(), 0};
  // Returns where the caller still has `v` during the call.
  auto find_kept = [&](OpId v) {
    const ValuePlace *constant = known_of[v] != none ? &history.known[known_of[v]].place : nullptr;
    std::optional<ValuePlace> place;
    for (uint32_t h = holdings_of[v]; h != none && !place && !call.is_tail; h = holdings[h].next)
      if (const uint32_t holder = holdings[h].holder;
          isSet(h) && (holder >= num_registers || (holder < 32 && call.kept >> holder & 1)))
        place = placeOfHolder(holder);
    // Of an entry value, a debugger has to ask the next caller.
    if (constant && (!place || constant->kind != ValuePlace::EntryValue))
      place = *constant;
    return place;
  };
  for (uint32_t i = 0; i != call.num_registers; ++i) {
    const Reg r = history.registers[call.first_register + i];
    uint32_t held = holder_begin[r];
    while (held != holder_begin[r + 1] && !isSet(held))
      ++held;
    if (held == holder_begin[r + 1])
      continue;
    const OpId v = holdings[held].value;
    std::optional<ValuePlace> place = find_kept(v);
    if (const uint32_t s = sum_of[v]; !place && s != none) {
      place = find_kept(history.sums[s].base);
      if (place)
        place->offset += history.sums[s].addend;
    }
    if (!place || (call.is_tail && place->kind == ValuePlace::FrameAddress))
      continue;
    site.has_target |= !i && call.has_target;
    code.call_arguments.push({r, *place});
  }
  site.num_arguments = code.call_arguments.size() - site.first_argument;
  code.calls.push(site);
  // Debuggers show a frame for a tail call, too, and look at the last byte of the jump for its variables.
  if (call.is_tail)
    clear(0, holder_begin[num_registers + words.size()], none, x.offset);
}

// Ends the facts from `begin` to `end`, but for `kept`.
void PlaceFinder::clear(uint32_t begin, uint32_t end, uint32_t kept, uint32_t offset) {
  for (uint32_t i = begin / 64; i * 64 < end; ++i) {
    uint64_t bits = wordOf(i, begin, end);
    if (kept / 64 == i)
      bits &= ~(uint64_t(1) << kept % 64);
    state[i] ^= bits;
    if (writes_places)
      for (; bits; bits &= bits - 1)
        hasChanged(i * 64 + std::countr_zero(bits), offset);
  }
}

void PlaceFinder::set(uint32_t fact, uint32_t offset) {
  if (isSet(fact))
    return;
  state[fact / 64] |= uint64_t(1) << fact % 64;
  if (writes_places)
    hasChanged(fact, offset);
}

void PlaceFinder::apply(const ValueEvent &x) {
  switch (x.kind) {
  case ValueEvent::Register:
  case ValueEvent::Frame:
    clear(holder_begin[x.place], holder_begin[x.place + 1], uint32_t(x.value), x.offset);
    if (x.value != OpId::None)
      set(uint32_t(x.value), x.offset);
    break;
  case ValueEvent::Clobber: {
    uint32_t first = 0;
    for (uint32_t kept = x.place; kept; kept &= kept - 1) {
      const uint32_t r = std::countr_zero(kept);
      clear(holder_begin[first], holder_begin[r], none, x.offset);
      first = r + 1;
    }
    clear(holder_begin[first], holder_begin[num_registers], none, x.offset);
    break;
  }
  case ValueEvent::Record: {
    const DebugRecord &r = f.allRecords()[x.place < 0 ? ~x.place : x.place];
    const uint32_t claim = x.place < 0 ? none : claim_of[x.place];
    for (uint32_t p = first_part[r.instance]; p != none; p = parts[p].next)
      if (overlap(f.allRecords()[parts[p].record], r))
        clear(parts[p].first_claim, parts[p].end_claim, claim, x.offset);
    if (claim != none)
      set(claim, x.offset);
    break;
  }
  case ValueEvent::EndOfScope:
    for (uint32_t p = first_part[x.place]; p != none; p = parts[p].next)
      clear(parts[p].first_claim, parts[p].end_claim, none, x.offset);
    break;
  case ValueEvent::Call:
    if (writes_places)
      addCall(x);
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
  const bool has_calls = !history.calls.empty();
  if (!has_calls && !needsValueEvents(f) && f.allRecords().size() == f.numInstances()) {
    for (const DebugRecord &r : f.allRecords())
      if (!r.is_erased && scopeEnd(r.instance))
        if (const std::optional<VariablePlace> place = knownPlace(r))
          places.push(*place);
    return;
  }
  findParts();
  if (parts.empty() && !has_calls)
    return;
  dropEvents();
  findClaims();
  if (claims.empty() && !has_calls)
    return;
  findPieces();
  state.assign(num_words, 0);
  if (uint64_t(pieces.size()) * num_words <= max_words)
    states.extend(pieces.size() * num_words);
  pieces[0].is_reached = !states.empty();
  std::fill_n(states.begin(), pieces[0].is_reached ? num_words : 0, 0);
  const bool is_solved = has_loop && !states.empty();
  if (is_solved)
    solve();
  std::fill(state.begin(), state.end(), 0);
  previous.assign(num_words, 0);
  writes_places = true;
  for (uint32_t i = 0; i != pieces.size(); ++i) {
    const uint32_t first = pieces[i].first_event;
    setState(pieces[i].is_reached ? &states[i * num_words] : nullptr,
             first != events.size() ? events[first].offset : code_size);
    // Without a loop, all ways to a piece have been seen when the walk reaches it.
    walk(i, !is_solved && !states.empty());
  }
  setState(nullptr, code_size);
}

void findVariablePlaces(const Func &f, const ModuleInfo &m, ValueHistory &history, uint32_t code_size,
                        const FrameAddressFn &frame_address, FunctionCode &code) {
  history.num_values = std::max(history.num_values, f.numOps());
  PlaceFinder(f, m, history, code_size, frame_address, code).run();
}
} // namespace lamvil
