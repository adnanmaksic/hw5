/*
 * scan.h -- the "algorithmic" core of the Scanner driver.
 *
 * This code has no kernel or libc dependencies, so the very same source
 * is compiled into the kernel module (Scanner.ko) and into the user-space
 * unit test (TestScan), where it can be debugged with gdb.
 *
 * A Scan splits a sequence of bytes into tokens.  A token is a maximal,
 * non-empty run of bytes that are not separators.  Consecutive separators
 * (and leading/trailing separators) therefore never produce empty tokens,
 * just like strtok().
 *
 * Every byte value, 0x00 (NUL) included, is an ordinary character: a
 * Scan never looks for a terminator; lengths are always explicit.
 */

#ifndef SCAN_H
#define SCAN_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#endif

#define SCAN_CHARS 256		/* number of distinct byte values */

typedef struct {
  unsigned char sep[SCAN_CHARS/8]; /* bitmap: is byte value c a separator? */
  const char *data;		/* sequence being scanned (not owned) */
  size_t len;			/* number of bytes in data */
  size_t pos;			/* index of next unscanned byte */
  int intoken;			/* are we part-way through a token? */
} Scan;

/* results of scan_next(), other than a positive token-piece length */
#define SCAN_EOT   0		/* end of token */
#define SCAN_EOD (-1)		/* end of data */

/* Initialize s: no separators, no data. */
extern void scan_init(Scan *s);

/* Replace the separator set with the n bytes in seps (n may be 0). */
extern void scan_setseps(Scan *s, const char *seps, size_t n);

/* Copy the separator set of src into dst. */
extern void scan_copyseps(Scan *dst, const Scan *src);

/* Is byte c a separator? */
extern int scan_issep(const Scan *s, unsigned char c);

/*
 * Start scanning the n bytes at data (n may be 0).  The bytes are not
 * copied: the caller must keep them alive until the next scan_setdata().
 * Any scan in progress is discarded.
 */
extern void scan_setdata(Scan *s, const char *data, size_t n);

/*
 * Scan the next piece of the current token, at most max bytes long.
 *
 *   >0        : that many token bytes start at offset *start in data
 *   SCAN_EOT  : the current token is finished ("end of token")
 *   SCAN_EOD  : there are no more tokens ("end of data")
 *
 * A token longer than max is returned by several calls, each returning a
 * positive length, followed by one call returning SCAN_EOT.  Once SCAN_EOD
 * is returned, it is returned forever (until scan_setdata()).
 *
 * If max is 0, nothing is scanned: SCAN_EOT is returned without changing
 * any state (a zero-length request cannot consume or end a token).
 */
extern long scan_next(Scan *s, size_t max, size_t *start);

/*
 * Undo the most recent scan_next() that returned a positive length,
 * whose *start was start (used if the bytes could not be delivered).
 */
extern void scan_unread(Scan *s, size_t start);

#endif
