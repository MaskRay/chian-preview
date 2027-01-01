//===- MIRText.cpp - The text of machine functions, for people ------------===//
#include "Machine/MIRText.h"

namespace lamvil::mir {
static std::string describe(const Constraint &c, const MIFunction &f) {
  static constexpr const char *parts[] = {"", ".8", ".16", ".32"};
  if (!c.isRegister())
    return c.isState() ? "state" : "none";
  std::string text = c.kind == Constraint::RegClass ? getClassName(c.reg_class) : "";
  if (c.reg)
    text += std::string("$") + f.register_names[c.reg];
  text += parts[c.sub_reg];
  if (c.tied_to >= 0)
    text += " tied " + std::to_string(c.tied_to);
  return text;
}

std::string describe(const Value &v) { return (v.type.isState() ? "s" : "%") + std::to_string(v.id); }

static std::string describe(const Operand &o) {
  if (!o.get())
    return "null";
  return isArbitrary(o.get()) ? "_" : describe(*o.get()) + ":" + mir::describe(o.c, o.get()->owner->getFunction());
}

static std::string describe(const ConstantAddress &a) {
  static constexpr const char *kinds[] = {"", "@", "constant ", "slot ", "table "};
  std::string text = kinds[a.symbol_kind];
  if (a.object)
    text += std::to_string(a.object->id);
  else if (a.table_block)
    text += std::to_string(a.table_block->number);
  else if (a.symbol_kind)
    text += std::to_string(a.symbol);
  return a.offset || text.empty() ? text + "+" + std::to_string(a.offset) : text;
}

std::string describe(const Operation &op) {
  std::string text;
  for (const Value *r : op.results)
    text += describe(*r) + ":" + mir::describe(r->type, op.getFunction()) +
            (r->number + 1 == op.results.size() ? " = " : ", ");
  text += op.name->name;
  for (unsigned i = 0, e = op.name->fields.size(); i != e; ++i) {
    const Property &p = op.props[i];
    if (op.name->fields[i].kind == PropertyKind::Clobbers) {
      text += " clobbers";
      forEachUnit(p.units, [&](unsigned reg) { text += std::string(" ") + op.getFunction().register_names[reg]; });
    } else if (op.name->fields[i].kind == PropertyKind::Address) {
      auto reg = [&](int n) { return n < 0 ? std::string() : " + #" + std::to_string(n); };
      text += std::string(p.address.segment == Segment::FS   ? " fs:["
                          : p.address.segment == Segment::GS ? " gs:["
                                                             : " [") +
              mir::describe(p.address.address) + reg(p.address.base) + reg(p.address.index);
      text += p.address.index < 0 ? "]"
                                  : " * " + std::to_string(p.address.scale) +
                                        (p.address.extension ? " ext" + std::to_string(p.address.extension) : "") + "]";
    } else if (op.name->fields[i].kind == PropertyKind::ConditionCode) {
      text += " cc" + std::to_string(p.condition_code);
    } else {
      text += " " + (p.is_address || op.name->fields[i].kind == PropertyKind::ConstantAddress
                         ? mir::describe(p.address.address)
                         : std::to_string(p.integer));
    }
  }
  for (const Operand *o : op.operands)
    text += (o->number ? ", " : " ") + mir::describe(*o);
  return text;
}

std::string describe(const Block &b) {
  std::string text = "bb" + std::to_string(b.number) + (b.props.landing_pad ? " (landing pad)" : "");
  for (const Value *a : b.arguments)
    text += (a->number ? ", " : "(") + describe(*a) + ":" + mir::describe(a->type, b.getFunction());
  text += b.arguments.empty() ? ":\n" : "):\n";
  for (const Operation *op : b.operations)
    text += "  " + describe(*op) + "\n";
  for (const BlockEdge *edge : b.outs) {
    text += "  -> bb" + std::to_string(edge->dest->number);
    for (const Operand *o : edge->operands)
      text += (o->number ? ", " : "(") + mir::describe(*o);
    text += edge->operands.empty() ? "\n" : ")\n";
  }
  return text;
}

std::string describe(const MIFunction &f) {
  std::string text;
  for (const Block *b : f.blocks)
    text += describe(*b);
  return text;
}
} // namespace lamvil::mir
