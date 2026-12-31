// A class that ends behind a body is incomplete in it, however late the body is read and analyzed.
// RUN: %S/Inputs/compare.sh %s %t output
// RUN: env LAMVILFLAGS=-fskip-unused-declarations %S/Inputs/compare.sh %s %t output
// The first compilation checks the header, the others know it.
// RUN: rm -f %t.table
// RUN: env LAMVILFLAGS=-fknown-headers=%t.table %S/Inputs/compare.sh %s %t output
#include "Inputs/ends-later.h"
extern "C" int printf(const char *, ...);

int main() {
  printf("%d %d %d\n", in_function(), Around().in_member(), in_instance_of_other());
  Derived d;
  Second *s = &d;
  printf("%d %d\n", converted(&d), d.pick_this());
  printf("%d %d\n", int((char *)cast(s) - (char *)s), int((char *)cast_later(s) - (char *)s));
  printf("%d %d %d %d\n", Itself::is_complete, Itself::in_member, int(Itself::in_enum),
         Itself::Nested::in_member);
  printf("%d %d %d %d %d\n", in_variable, in_default(), Holder().in_initializer, Holder().in_default(),
         in_generic_lambda());
  printf("%d %d %d %d %d\n", in_operator(), in_friend(), of_template(), of_conversion(), redeclared->first);
}
