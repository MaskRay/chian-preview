// Instances that need each other without an end. Such an error is the last one, so each case has its own run.
// RUN: %S/Inputs/verify.py %s -std=c++20 -DALIAS
// RUN: %S/Inputs/verify.py %s -std=c++20 -DBASE
// RUN: %S/Inputs/verify.py %s -std=c++20 -DARGUMENT_OF_BASE
// RUN: %S/Inputs/verify.py %s -std=c++20 -DFIELD
// RUN: %S/Inputs/verify.py %s -std=c++20 -DVARIABLE
// RUN: %S/Inputs/verify.py %s -std=c++20 -DFUNCTION
// RUN: %S/Inputs/verify.py %s -std=c++20 -DENUMERATION
// RUN: %S/Inputs/verify.py %s -std=c++20 -DMEMBER_TEMPLATE
template <int N, class T> struct Fine {
  using type = typename Fine<N - 1, T>::type;
};
template <class T> struct Fine<0, T> {
  using type = T;
};
Fine<900, int>::type fine = 3;
int *pointer = &fine;

#ifdef ALIAS
#define BODY { using type = typename Endless<N - 1>::type; }
#elif defined(BASE)
#define BODY : Endless<N - 1>::type {}
#elif defined(ARGUMENT_OF_BASE)
#define BODY : Endless<Endless<N - 1>::value> {}
#elif defined(FIELD)
#define BODY { decltype(Endless<N - 1>::m) m; }
#elif defined(VARIABLE)
#define BODY { static decltype(Endless<N - 1>::m) m; }
#elif defined(FUNCTION)
#define BODY { static decltype(Endless<N - 1>::f()) f(); }
#elif defined(MEMBER_TEMPLATE)
#define BODY { using type = int; template <class T> using U = typename Endless<N - 1>::type; }
#else
#define BODY { using type = int; enum E : typename Endless<N - 1>::type {}; }
#endif
template <int N> struct Endless BODY; // expected-error {{recursive template instantiation exceeded maximum depth of 1024}}
#ifdef ALIAS
Endless<3>::type endless;
#else
Endless<3> endless;
#endif
