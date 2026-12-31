#pragma once
struct S {
#ifdef RENAMED
  int y;
#else
  int x;
#endif
};
