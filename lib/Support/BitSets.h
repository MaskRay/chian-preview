//===- BitSets.h - Sets of small numbers as words ---------------*- C++ -*-===//
#pragma once

#include "Support/Vec.h"
#include <bit>

namespace lamvil {
using Word = uint64_t;
constexpr unsigned word_bits = 64;
inline unsigned numWords(unsigned bits) { return (bits + word_bits - 1) / word_bits; }
inline bool testBit(const Word *set, unsigned i) { return set[i / word_bits] >> (i % word_bits) & 1; }
inline void setBit(Word *set, unsigned i) { set[i / word_bits] |= Word(1) << (i % word_bits); }
inline void resetBit(Word *set, unsigned i) { set[i / word_bits] &= ~(Word(1) << (i % word_bits)); }
inline bool intersects(const Word *a, const Word *b, unsigned n) {
  for (unsigned i = 0; i != n; ++i)
    if (a[i] & b[i])
      return true;
  return false;
}
inline void unite(Word *a, const Word *b, unsigned n) {
  for (unsigned i = 0; i != n; ++i)
    a[i] |= b[i];
}
template <typename Fn> void forEachBit(const Word *set, unsigned n, Fn visit) {
  for (unsigned w = 0; w != n; ++w)
    for (Word bits = set[w]; bits; bits &= bits - 1)
      visit(w * word_bits + std::countr_zero(bits));
}

// One set for each number.
struct BitMatrix {
  Vec<Word> words;
  unsigned num_words = 0;
  template <class A> void init(A &a, unsigned num_sets, unsigned num_bits) {
    num_words = numWords(num_bits);
    words.assign(a, num_sets * num_words, 0);
  }
  Word *operator[](unsigned i) { return words.begin() + i * num_words; }
};
} // namespace lamvil
