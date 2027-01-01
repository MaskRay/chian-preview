// RUN: %S/Inputs/verify.py %s -std=c++20
// [over.ics.list]/6: {} makes the elements that are not in the list, an array of unknown bound has at least one.
template <int N> struct R {
  char c[N];
};
struct Aggregate {
  int i;
};
struct Class {
  Class();
};
struct NoDefault {
  NoDefault(int);
};

R<1> bound(const int (&)[]);
R<2> bound(int);
static_assert(sizeof(bound({})) == 2);
static_assert(sizeof(bound({1, 2})) == 1);

R<1> aggregate(const Aggregate (&)[2]);
R<2> aggregate(double);
static_assert(sizeof(aggregate({})) == 2);
static_assert(sizeof(aggregate({{1}, {2}})) == 1);

R<1> classes(const Class (&)[2]);
R<2> classes(int);
static_assert(sizeof(classes({})) == 2);

R<1> nested(const Class (&)[2][2]);
R<2> nested(int);
static_assert(sizeof(nested({})) == 2);

R<1> missing(const NoDefault (&)[2]);
R<2> missing(const NoDefault (&)[]);
static_assert(sizeof(missing({1})) == 2);
static_assert(sizeof(missing({1, 2})) == 1);

void only(const int (&)[]);
void only(const NoDefault (&)[2]);
void test() {
  only({}); // expected-error {{no matching function for call to 'only'}}
}
// The values of a pack at the end agree with the types that others give, in their order.
template <class... T> struct Types {};
template <class... T> struct OfTypes : Types<T...>, T... {};
struct X {}; struct Y {}; struct ToY { operator Y(); };
OfTypes o1 = {Types<X, Y>{}, X{}}, o2 = {Types<X, Y>{}, X{}, Y{}};
OfTypes o3 = {Types<X, Y>{}, X{}, ToY{}}; // expected-error {{no viable constructor or deduction guide}}
OfTypes o4 = {Types<X, Y>{}, Y{}}; // expected-error {{no viable constructor or deduction guide}}
OfTypes o5 = {Types<X>{}, X{}, Y{}}; // expected-error {{no viable constructor or deduction guide}}
