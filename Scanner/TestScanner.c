/*
 * TestScanner.c -- test the Scanner driver, through /dev/Scanner.
 *
 * First, the shared suite (Suite.c) is run with each scanner being an
 * open() of /dev/Scanner.  Then come tests that only make sense for the
 * driver: ioctl() and errno behavior, bad user pointers, size limits,
 * large data, concurrent processes and threads, and an open/close stress
 * loop for spotting kernel memory leaks.
 *
 *   make install && make test
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#include "Suite.h"

static const char *dev="/dev/Scanner";

#define MAXWRITE (16*1024*1024)	/* must match Driver.c */

/* ---------------- the suite's Ops, via the device ---------------- */

static void *dev_create(void) {
  int fd=open(dev,O_RDWR);
  if (fd<0) {
    perror(dev);
    return NULL;
  }
  return (void *)(long)fd;
}

static void dev_destroy(void *sc) {
  if (close((int)(long)sc))
    perror("close()");
}

static int dev_setseps(void *sc, const char *seps, size_t n) {
  int fd=(int)(long)sc;
  if (ioctl(fd,0,0)) {
    perror("ioctl()");
    return -1;
  }
  if (write(fd,seps,n)!=(ssize_t)n) {
    perror("write() of separators");
    return -1;
  }
  return 0;
}

static int dev_setdata(void *sc, const char *data, size_t n) {
  if (write((int)(long)sc,data,n)!=(ssize_t)n) {
    perror("write() of data");
    return -1;
  }
  return 0;
}

static long dev_next(void *sc, char *buf, size_t max) {
  ssize_t r=read((int)(long)sc,buf,max);
  if (r==-1 && errno!=ENODATA) {
    perror("read()");
    return -2;			/* a real error, not end of data */
  }
  return r;
}

static const Ops ops={
  "/dev/Scanner driver",
  dev_create,dev_destroy,dev_setseps,dev_setdata,dev_next
};

/* ---------------- driver-only tests ---------------- */

static int xopen(void) {
  int fd=open(dev,O_RDWR);
  if (fd<0) {
    perror(dev);
    exit(2);
  }
  return fd;
}

static void test_errno(void) {
  char buf[8];
  int fd=xopen();
  ssize_t r;
  errno=0;
  check(ioctl(fd,1,0)==-1 && errno==ENOTTY,
	"unknown ioctl() request fails with ENOTTY","errno %d",errno);
  check(ioctl(fd,0,0)==0,"ioctl() request 0 succeeds","");
  write(fd,"",0);		/* consume the pending separator write */
  write(fd,"a",1);
  check(read(fd,buf,8)==1 && read(fd,buf,8)==0,"token, then end","");
  errno=0;
  r=read(fd,buf,8);
  check(r==-1 && errno==ENODATA,"end of data is -1 with errno ENODATA",
	"r %zd errno %d",r,errno);
  errno=0;
  r=read(fd,buf,8);
  check(r==-1 && errno==ENODATA,"end of data repeats","r %zd",r);
  close(fd);
  fd=xopen();
  errno=0;
  r=read(fd,buf,8);
  check(r==-1 && errno==ENODATA,"read() before any write() is end of data",
	"r %zd errno %d",r,errno);
  check(lseek(fd,0,SEEK_SET)==-1 && errno==ESPIPE,
	"lseek() is refused (ESPIPE)","errno %d",errno);
  close(fd);
}

static void test_ioctl_once(void) {
  char buf[8];
  int fd=xopen();
  ioctl(fd,0,0);
  ioctl(fd,0,0);		/* twice is the same as once */
  write(fd,",",1);		/* separators */
  write(fd,"a,b",3);		/* data, not separators */
  check(read(fd,buf,8)==1 && buf[0]=='a',
	"ioctl() affects only the next write()","");
  check(read(fd,buf,8)==0 && read(fd,buf,8)==1 && buf[0]=='b',
	"second token with new separators","");
  close(fd);
  /* a new instance still has the defaults */
  fd=xopen();
  write(fd,"a,b c",5);
  check(read(fd,buf,8)==3 && !memcmp(buf,"a,b",3),
	"other instances keep default separators","");
  close(fd);
  /* ioctl() with no write() before close() */
  fd=xopen();
  check(ioctl(fd,0,0)==0 && close(fd)==0,"close() with ioctl() pending","");
}

static void test_mid_scan_seps(void) {
  char buf[8];
  int fd=xopen();
  write(fd,"a:b c",5);
  check(read(fd,buf,8)==1 && read(fd,buf,8)==0,"first token, defaults","");
  ioctl(fd,0,0);
  write(fd," ",1);		/* now ':' is data */
  check(read(fd,buf,8)==2 && !memcmp(buf,":b",2),
	"new separators apply to the rest of the data","");
  close(fd);
}

static void test_efault(void) {
  char buf[8];
  char *bad=(char *)8;		/* not a valid user address */
  int fd=xopen();
  ssize_t r;
  write(fd,"abc def",7);
  errno=0;
  r=read(fd,bad,8);
  check(r==-1 && errno==EFAULT,"read() to a bad pointer: EFAULT",
	"r %zd errno %d",r,errno);
  r=read(fd,buf,8);
  check(r==3 && !memcmp(buf,"abc",3),
	"failed read() loses no bytes","r %zd",r);
  errno=0;
  r=write(fd,bad,4);
  check(r==-1 && errno==EFAULT,"write() from a bad pointer: EFAULT",
	"r %zd errno %d",r,errno);
  check(read(fd,buf,8)==0 && read(fd,buf,8)==3 && !memcmp(buf,"def",3),
	"failed write() leaves data and position alone","");
  ioctl(fd,0,0);
  errno=0;
  r=write(fd,bad,4);
  check(r==-1 && errno==EFAULT,"separator write() from a bad pointer",
	"r %zd",r);
  close(fd);
}

static void test_big(void) {
  enum { n=4*1024*1024 };	/* bigger than kmalloc() likes */
  char *data=malloc(MAXWRITE+1), *buf=malloc(n);
  int fd=xopen(), ok;
  size_t total=0;
  ssize_t r;
  /* 4 MiB: tokens of 1023 'x', each followed by a space */
  for (size_t i=0; i<n; i++)
    data[i]=(i%1024==1023) ? ' ' : 'x';
  check(write(fd,data,n)==n,"write() of 4 MiB","");
  ok=1;
  for (long tokens=0; ; tokens++) {
    r=read(fd,buf,n);
    if (r==-1)
      break;
    if (r!=1023 || read(fd,buf,n)!=0)
      ok=0;
    total+=r;
  }
  check(ok && total==(size_t)n/1024*1023,"scan 4 MiB with large reads",
	"total %zu",total);
  errno=0;
  r=write(fd,data,MAXWRITE+1);
  check(r==-1 && errno==EFBIG,"write() over the limit: EFBIG",
	"r %zd errno %d",r,errno);
  r=write(fd,data,MAXWRITE);
  check(r==MAXWRITE,"write() at the limit","r %zd",r);
  close(fd);
  free(data);
  free(buf);
}

/* several processes, each with its own instance, all scanning at once */
static void test_processes(void) {
  enum { procs=4, rounds=2000 };
  int bad=0;
  for (int p=0; p<procs; p++)
    if (fork()==0) {
      char sep=",;:|"[p];
      char data[64], buf[4];
      int fd=xopen(), fails=0;
      ioctl(fd,0,0);
      write(fd,&sep,1);
      for (int i=0; i<rounds; i++) {
	int n=sprintf(data,"%d%c%c%d%c%d",p,sep,sep,i,sep,p*i);
	char want[64], got[64];
	int wn=sprintf(want,"%d|%d|%d|",p,i,p*i), gn=0;
	ssize_t r;
	write(fd,data,n);
	while ((r=read(fd,buf,sizeof(buf)))>=0) {
	  if (r==0)
	    got[gn++]='|';
	  else {
	    memcpy(got+gn,buf,r);
	    gn+=r;
	  }
	}
	if (gn!=wn || memcmp(got,want,wn))
	  fails++;
      }
      close(fd);
      exit(fails!=0);
    }
  for (int p=0; p<procs; p++) {
    int status;
    wait(&status);
    if (!WIFEXITED(status) || WEXITSTATUS(status))
      bad++;
  }
  check(!bad,"concurrent processes, separate instances","%d failed",bad);
}

/* several threads sharing one open file: the lock keeps it consistent */
typedef struct {
  int fd;
  long bytes, pieces;
} Share;

static void *reader(void *arg) {
  Share *s=arg;
  char buf[3];
  ssize_t r;
  while ((r=read(s->fd,buf,sizeof(buf)))>=0) {
    for (ssize_t i=0; i<r; i++)
      if (buf[i]!='t')
	return (void *)1;	/* a separator escaped: corruption */
    __atomic_add_fetch(&s->bytes,r,__ATOMIC_RELAXED);
  }
  return NULL;
}

static void test_threads(void) {
  enum { threads=4, n=200000 };
  char *data=malloc(n);
  pthread_t t[threads];
  Share s={xopen(),0,0};
  long want=0;
  int bad=0;
  for (int i=0; i<n; i++) {
    data[i]=(i%7==6) ? ':' : 't';
    want+=data[i]=='t';
  }
  write(s.fd,data,n);
  for (int i=0; i<threads; i++)
    pthread_create(&t[i],NULL,reader,&s);
  for (int i=0; i<threads; i++) {
    void *ret;
    pthread_join(t[i],&ret);
    bad|=ret!=NULL;
  }
  check(!bad && s.bytes==want,"threads sharing one instance",
	"bytes %ld want %ld bad %d",s.bytes,want,bad);
  close(s.fd);
  free(data);
}

static long slab_kb(void) {
  FILE *f=fopen("/proc/meminfo","r");
  char line[128];
  long kb=-1;
  if (!f)
    return -1;
  while (fgets(line,sizeof(line),f))
    if (sscanf(line,"SUnreclaim: %ld kB",&kb)==1)
      break;
  fclose(f);
  return kb;
}

/* open/write/read/close many times; kernel memory should not grow */
static void test_stress(void) {
  enum { rounds=20000 };
  char buf[16];
  long before, after;
  int ok=1;
  before=slab_kb();
  for (int i=0; i<rounds; i++) {
    int fd=xopen();
    if (i%2) {
      ioctl(fd,0,0);
      write(fd," ",1);
    }
    write(fd,"some data to scan",17);
    if (i%3)
      while (read(fd,buf,sizeof(buf))>=0)
	;
    if (close(fd))
      ok=0;
  }
  after=slab_kb();
  printf("      unreclaimable slab: %ld kB before, %ld kB after %d opens\n",
	 before,after,rounds);
  /* each leaked open would cost >=100 bytes: 20000 opens, ~2 MB */
  check(ok && after-before<1024,"open/close stress, no slab growth",
	"slab grew %ld kB",after-before);
}

int main(int argc, char *argv[]) {
  if (argc>1)
    dev=argv[1];
  if (access(dev,R_OK|W_OK)) {
    perror(dev);
    fprintf(stderr,"Is the driver installed? Try: make install\n");
    return 2;
  }
  run_suite(&ops);
  printf("=== Driver-specific tests ===\n");
  test_errno();
  test_ioctl_once();
  test_mid_scan_seps();
  test_efault();
  test_big();
  test_processes();
  test_threads();
  test_stress();
  printf("=== %d passed, %d failed ===\n",suite_passed,suite_failed);
  return suite_failed!=0;
}
