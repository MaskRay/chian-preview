// __DATE__, __TIME__ and __TIMESTAMP__, which is the time of the file in which it is.
// RUN: rm -rf %t && mkdir %t && cp %s %t/a.c && echo 'const char *in_header = __TIMESTAMP__;' > %t/b.h
// RUN: touch -d '2001-02-03 04:05:06' %t/a.c && touch -d '1999-12-31 23:59:59' %t/b.h
// RUN: clang -E -P -DFILES %t/a.c | FileCheck %s --check-prefix=FILES
// RUN: lamvil -fno-clang -E -P -DFILES %t/a.c | FileCheck %s --check-prefix=FILES
// FILES: in_header = "Fri Dec 31 23:59:59 1999"
// FILES: in_file = "Sat Feb  3 04:05:06 2001"
// RUN: env SOURCE_DATE_EPOCH=981173106 lamvil -fno-clang -E -P -DDATES %t/a.c | FileCheck %s --check-prefix=EPOCH
// EPOCH: dates = "Feb  3 2001" "04:05:06" "Sat Feb  3 04:05:06 2001"
// RUN: not env SOURCE_DATE_EPOCH=1x lamvil -E -P -DDATES %t/a.c 2>&1 | FileCheck %s --check-prefix=INVALID
// INVALID: error: environment variable 'SOURCE_DATE_EPOCH' ('1x') must be a non-negative decimal integer
#ifdef FILES
#include "b.h"
#define STAMP __TIMESTAMP__
const char *in_file = STAMP;
#elif defined(DATES)
const char *dates = __DATE__ __TIME__ __TIMESTAMP__;
#endif
