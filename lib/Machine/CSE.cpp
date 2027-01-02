//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Common subexpression elimination over a function. What is equal, and what
// merging two operations means, is up to a CSEPolicy.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"

namespace lamvil::mir {
CSEPolicy::~CSEPolicy() = default;

// Sets `order` to the operations of b, each in front of its readers in b: the
// reverse of a depth-first postorder along them, in the order of the list.
static void findReversePostOrder(const Block &b, IdSet &seen, OwnedVec<Operation *> &order) {
  order.clear();
  struct Frame {
    Operation *op;
    // Its readers that are still to be visited.
    unsigned next, end;
  };
  SmallVector<Frame, 16> stack;
  // The readers of the operations on the stack.
  SmallVector<Operation *, 32> readers;
  auto push = [&](Operation &op) {
    const unsigned first = readers.size();
    for (Value *r : op.results)
      for (Operand &use : r->uses()) {
        // An edge is read by the terminator of its source.
        Operation *reader = use.getOperation();
        if (!reader)
          reader = use.getEdge()->source->getTerminator();
        if (reader != &op && reader->parent == &b)
          readers.push_back(reader);
      }
    stack.push_back({&op, first, unsigned(readers.size())});
  };
  order.reserve(b.operations.size());
  for (Operation *root : b.operations) {
    if (!seen.insert(root))
      continue;
    push(*root);
    while (!stack.empty()) {
      Frame &top = stack.back();
      Operation *found = nullptr;
      while (top.next != top.end && !found) {
        Operation *reader = readers[top.next++];
        if (seen.insert(reader))
          found = reader;
      }
      if (found) {
        push(*found);
        continue;
      }
      order.push(top.op);
      stack.pop_back();
      readers.truncate(stack.empty() ? 0 : stack.back().end);
    }
  }
  std::reverse(order.begin(), order.end());
}

static void addConstraint(CSEKey &key, const Constraint &c) {
  key.add(c.kind | c.sub_reg << 8 | c.reg_class << 16 | uint64_t(c.reg) << 24 | uint64_t(uint16_t(c.tied_to)) << 32);
}

void CSEKey::addOpcodeAndProperties(const Operation &op) {
  addPointer(op.name);
  add(op.operands.size());
  for (Operand *o : op.operands)
    addConstraint(*this, o->c);
  addProperties(op);
}

void CSEKey::addProperties(const Operation &op) {
  for (unsigned i = 0, e = op.name->fields.size(); i != e; ++i) {
    const Property &p = op.props[i];
    const AddressMode &address = p.address;
    add(p.integer);
    add(p.is_address | address.has_address << 1 | unsigned(address.segment) << 2 | p.condition_code << 8 |
        unsigned(address.address.relocation) << 16 | unsigned(address.address.symbol_kind) << 24 |
        uint64_t(address.address.symbol) << 32);
    if (p.is_address || address.has_address || op.name->fields[i].kind == PropertyKind::Address) {
      add(address.scale | unsigned(address.extension) << 8);
      add(uint32_t(address.base) | uint64_t(uint32_t(address.index)) << 32);
      add(address.address.offset);
      addPointer(address.address.object);
      addPointer(address.address.table_block);
    }
    add(p.units.bits);
  }
}

bool StructuralCSE::getKey(const Operation &op, CSEKey &key) const {
  // A terminator is the end of its block, and what is kept on purpose is not
  // for CSE to take away.
  if (op.hasTrait(Trait::Terminator | Trait::Keep | Trait::Distinct))
    return false;
  key.addOpcodeAndProperties(op);
  for (Operand *o : op.operands)
    key.addPointer(o->get());
  return true;
}

Operation *StructuralCSE::merge(Operation &existing, Operation &fresh) {
  replaceOperation(fresh, existing);
  return &existing;
}

void replaceOperation(Operation &op, Operation &replacement) {
  assert(op.results.size() == replacement.results.size());
  for (unsigned i = 0, e = op.results.size(); i != e; ++i) {
    op.results[i]->replaceAllUsesWith(*replacement.results[i]);
    op.getFunction().addTwin(*op.results[i], *replacement.results[i]);
  }
  removeOperation(op);
}

// How many merges of an operation the policy may reject. Each case of a large switch can compute the same expression.
constexpr unsigned max_rejections = 32;

void eliminateCommonSubexpressions(const DomTree &dt, ArrayRef<Block *> preorder, CSEPolicy &policy) {
  // The operations with a key, the latest of them first, by its hash.
  struct Entry {
    Operation *op;
    ArrayRef<uint64_t> key;
    Entry *next;
  };
  Arena entries;
  DenseMap<uint64_t, Entry *> table;
  CSEKey key;
  IdSet seen;
  OwnedVec<Operation *> order;
  for (Block *b : preorder) {
    // Definitions first, so that an operation is looked at once its operands
    // have been merged.
    findReversePostOrder(*b, seen, order);
    for (Operation *op : order) {
      // A merge may have removed it since the order was taken.
      if (!op->parent)
        continue;
      key.clear();
      if (!policy.getKey(*op, key))
        continue;
      uint64_t hash = 0;
      for (uint64_t word : key.get())
        hash = std::rotl((hash ^ word) * 0x9E3779B97F4A7C15, 29);
      Entry *&first = table[hash >> 1];
      bool merged = false;
      unsigned num_rejections = 0;
      for (Entry *e = first; e && !merged && num_rejections != max_rejections; e = e->next) {
        if (!(e->key == key.get()) || (e->op->parent != b && !dt.dominates(e->op->parent, b)))
          continue;
        if (Operation *survivor = policy.merge(*e->op, *op)) {
          e->op = survivor;
          merged = true;
        } else {
          ++num_rejections;
        }
      }
      if (!merged) {
        std::span<const uint64_t> words(key.get().begin(), key.get().size());
        first = entries.create<Entry>(op, ArrayRef<uint64_t>(entries.copy(words)), first);
      }
    }
  }
}
static uint64_t resultClass(const Value &r) {
  if (r.type.kind != Constraint::RegClass)
    return 0;
  return 1 | r.type.reg_class << 8 | uint64_t(r.type.sub_reg) << 32;
}

// A result that serves as part of a wider register is no replacement for one in
// a class of its own, as their readers read one class each.
void MoveCSE::addResultClasses(const Operation &op, CSEKey &key) {
  for (const Value *r : op.results)
    key.add(resultClass(*r));
}

bool MoveCSE::getKey(const Operation &op, CSEKey &key) const {
  if (op.hasTrait(Trait::Terminator | Trait::Keep | Trait::Distinct))
    return false;
  StructuralCSE::getKey(op, key);
  addResultClasses(op, key);
  return true;
}

Value *MoveCSE::getMoved(const Value &v) const {
  const Operation *def = v.getDefiningOperation();
  if (!def || def->name->opcode != move32)
    return nullptr;
  Value &source = *def->operands[0]->get();
  return source.type.sub_reg == sub_32bit ? &source : nullptr;
}

void removeUpperHalfClears(MIFunction &f, MOpcode move32) {
  for (Block *b : f.blocks) {
    SmallVector<Operation *, 8> redundant;
    for (Operation *op : b->operations)
      if (op->name->opcode == move32 && clearsUpperHalf(*op->operands[0]->get()))
        redundant.push_back(op);
    for (Operation *op : redundant) {
      op->results[0]->replaceAllUsesWith(*op->operands[0]->get());
      f.addTwin(*op->results[0], *op->operands[0]->get());
      removeOperation(*op);
    }
  }
}
} // namespace lamvil::mir
