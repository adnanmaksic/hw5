/*
 * Suite.c -- scanner tests shared by TestScan (core) and TestScanner
 * (driver).  See Suite.h.
 *
 * Every scan is checked against the read() protocol, not just for the
 * tokens it produces:
 *   - each positive result is <= the number of bytes requested,
 *   - each token is one or more positive results followed by one 0,
 *   - a 0 never arrives without a preceding positive result,
 *   - the end of data is -1, and stays -1 on later calls.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "Suite.h"

int suite_passed, suite_failed;

void check(int ok, const char *name, const char *fmt, ...) {
  if (ok) {
    suite_passed++;
    printf("PASS  %s\n",name);
  } else {
    va_list ap;
    suite_failed++;
    printf("FAIL  %s: ",name);
    va_start(ap,fmt);
    vprintf(fmt,ap);
    va_end(ap);
    printf("\n");
  }
  fflush(stdout);
}

/* a token, which may contain any byte value, NUL included */
typedef struct {
  const char *s;
  size_t n;
} Tok;

#define T(lit) {lit,sizeof(lit)-1}	/* token from a string literal */
#define NTOKS(a) (sizeof(a)/sizeof((a)[0]))

enum { maxtoks=4096, maxtoklen=1<<20, maxcalls=1<<22 };

typedef struct {
  int ntoks;
  char *s[maxtoks];
  size_t n[maxtoks];
} Toks;

static void toks_free(Toks *t) {
  for (int i=0; i<t->ntoks; i++)
    free(t->s[i]);
  t->ntoks=0;
}

/* show bytes readably, escaping anything unprintable */
static const char *show(const char *s, size_t n) {
  static char buf[4][256];
  static int which;
  char *b=buf[which++%4];
  size_t j=0;
  for (size_t i=0; i<n && j<sizeof(buf[0])-8; i++) {
    unsigned char c=s[i];
    if (c>=' ' && c<0x7f && c!='\\')
      b[j++]=c;
    else
      j+=sprintf(b+j,"\\x%02x",c);
  }
  if (j>=sizeof(buf[0])-8)
    j+=sprintf(b+j,"...");
  b[j]=0;
  return b;
}

/*
 * Scan everything, max bytes per call, into t, checking the protocol.
 * Returns NULL on success, or a description of the violation.
 */
static const char *scan_all(const Ops *ops, void *sc, size_t max, Toks *t) {
  static char why[256];
  char *buf=malloc(max+1);
  char *tok=NULL;
  size_t toklen=0;
  int intoken=0;
  t->ntoks=0;
  for (long calls=0; ; calls++) {
    long r;
    if (calls>maxcalls) {
      sprintf(why,"no end of data after %ld calls",calls);
      goto bad;
    }
    r=ops->next(sc,buf,max);
    if (r>0) {
      if ((size_t)r>max) {
	sprintf(why,"returned %ld bytes when %zu requested",r,max);
	goto bad;
      }
      if (toklen+r>maxtoklen) {
	sprintf(why,"token too long");
	goto bad;
      }
      tok=realloc(tok,toklen+r);
      memcpy(tok+toklen,buf,r);
      toklen+=r;
      intoken=1;
    } else if (r==0) {
      if (!intoken) {
	sprintf(why,"end of token (0) without a token (empty token?)");
	goto bad;
      }
      if (t->ntoks==maxtoks) {
	sprintf(why,"too many tokens");
	goto bad;
      }
      t->s[t->ntoks]=tok;
      t->n[t->ntoks]=toklen;
      t->ntoks++;
      tok=NULL;
      toklen=0;
      intoken=0;
    } else if (r==-1) {
      if (intoken) {
	sprintf(why,"end of data (-1) inside a token (missing 0)");
	goto bad;
      }
      for (int i=0; i<3; i++)
	if ((r=ops->next(sc,buf,max))!=-1) {
	  sprintf(why,"after end of data, a later call returned %ld",r);
	  goto bad;
	}
      free(buf);
      return NULL;
    } else {
      sprintf(why,"error result %ld",r);
      goto bad;
    }
  }
 bad:
  free(buf);
  free(tok);
  return why;
}

/* compare scanned tokens against expected tokens */
static const char *compare(Toks *got, const Tok *exp, int nexp) {
  static char why[1024];
  if (got->ntoks!=nexp) {
    int j=sprintf(why,"expected %d tokens, got %d:",nexp,got->ntoks);
    for (int i=0; i<got->ntoks && j<(int)sizeof(why)-300; i++)
      j+=sprintf(why+j," [%s]",show(got->s[i],got->n[i]));
    return why;
  }
  for (int i=0; i<nexp; i++)
    if (got->n[i]!=exp[i].n || memcmp(got->s[i],exp[i].s,exp[i].n)) {
      sprintf(why,"token %d: expected [%s], got [%s]",
	      i,show(exp[i].s,exp[i].n),show(got->s[i],got->n[i]));
      return why;
    }
  return NULL;
}

/*
 * Set separators (unless seps is NULL: keep defaults) and data, scan with
 * max-byte requests, and compare with the expected tokens.
 */
static void expect_on(const Ops *ops, void *sc, const char *name,
		      const char *seps, size_t nseps,
		      const char *data, size_t ndata,
		      size_t max, const Tok *exp, int nexp) {
  Toks got;
  const char *why;
  if (seps && ops->setseps(sc,seps,nseps)) {
    check(0,name,"setting separators failed");
    return;
  }
  if (ops->setdata(sc,data,ndata)) {
    check(0,name,"setting data failed");
    return;
  }
  why=scan_all(ops,sc,max,&got);
  if (!why)
    why=compare(&got,exp,nexp);
  check(!why,name,"%s",why);
  toks_free(&got);
}

/* as expect_on(), but on a fresh scanner, for several request sizes */
static void expect(const Ops *ops, const char *name,
		   const char *seps, size_t nseps,
		   const char *data, size_t ndata,
		   const Tok *exp, int nexp) {
  static const size_t maxes[]={1,2,3,100};
  for (size_t m=0; m<NTOKS(maxes); m++) {
    char full[256];
    void *sc=ops->create();
    sprintf(full,"%s (read size %zu)",name,maxes[m]);
    if (!sc) {
      check(0,full,"could not create scanner");
      continue;
    }
    expect_on(ops,sc,full,seps,nseps,data,ndata,maxes[m],exp,nexp);
    ops->destroy(sc);
  }
}

#define S(lit) lit,sizeof(lit)-1	/* bytes and length of a literal */
#define DEFAULTS NULL,0			/* keep the default separators */
#define EXPECT(ops,name,seps,data,...) do {			\
    static const Tok exp[]={__VA_ARGS__};			\
    expect(ops,name,seps,data,exp,NTOKS(exp));			\
  } while (0)
#define EXPECT_NONE(ops,name,seps,data)				\
  expect(ops,name,seps,data,NULL,0)

/* ---------------------------------------------------------------- */

static void test_basics(const Ops *ops) {
  EXPECT(ops,"default separators",DEFAULTS,
	 S("hello world:foo\tbar\nbaz"),
	 T("hello"),T("world"),T("foo"),T("bar"),T("baz"));
  EXPECT(ops,"colon separator, passwd line",S(":"),
	 S("root:x:0:0:root:/root:/bin/bash"),
	 T("root"),T("x"),T("0"),T("0"),T("root"),T("/root"),T("/bin/bash"));
  EXPECT(ops,"colon only: spaces are data",S(":"),
	 S("Kernel Overflow User:/:/sbin/nologin"),
	 T("Kernel Overflow User"),T("/"),T("/sbin/nologin"));
  EXPECT(ops,"single token, no separators in data",DEFAULTS,
	 S("abcdefghij"),T("abcdefghij"));
  EXPECT(ops,"single-byte token",DEFAULTS,S("x"),T("x"));
  EXPECT(ops,"single-byte tokens",DEFAULTS,S("a b c"),T("a"),T("b"),T("c"));
  EXPECT(ops,"multi-byte separator set",S(",;|"),
	 S("a,b;c|d,;|e"),T("a"),T("b"),T("c"),T("d"),T("e"));
  EXPECT(ops,"duplicate separators in set",S("::::"),
	 S("a:b"),T("a"),T("b"));
}

static void test_edges(const Ops *ops) {
  EXPECT(ops,"adjacent separators make no empty tokens",S(":"),
	 S("a:::b"),T("a"),T("b"));
  EXPECT(ops,"leading and trailing separators",S(":"),
	 S("::a:b::"),T("a"),T("b"));
  EXPECT_NONE(ops,"data of only separators",S(":"),S(":::::"));
  EXPECT_NONE(ops,"empty data",DEFAULTS,S(""));
  EXPECT_NONE(ops,"empty data, empty separators",S(""),S(""));
  EXPECT(ops,"empty separator set: all one token",S(""),
	 S(" a:b\tc\n"),T(" a:b\tc\n"));
  EXPECT(ops,"every byte value is data, without separators",S(""),
	 S("\x01\x7f\x80\xff"),T("\x01\x7f\x80\xff"));
}

static void test_nul(const Ops *ops) {
  EXPECT(ops,"NUL as the only separator",S("\0"),
	 S("ab\0cd\0\0e"),T("ab"),T("cd"),T("e"));
  EXPECT(ops,"NUL in data is not special",DEFAULTS,
	 S("a\0b c\0"),T("a\0b"),T("c\0"));
  EXPECT(ops,"NUL-terminated separator set includes NUL",S(":\0"),
	 S("a:b\0c"),T("a"),T("b"),T("c"));
  EXPECT(ops,"separator set without NUL excludes NUL",S(":"),
	 S("a:b\0c"),T("a"),T("b\0c"));
  EXPECT(ops,"data ending with NUL",S(":"),
	 S("a:b\0"),T("a"),T("b\0"));
  EXPECT_NONE(ops,"data of only NULs, NUL a separator",S("\0"),
	      S("\0\0\0"));
  EXPECT(ops,"data of only NULs, NUL not a separator",S(":"),
	 S("\0\0\0"),T("\0\0\0"));
  EXPECT(ops,"byte 0xff as separator",S("\xff"),
	 S("a\xff\x62\xff"),T("a"),T("b"));
  EXPECT(ops,"high bytes as data",S(" "),
	 S("\x80\x81 \xfe\xff"),T("\x80\x81"),T("\xfe\xff"));
}

static void test_long(const Ops *ops) {
  enum { n=5000 };
  static char data[3*n+4];
  Tok exp[3];
  memset(data,':',sizeof(data));
  memset(data+1,'A',n);		/* :AAAA...:BBBB...:CCCC...: */
  memset(data+n+2,'B',n);
  memset(data+2*n+3,'C',n-1);
  exp[0].s=data+1;     exp[0].n=n;
  exp[1].s=data+n+2;   exp[1].n=n;
  exp[2].s=data+2*n+3; exp[2].n=n-1;
  expect(ops,"long tokens, read in pieces",":",1,data,sizeof(data),exp,3);
  for (size_t max=n-1; max<=n+1; max++) { /* requests around token size */
    char name[64];
    Toks got;
    const char *why;
    void *sc=ops->create();
    sprintf(name,"long tokens, read size %zu",max);
    ops->setseps(sc,":",1);
    ops->setdata(sc,data,sizeof(data));
    why=scan_all(ops,sc,max,&got);
    if (!why)
      why=compare(&got,exp,3);
    check(!why,name,"%s",why);
    toks_free(&got);
    ops->destroy(sc);
  }
}

/* read pieces of a token, then check where they split */
static void test_pieces(const Ops *ops) {
  char buf[16];
  long r1,r2,r3,r4,r5;
  void *sc=ops->create();
  ops->setdata(sc,S("abcdefg hi"));
  r1=ops->next(sc,buf,3);
  check(r1==3 && !memcmp(buf,"abc",3),"piece 1 of a token",
	"got %ld",r1);
  r2=ops->next(sc,buf,3);
  check(r2==3 && !memcmp(buf,"def",3),"piece 2 of a token",
	"got %ld",r2);
  r3=ops->next(sc,buf,3);
  check(r3==1 && buf[0]=='g',"last piece of a token","got %ld",r3);
  r4=ops->next(sc,buf,3);
  check(r4==0,"end of token after last piece","got %ld",r4);
  r5=ops->next(sc,buf,10);
  check(r5==2 && !memcmp(buf,"hi",2),"next token, larger request",
	"got %ld",r5);
  check(ops->next(sc,buf,10)==0,"end of final token","");
  check(ops->next(sc,buf,10)==-1,"end of data","");
  check(ops->next(sc,buf,10)==-1,"end of data, again","");
  ops->destroy(sc);
}

/* a request for 0 bytes must not consume, or end, a token */
static void test_zero(const Ops *ops) {
  char buf[16];
  void *sc=ops->create();
  ops->setdata(sc,S("ab cd"));
  check(ops->next(sc,buf,0)==0,"zero-byte read before a token","");
  check(ops->next(sc,buf,1)==1 && buf[0]=='a',"token after zero read","");
  check(ops->next(sc,buf,0)==0,"zero-byte read inside a token","");
  check(ops->next(sc,buf,5)==1 && buf[0]=='b',
	"zero read did not end the token","");
  check(ops->next(sc,buf,5)==0,"end of token","");
  ops->destroy(sc);
}

/* writes replace, rather than append to, the data */
static void test_rewrite(const Ops *ops) {
  void *sc=ops->create();
  char buf[16];
  static const Tok exp1[]={T("c"),T("d")};
  static const Tok exp2[]={T("e"),T("f")};
  ops->setdata(sc,S("a b"));
  check(ops->next(sc,buf,16)==1 && buf[0]=='a',"first token of old data","");
  check(ops->next(sc,buf,16)==0,"end of first token of old data","");
  /* abandon the rest ("b"); scan new data instead */
  expect_on(ops,sc,"write mid-scan replaces data",
	    NULL,0,S("c d"),16,exp1,2);
  /* scan again, after end of data was reached */
  expect_on(ops,sc,"write after end of data restarts",
	    NULL,0,S("e f"),16,exp2,2);
  ops->setdata(sc,S("xyz"));
  check(ops->next(sc,buf,1)==1 && buf[0]=='x',"start of token","");
  expect_on(ops,sc,"write mid-token replaces data",
	    NULL,0,S("e f"),16,exp2,2);
  expect_on(ops,sc,"empty write clears data",NULL,0,S(""),16,NULL,0);
  ops->destroy(sc);
}

/* separators persist across data, and can be changed */
static void test_seps(const Ops *ops) {
  void *sc=ops->create();
  static const Tok e1[]={T("a"),T("b c")};
  static const Tok e2[]={T("d"),T("e f")};
  static const Tok e3[]={T("a:b"),T("c")};
  static const Tok e4[]={T("a:b c")};
  static const Tok e5[]={T("a"),T("b"),T("c")};
  expect_on(ops,sc,"set separators",S(":"),S("a:b c"),16,e1,2);
  expect_on(ops,sc,"separators persist for new data",
	    NULL,0,S("d:e f"),16,e2,2);
  expect_on(ops,sc,"change separators",S(" "),S("a:b c"),16,e3,2);
  expect_on(ops,sc,"change to no separators",S(""),S("a:b c"),16,e4,1);
  expect_on(ops,sc,"change back to defaults",
	    S(DEFAULT_SEPS),S("a:b c"),16,e5,3);
  ops->destroy(sc);
}

/* several instances at once, with different separators and data */
static void test_instances(const Ops *ops) {
  void *a=ops->create(), *b=ops->create(), *c=ops->create();
  char buf[16];
  long r;
  ops->setseps(a,S(":"));
  ops->setseps(b,S(","));
  /* c keeps the defaults, though a and b changed theirs */
  ops->setdata(a,S("a1:a2"));
  ops->setdata(b,S("b1,b2"));
  ops->setdata(c,S("c1 c2"));
  r=ops->next(a,buf,16);
  check(r==2 && !memcmp(buf,"a1",2),"instance A token 1","got %ld",r);
  r=ops->next(b,buf,16);
  check(r==2 && !memcmp(buf,"b1",2),"instance B token 1","got %ld",r);
  r=ops->next(c,buf,16);
  check(r==2 && !memcmp(buf,"c1",2),
	"instance C token 1 (default seps)","got %ld",r);
  check(ops->next(b,buf,16)==0,"instance B end of token 1","");
  check(ops->next(a,buf,16)==0,"instance A end of token 1","");
  r=ops->next(a,buf,16);
  check(r==2 && !memcmp(buf,"a2",2),"instance A token 2","got %ld",r);
  ops->destroy(c);		/* closing one leaves the others alone */
  r=ops->next(b,buf,16);
  check(r==2 && !memcmp(buf,"b2",2),"instance B token 2","got %ld",r);
  check(ops->next(a,buf,16)==0 && ops->next(a,buf,16)==-1,
	"instance A end of data","");
  check(ops->next(b,buf,16)==0 && ops->next(b,buf,16)==-1,
	"instance B end of data","");
  ops->destroy(a);
  ops->destroy(b);
}

/* the obvious tokenizer, for comparison */
static void reference(const char *seps, size_t nseps,
		      const char *data, size_t n, Toks *t) {
  size_t i=0;
  t->ntoks=0;
  while (i<n) {
    size_t j;
    while (i<n && memchr(seps,data[i],nseps))
      i++;
    if (i==n)
      break;
    for (j=i; j<n && !memchr(seps,data[j],nseps); j++)
      ;
    t->s[t->ntoks]=malloc(j-i);
    memcpy(t->s[t->ntoks],data+i,j-i);
    t->n[t->ntoks++]=j-i;
    i=j;
  }
}

/* random data, separators, and request sizes, against reference() */
static void test_random(const Ops *ops, int trials) {
  static const char alphabet[]={'a','b',' ',':','\0','\n','\xff'};
  int bad=0;
  char first[512]="";
  srand(452);
  for (int trial=0; trial<trials; trial++) {
    char seps[8], data[64];
    size_t nseps=rand()%5, n=rand()%sizeof(data), max=1+rand()%8;
    static Toks want, got;
    Tok exp[64];
    const char *why;
    void *sc;
    for (size_t i=0; i<nseps; i++)
      seps[i]=alphabet[rand()%sizeof(alphabet)];
    for (size_t i=0; i<n; i++)
      data[i]=alphabet[rand()%sizeof(alphabet)];
    reference(seps,nseps,data,n,&want);
    for (int i=0; i<want.ntoks; i++) {
      exp[i].s=want.s[i];
      exp[i].n=want.n[i];
    }
    sc=ops->create();
    ops->setseps(sc,seps,nseps);
    ops->setdata(sc,data,n);
    why=scan_all(ops,sc,max,&got);
    if (!why)
      why=compare(&got,exp,want.ntoks);
    if (why && !bad++)
      snprintf(first,sizeof(first),"trial %d: seps [%s] data [%s] max %zu: %s",
	       trial,show(seps,nseps),show(data,n),max,why);
    toks_free(&got);
    toks_free(&want);
    ops->destroy(sc);
  }
  {
    char name[64];
    sprintf(name,"%d random trials vs. reference tokenizer",trials);
    check(!bad,name,"%d failed; first: %s",bad,first);
  }
}

int run_suite(const Ops *ops) {
  int before=suite_failed;
  printf("=== Scanner test suite: %s ===\n",ops->name);
  test_basics(ops);
  test_edges(ops);
  test_nul(ops);
  test_long(ops);
  test_pieces(ops);
  test_zero(ops);
  test_rewrite(ops);
  test_seps(ops);
  test_instances(ops);
  test_random(ops,5000);
  return suite_failed-before;
}
