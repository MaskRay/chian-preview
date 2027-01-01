// The notes behind a call that fails: why each candidate cannot be called, or which ones are equally good.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s --implicit-check-not=note: < %t
struct X {};
struct S {
  S(X, X);
  void member();
  void operator()(X) const;
};
void f(int);
void f(X, int = 0);
void f(int, int, int, ...);
void ambiguous(long, int), ambiguous(int, long);
template <class T> concept Big = sizeof(T) > 100;
template <class T, class U> U not_deduced(T);
template <class T> typename T::type no_type(T);
template <class T> auto no_member(T t) -> decltype(t.size());
template <Big T> void big(T);
template <class T> void big(T, T) requires Big<T>;
template <class T> void pointer(int, T *);
template <class... T> void pointers(int, T *...);
int many(X), many(X *), many(X **), many(X &, X), many(X ***), many(X ****), many(X *****), many(X ******);
int many(X *******), many(X ********), many(X *********), many(X **********);
int main() {
  const S s(1);
  // CHECK:      :[[#@LINE-1]]:11: error: no matching constructor for initialization of 'S'
  // CHECK-NEXT: :5:8: note: candidate constructor (the implicit copy constructor) not viable: no known conversion from 'int' to 'const S &' for 1st argument
  // CHECK-NEXT: :5:8: note: candidate constructor (the implicit move constructor) not viable: no known
  // CHECK-NEXT: :6:3: note: candidate constructor not viable: requires 2 arguments, but 1 was provided
  S list{1, 2};
  // CHECK:      :[[#@LINE-1]]:{{.*}}: error: no matching constructor
  // CHECK-NEXT: :6:3: note: candidate constructor not viable: no known conversion from 'int' to 'X' for 1st argument
  // CHECK-COUNT-2: note: candidate constructor (the implicit {{copy|move}} constructor) not viable: requires 1 argument, but 2 were provided
  s.member();
  // CHECK:      :[[#@LINE-1]]:{{.*}}: error: no matching function for call to 'member'
  // CHECK-NEXT: :7:8: note: candidate function not viable: 'this' argument has type 'const S', but the function is not marked const
  s(1);
  // CHECK:      :[[#@LINE-1]]:{{.*}}: error: no matching function for call to object
  // CHECK-NEXT: :8:8: note: candidate function not viable: no known conversion from 'int' to 'X' for 1st argument
  f(1, 2);
  // CHECK:      :[[#@LINE-1]]:3: error: no matching function for call to 'f'
  // CHECK-NEXT: :11:6: note: candidate function not viable: no known conversion from 'int' to 'X' for 1st argument
  // CHECK-NEXT: :10:6: note: candidate function not viable: requires 1 argument, but 2 were provided
  // CHECK-NEXT: :12:6: note: candidate function not viable: requires at least 3 arguments, but 2 were provided
  ambiguous(1, 2);
  // CHECK:      :[[#@LINE-1]]:3: error: call to 'ambiguous' is ambiguous
  // CHECK-NEXT: :13:6: note: candidate function{{$}}
  // CHECK-NEXT: :13:28: note: candidate function{{$}}
  not_deduced(1);
  // CHECK:      :15:31: note: candidate template ignored: couldn't infer template argument 'U'
  no_type(1);
  // CHECK:      :16:37: note: candidate template ignored: substitution failure: type 'int' cannot be used prior to '::'
  no_member(1);
  // CHECK:      :17:25: note: candidate template ignored: substitution failure: member reference base type 'int'
  big(1);
  // CHECK:      :18:23: note: candidate template ignored: constraints not satisfied
  // CHECK-COUNT-2: note: because
  // CHECK-NEXT: :19:25: note: candidate function template not viable: requires 2 arguments, but 1 was provided
  pointer(1, 2);
  // CHECK:      :20:25: note: candidate template ignored: could not match 'int' with the type of the parameter for 2nd argument
  pointers(1, &s, 2);
  // CHECK:      :21:28: note: candidate template ignored: could not match 'int' with the type of the parameter for 3rd argument
  many(1);
  // CHECK:      :[[#@LINE-1]]:3: error: no matching function for call to 'many'
  // CHECK-COUNT-10: note: candidate function not viable: no known conversion
  // CHECK-NEXT: note: 2 more candidates are not shown
}
