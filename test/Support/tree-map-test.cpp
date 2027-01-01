//===- tree-map-test.cpp - TreeMap against std::map -----------------------===//
#include "Support/TreeMap.h"
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <random>
#include <string>

using namespace lamvil;

static void check(bool ok, const char *what, unsigned num_keys, unsigned step) {
  if (ok)
    return;
  printf("%s is wrong with %u keys in step %u\n", what, num_keys, step);
  exit(1);
}

int main() {
  std::mt19937 random(1);
  for (unsigned num_keys : {3, 10, 60, 400}) {
    TreeMap<std::string, unsigned> map;
    std::map<std::string, unsigned> expected;
    for (unsigned i = 0; i != 12000; ++i) {
      // Mostly insertions, then mostly removals.
      const bool inserts = random() % 8 < (i / 2000 % 2 ? 2 : 6);
      const std::string k = std::to_string(random() % num_keys);
      const auto at = expected.lower_bound(k);
      const auto same = [&](auto it, auto e) {
        return e == expected.end() ? it == map.end()
                                   : it != map.end() && it->first == e->first && it->second == e->second;
      };
      check(same(map.lower_bound(k), at), "lower_bound", num_keys, i);
      check(same(map.upper_bound(k), expected.upper_bound(k)), "upper_bound", num_keys, i);
      check(same(map.find(k), expected.find(k)), "find", num_keys, i);
      const auto behind = expected.upper_bound(k);
      check(same(map.floor(k), behind == expected.begin() ? expected.end() : std::prev(behind)), "floor", num_keys, i);
      if (inserts) {
        const auto [it, is_new] = map.try_emplace(k, i);
        const auto e = expected.try_emplace(k, i);
        check(is_new == e.second && same(it, e.first), "try_emplace", num_keys, i);
      } else if (at != expected.end()) {
        check(same(map.erase(map.lower_bound(k)), expected.erase(at)), "erase", num_keys, i);
      }
      check(map.isValid(), "the tree", num_keys, i);
    }
    auto e = expected.begin();
    for (const auto &[k, v] : map)
      check(e != expected.end() && e->first == k && e++->second == v, "the order", num_keys, 0);
    check(e == expected.end(), "the number of entries", num_keys, 0);
  }
}
