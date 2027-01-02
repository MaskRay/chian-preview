//===- ObjectWriter.cpp - What all object files have in common ------------===//
#include "Object/AsmWriter.h"
#include "Object/MachObjectWriter.h"

namespace lamvil {
std::unique_ptr<ObjectWriter> ObjectWriter::create(ModuleInfo &m, const ObjectOptions &options) {
  if (m.target.isMacOS())
    return std::make_unique<MachObjectWriter>(m, options);
  if (options.is_text)
    return std::make_unique<AsmWriter>(m, options);
  return std::make_unique<ElfObjectWriter>(m, options);
}

uint32_t ObjectWriter::constantSymbol(const MConstant &c) {
  auto [it, is_new] = constants.try_emplace(c, m.symbols.size());
  if (is_new) {
    SymbolInfo s{};
    s.is_object = s.is_non_null = s.is_constant = s.is_dso_local = true;
    s.align = std::countr_zero(c.size), s.size = c.size;
    s.data = reinterpret_cast<const uint8_t *>(&it->first.lo);
    m.symbols.push(s);
  }
  return it->second;
}

void ObjectWriter::writeExceptionTable(const FunctionCode &code, ByteWriter &out,
                                       const std::function<void(uint32_t at, uint32_t i)> &relocate) {
  // The actions of a landing pad are a list, which refers to its next element
  // by a relative offset.
  ByteWriter actions, sites, filters;
  OwnedVec<uint32_t> first_action, filter_offsets;
  filter_offsets.assign(code.filters.size(), 0);
  for (uint32_t i = 0; i != code.filters.size(); ++i) {
    filter_offsets[i] = filters.size();
    filters.uleb(code.filters[i]);
  }
  for (const LandingPadInfo &pad : code.pads) {
    std::span<const int32_t> list = code.actions.slice(pad.first_action, pad.num_actions);
    uint32_t next = 0; // offset + 1 of the action that follows
    // The last action comes first.
    for (int32_t action : list) {
      uint32_t offset = actions.size();
      actions.sleb(action < 0 ? -1 - int64_t(filter_offsets[-1 - action]) : action);
      actions.sleb(next ? int64_t(next) - 1 - actions.size() : 0);
      next = offset + 1;
    }
    first_action.push(next);
  }

  // A call that is in no entry and throws ends the program, so there are also
  // entries without landing pad.
  struct Site {
    uint32_t begin, end, pad, action;
  };
  OwnedVec<Site> list;
  OwnedVec<uint32_t> pad_offsets;
  pad_offsets.assign(code.pads.size(), 0);
  for (const CodeEvent &x : code.events)
    if (x.kind == CodeEvent::LandingPad)
      pad_offsets[x.value] = x.offset;
  uint32_t covered = 0, begin = 0;
  bool may_throw = false;
  constexpr uint32_t no_pad = ~0u;
  for (const CodeEvent &x : code.events) {
    if (x.kind == CodeEvent::Throw) {
      may_throw = true;
    } else if (x.kind == CodeEvent::Invoke) {
      if (may_throw)
        list.push({covered, x.offset, no_pad, 0});
      may_throw = false;
      begin = x.offset;
    } else if (x.kind == CodeEvent::InvokeEnd) {
      uint32_t pad = 0;
      // The pad is in the event before.
      for (const CodeEvent *p = &x; p->kind != CodeEvent::Invoke;)
        pad = (--p)->value;
      covered = x.offset;
      if (!list.empty() && list.back().pad == pad)
        list.back().end = x.offset;
      else
        list.push({begin, x.offset, pad, first_action[pad]});
    }
  }
  if (may_throw)
    list.push({covered, code.bytes.size(), no_pad, 0});
  for (const Site &s : list) {
    sites.uleb(s.begin);
    sites.uleb(s.end - s.begin);
    sites.uleb(s.pad == no_pad ? 0 : pad_offsets[s.pad]);
    sites.uleb(s.action);
  }

  bool has_types = !code.catch_types.empty() || !code.filters.empty();
  out.u8(omit);
  out.u8(has_types ? indirect | pcrel | sdata4 : omit);
  auto uleb_size = [](uint32_t v) { return (std::bit_width(v | 1u) + 6) / 7; };
  uint32_t rest = 1 + uleb_size(sites.size()) + sites.size() + actions.size();
  if (has_types) {
    // The list of types is aligned, and the size of its offset depends on the
    // padding before it.
    uint32_t size = rest + 4 * code.catch_types.size(), padding = 0;
    while ((out.size() + uleb_size(size + padding) + rest + padding) % 4)
      ++padding;
    out.uleb(size + padding);
    rest = padding;
  }
  out.u8(uleb128);
  out.uleb(sites.size());
  out.append(sites.bytes.begin(), sites.size());
  out.append(actions.bytes.begin(), actions.size());
  if (has_types) {
    out.fill(rest);
    for (uint32_t i = code.catch_types.size(); i--;) {
      if (code.catch_types[i] != ~0u)
        relocate(out.size(), i);
      out.u32(0);
    }
    out.append(filters.bytes.begin(), filters.size());
  }
}
} // namespace lamvil
