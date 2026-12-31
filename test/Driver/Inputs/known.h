// The headers of known-headers.cpp.
#pragma once

struct T { int x; };

inline int unused(T t) {
#ifdef BROKEN
  return t.y;
#else
  return t.x;
#endif
}

inline int used(int x) { return x; }
