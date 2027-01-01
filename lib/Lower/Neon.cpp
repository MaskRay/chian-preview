//===- Neon.cpp - Operations on several vectors of arm_neon.h -------------===//
#include "Lower/FunctionLowering.h"

namespace lamvil {
using namespace hir;

// See Builtin::NeonLoad and NeonStore.
void FunctionLowering::neonAccess(const Node &n, std::span<const NodeId> args) {
  const bool is_load = Builtin(n.extra) == Builtin::NeonLoad;
  const unsigned form = body[args[0]].int_value, lane = body[args[1]].int_value, num = body[args[2]].int_value;
  const QualType type = body[args[3]].type.element(), element = type.element();
  const TypeId vector = l.vectorType(l.valueType(element), type->count), scalar_type = l.valueType(element);
  const uint64_t size = sizeOf(type), count = type->count;
  const OpId values = scalar(args[3]), memory = is_load ? scalar(args[4]) : values;
  // The vectors of lanes, or those to store.
  SmallVector<OpId, 4> vectors;
  for (const NodeId v : args.subspan(is_load ? 5 : 4))
    vectors.push_back(scalar(v));
  auto whole = [&](OpId v) { return loadValue(vector, v, alignOf(type)); };
  auto store = [&](OpId v, uint64_t i) { storeValue(v, pointerOffset(values, i * size), 1); };
  auto element_at = [&](uint64_t i) { return pointerOffset(memory, i * sizeOf(element)); };

  if (form == NeonLane && !is_load) {
    for (uint64_t i = 0; i != num; ++i)
      storeValue(vectorElement(vectors[i], type, lane), element_at(i), 1);
  } else if (form == NeonLane || form == NeonCopies) {
    SmallVector<OpId, 4> loaded;
    for (uint64_t i = 0; i != num; ++i)
      loaded.push_back(loadValue(scalar_type, element_at(i), 1));
    for (uint64_t i = 0; i != num; ++i)
      store(whole(makeVector(type,
                             [&](uint64_t j) {
                               return form == NeonCopies || j == lane ? loaded[i] : vectorElement(vectors[i], type, j);
                             })),
            i);
  } else if (form == NeonConsecutive || count == 1) {
    SmallVector<OpId, 4> loaded;
    for (uint64_t i = 0; i != num; ++i)
      loaded.push_back(is_load ? loadValue(vector, pointerOffset(memory, i * size), 1) : whole(vectors[i]));
    for (uint64_t i = 0; i != num; ++i)
      store(loaded[i], i);
  } else if (num == 2) {
    // UZP1 and UZP2, or ZIP1 and ZIP2.
    for (uint64_t i = 0; is_load && i != 2; ++i) {
      const Place p = temporary(type);
      storeValue(loadValue(vector, pointerOffset(memory, i * size), 1), p.address.base, p.align);
      vectors.push_back(p.address.base);
    }
    for (uint64_t i = 0; i != 2; ++i)
      store(whole(shuffle(vectors[0], vectors[1], type, type,
                          [&](uint64_t j) {
                            const uint64_t at = i * count + j;
                            return uint32_t(is_load ? 2 * j + i : at / 2 + at % 2 * count);
                          })),
            i);
  } else {
    const uint32_t word = (is_load ? 0x0c400000 : 0x0c000000) | uint32_t(num == 3) << 14 | uint32_t(size == 16) << 30 |
                          uint32_t(std::countr_zero(sizeOf(element))) << 10;
    m.has_vector_operators |= l.options.whole_vectors;
    std::vector<OpId> operands{integer(l.i64, word), memory};
    if (!is_load) {
      for (const OpId v : vectors)
        operands.push_back(whole(v));
      intrinsic(Intrinsic::NeonStore, l.void_type, operands, false);
      return;
    }
    for (uint64_t i = 0; i != num; ++i) {
      operands[0] = integer(l.i64, word | i << 32);
      vectors.push_back(intrinsic(Intrinsic::NeonLoad, vector, operands, false));
    }
    for (uint64_t i = 0; i != num; ++i)
      store(vectors[i], i);
  }
}

// See Builtin::NeonTable.
OpId FunctionLowering::neonTable(const Node &n, std::span<const NodeId> args) {
  constexpr uint64_t TBL = 0x0e000000, TBX = 0x10e001000, CMHI = 0x2e203400, BSL = 0x12e601c00, ZIP1 = 0x4ec03800;
  const bool keeps = body[args[0]].int_value;
  const TypeId bytes = l.vectorType(l.i8, sizeOf(n.type)), half = l.vectorType(l.i8, 8), whole = l.vectorType(l.i8, 16);
  auto instruction = [&](uint64_t word, TypeId type, std::vector<OpId> operands) {
    if (type == whole)
      word |= 1 << 30;
    operands.insert(operands.begin(), integer(l.i64, word));
    return intrinsic(Intrinsic::NeonInstruction, type, operands, body.is_strict_fp);
  };
  // The code generators take no constant vectors of 64 bits as operands.
  const Place constant = temporary(n.type);
  auto copies = [&](uint8_t byte) {
    storeValue(integer(l.i64, byte * 0x0101010101010101), constant.address.base, 8);
    return loadValue(half, constant.address.base, 8);
  };
  m.has_vector_operators |= l.options.whole_vectors;
  std::vector<OpId> values;
  for (const NodeId v : args.subspan(1))
    values.push_back(loadValue(sizeOf(body[v].type) == 16 ? whole : half, scalar(v), 1));
  const OpId index = values.back(), other = keeps ? values[0] : OpId::None;
  std::vector<OpId> operands(values.begin(), values.begin() + keeps);
  const std::span<const OpId> table(values.begin() + keeps, values.end() - 1);
  const bool has_halves = f[table[0]].type == half, is_odd = has_halves && table.size() % 2;
  for (size_t i = 0; i < table.size(); i += 1 + has_halves)
    operands.push_back(!has_halves
                           ? table[i]
                           : instruction(ZIP1, whole, {table[i], i + 1 == table.size() ? copies(0) : table[i + 1]}));
  const uint64_t num = operands.size() - keeps - 1;
  operands.push_back(index);
  OpId result;
  if (keeps && is_odd) {
    // The zeros behind the table are not a part of it.
    operands.erase(operands.begin());
    result = instruction(BSL, bytes,
                         {instruction(CMHI, bytes, {copies(8 * table.size()), index}),
                          instruction(TBL | num << 13 | num << 34, bytes, operands), other});
  } else {
    result = instruction((keeps ? TBX : TBL) | num << 13 | num << 34, bytes, operands);
  }
  const Place p = temporary(n.type);
  storeValue(result, p.address.base, p.align);
  return p.address.base;
}
} // namespace lamvil
