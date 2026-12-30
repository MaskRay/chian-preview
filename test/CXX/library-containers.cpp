// Containers of the C++ library and what they are used with.
// RUN: %S/Inputs/compare.sh %s %t output
#include <deque>
#include <iostream>
#include <list>
#include <map>
#include <queue>
#include <set>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
template <class C> void show(const char *name, const C &c) {
  std::cout << name << ':';
  for (const auto &x : c)
    std::cout << ' ' << x;
  std::cout << '\n';
}
int main() {
  std::vector<int> v{5, 3, 8, 1};
  v.insert(v.begin() + 1, 7);
  v.erase(v.begin());
  v.resize(6, 9);
  show("vector", v);
  std::vector<std::string> s;
  for (int i = 0; i != 20; ++i)
    s.push_back(std::string(i, 'a' + i));
  s.erase(s.begin() + 2, s.begin() + 15);
  show("strings", s);
  std::list<int> l(v.begin(), v.end());
  l.sort();
  l.reverse();
  l.push_front(4);
  l.remove(9);
  show("list", l);
  std::deque<double> d;
  for (int i = 0; i != 100; ++i)
    i % 2 ? d.push_back(i) : d.push_front(i / 4.0);
  while (d.size() > 5)
    d.pop_back();
  show("deque", d);
  std::map<std::string, int> m;
  for (auto w : {"the", "quick", "the", "fox", "a", "fox", "the"})
    ++m[w];
  for (auto &[k, n] : m)
    std::cout << k << '=' << n << ' ';
  std::cout << '\n';
  std::set<int> st;
  for (int i = 0; i != 50; ++i)
    st.insert(i * 7 % 23);
  st.erase(5);
  show("set", st);
  std::cout << st.count(5) << *st.lower_bound(5) << '\n';
  std::multimap<int, char> mm{{1, 'a'}, {2, 'b'}, {1, 'c'}};
  for (auto [i, e] = mm.equal_range(1); i != e; ++i)
    std::cout << i->second;
  std::cout << '\n';
  std::unordered_map<std::string, std::vector<int>> um;
  for (int i = 0; i != 100; ++i)
    um[std::to_string(i % 13)].push_back(i);
  int sum = 0;
  for (auto &p : um)
    sum += p.second.size() * std::stoi(p.first);
  std::cout << um.size() << ' ' << sum << '\n';
  std::unordered_set<long> us(v.begin(), v.end());
  std::cout << us.size() << us.count(9) << '\n';
  std::priority_queue<int> pq(v.begin(), v.end());
  while (!pq.empty())
    std::cout << pq.top() << ' ', pq.pop();
  std::cout << '\n';
  std::stack<int> sk;
  sk.push(1);
  sk.push(2);
  std::queue<int> q;
  q.push(3);
  q.push(4);
  std::cout << sk.top() << q.front() << '\n';
  std::vector<bool> b(70);
  b[3] = b[69] = true;
  int n = 0;
  for (bool x : b)
    n += x;
  std::cout << n << b.size() << '\n';
}
