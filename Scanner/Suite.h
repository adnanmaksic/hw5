/*
 * Suite.h -- a test suite for scanners, independent of how a scanner is
 * reached.  TestScan.c runs it against the scan.c core, in user space;
 * TestScanner.c runs it against the driver, through /dev/Scanner.
 */

#ifndef SUITE_H
#define SUITE_H

#include <stddef.h>

typedef struct {
  const char *name;
  void *(*create)(void);	/* new scanner, with default separators */
  void (*destroy)(void *sc);
  int (*setseps)(void *sc, const char *seps, size_t n); /* 0: ok */
  int (*setdata)(void *sc, const char *data, size_t n); /* 0: ok */
  /* scan up to max bytes into buf: >0 piece, 0 end-of-token,
     -1 end-of-data, anything else: error */
  long (*next)(void *sc, char *buf, size_t max);
} Ops;

/* the separators the driver establishes by default */
#define DEFAULT_SEPS " \t\n:"
#define DEFAULT_NSEPS 4

/* test bookkeeping, shared with the driver-only tests */
extern int suite_passed, suite_failed;
extern void check(int ok, const char *name, const char *fmt, ...);

/* run every test in the suite; returns the number of failures */
extern int run_suite(const Ops *ops);

#endif
