/*
 * scan.c -- the "algorithmic" core of the Scanner driver.
 * See scan.h for the interface.  No kernel or libc calls appear here.
 */

#include "scan.h"

void scan_init(Scan *s) {
  size_t i;
  for (i=0; i<sizeof(s->sep); i++)
    s->sep[i]=0;
  scan_setdata(s,0,0);
}

void scan_setseps(Scan *s, const char *seps, size_t n) {
  size_t i;
  for (i=0; i<sizeof(s->sep); i++)
    s->sep[i]=0;
  for (i=0; i<n; i++) {
    unsigned char c=(unsigned char)seps[i];
    s->sep[c/8]|=(unsigned char)(1u<<(c%8));
  }
}

void scan_copyseps(Scan *dst, const Scan *src) {
  size_t i;
  for (i=0; i<sizeof(dst->sep); i++)
    dst->sep[i]=src->sep[i];
}

int scan_issep(const Scan *s, unsigned char c) {
  return (s->sep[c/8]>>(c%8))&1;
}

void scan_setdata(Scan *s, const char *data, size_t n) {
  s->data=data;
  s->len=n;
  s->pos=0;
  s->intoken=0;
}

long scan_next(Scan *s, size_t max, size_t *start) {
  size_t n;
  if (max==0)
    return SCAN_EOT;		/* nothing requested: change nothing */
  if (!s->intoken) {
    /* between tokens: skip separators, to the start of the next token */
    while (s->pos<s->len && scan_issep(s,(unsigned char)s->data[s->pos]))
      s->pos++;
    if (s->pos==s->len)
      return SCAN_EOD;
    s->intoken=1;
  }
  /* inside a token: take up to max non-separator bytes */
  *start=s->pos;
  for (n=0;
       n<max && s->pos<s->len
	 && !scan_issep(s,(unsigned char)s->data[s->pos]);
       n++)
    s->pos++;
  if (n==0) {
    s->intoken=0;		/* hit a separator, or end of data */
    return SCAN_EOT;
  }
  return (long)n;
}

void scan_unread(Scan *s, size_t start) {
  s->pos=start;
  s->intoken=1;
}
