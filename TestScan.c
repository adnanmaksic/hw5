/*
 * TestScan.c -- run the scanner test suite against the scan.c core, in
 * user space, where it can be debugged with gdb and checked with valgrind.
 *
 *   make TestScan && ./TestScan
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scan.h"
#include "Suite.h"

typedef struct {
  Scan scan;
  char *data;			/* our copy, as the driver keeps */
} Core;

static void *core_create(void) {
  Core *c=malloc(sizeof(*c));
  if (!c)
    return NULL;
  scan_init(&c->scan);
  scan_setseps(&c->scan,DEFAULT_SEPS,DEFAULT_NSEPS);
  c->data=NULL;
  return c;
}

static void core_destroy(void *sc) {
  Core *c=sc;
  free(c->data);
  free(c);
}

static int core_setseps(void *sc, const char *seps, size_t n) {
  scan_setseps(&((Core *)sc)->scan,seps,n);
  return 0;
}

static int core_setdata(void *sc, const char *data, size_t n) {
  Core *c=sc;
  char *copy=malloc(n ? n : 1);
  if (!copy)
    return -1;
  memcpy(copy,data,n);
  free(c->data);
  c->data=copy;
  scan_setdata(&c->scan,c->data,n);
  return 0;
}

static long core_next(void *sc, char *buf, size_t max) {
  Core *c=sc;
  size_t start;
  long r=scan_next(&c->scan,max,&start);
  if (r>0)
    memcpy(buf,c->data+start,r);
  return r;
}

int main(void) {
  static const Ops ops={
    "scan.c core (user space)",
    core_create,core_destroy,core_setseps,core_setdata,core_next
  };
  int failed=run_suite(&ops);
  {				/* the driver's undo, after copy_to_user() fails */
    Scan s;
    size_t start=99;
    long r1, r2;
    scan_init(&s);
    scan_setseps(&s," ",1);
    scan_setdata(&s,"  abc def",9);
    r1=scan_next(&s,2,&start);
    scan_unread(&s,start);
    r2=scan_next(&s,10,&start);
    check(r1==2 && r2==3 && start==2,"scan_unread() restores a piece",
	  "r1 %ld r2 %ld start %zu",r1,r2,start);
    failed+=!(r1==2 && r2==3 && start==2);
  }
  printf("=== %d passed, %d failed ===\n",suite_passed,suite_failed);
  return failed!=0;
}
