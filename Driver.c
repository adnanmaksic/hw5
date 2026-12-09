/*
 * Driver.c -- a Linux character-device driver that implements a scanner.
 *
 * A scanner splits a sequence of bytes into tokens, at separators.  A
 * separator is any single byte from a set of bytes.  Each open() of
 * /dev/Scanner creates an independent scanner instance, with its own
 * separators and data, so one process can scan several things at once.
 *
 * Interface (see README for full details):
 *
 *   ioctl(fd,0,0)       the NEXT write() sets the separator set
 *   write(fd,buf,n)     after ioctl(fd,0,0): the n bytes of buf become the
 *                       separator set; otherwise: the n bytes of buf become
 *                       the data to scan (replacing, not appending to, any
 *                       previous data, and restarting the scan)
 *   read(fd,buf,n)      scan (up to n bytes of) the next token:
 *                         >0  token bytes copied to buf; if the token is
 *                             longer than n, call read() again for more
 *                          0  end of token
 *                         -1  end of data (errno is ENODATA)
 *
 * No byte value is special: NUL (0x00) may be a separator, or part of the
 * data, and nothing is ever NUL-terminated.  Tokens are maximal non-empty
 * runs of non-separators, so adjacent separators never yield empty tokens.
 *
 * The scanning algorithm itself lives in scan.c, which is shared with the
 * user-space unit test (TestScan.c).
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/cdev.h>
#include <linux/mutex.h>

#include "scan.h"

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("BSU CS 452 HW5: Scanner character driver");
MODULE_AUTHOR("CS 452 student");

#ifndef DEVNAME
#define DEVNAME "Scanner"
#endif

/* the default separators: space, tab, newline, and colon */
static const char default_seps[]={' ','\t','\n',':'};

/* largest write() accepted (data or separators), to bound kernel memory */
#define MAXWRITE (16*1024*1024)

/* the one ioctl() request we understand */
#define SCANNER_IOCTL_SETSEPS 0

typedef struct {
  dev_t devno;
  struct cdev cdev;
  Scan defaults;		/* only its separator set is used */
} Device;			/* per-init() data */

typedef struct {
  struct mutex lock;		/* serializes ops on a shared open file */
  Scan scan;			/* separators, and progress through data */
  char *data;			/* kernel copy of the data being scanned */
  int setseps;			/* does the next write() set separators? */
} File;				/* per-open() data: one scanner instance */

static Device device;

/*
 * Copy n bytes from user space into a new kernel buffer.  Returns the
 * buffer (NULL if n==0), or an ERR_PTR() on failure.  Free with kvfree().
 */
static char *copy_in(const char __user *buf, size_t n) {
  char *k;
  if (n==0)
    return NULL;
  k=kvmalloc(n,GFP_KERNEL);
  if (!k) {
    printk(KERN_ERR "%s: kvmalloc(%zu) failed\n",DEVNAME,n);
    return ERR_PTR(-ENOMEM);
  }
  if (copy_from_user(k,buf,n)) {
    printk(KERN_ERR "%s: copy_from_user() failed\n",DEVNAME);
    kvfree(k);
    return ERR_PTR(-EFAULT);
  }
  return k;
}

static int scanner_open(struct inode *inode, struct file *filp) {
  File *file=kmalloc(sizeof(*file),GFP_KERNEL);
  if (!file) {
    printk(KERN_ERR "%s: kmalloc() failed\n",DEVNAME);
    return -ENOMEM;
  }
  mutex_init(&file->lock);
  scan_init(&file->scan);
  scan_copyseps(&file->scan,&device.defaults); /* start with defaults */
  file->data=NULL;
  file->setseps=0;
  filp->private_data=file;
  return nonseekable_open(inode,filp);	/* a scanner has no file position */
}

static int scanner_release(struct inode *inode, struct file *filp) {
  File *file=filp->private_data;
  kvfree(file->data);
  mutex_destroy(&file->lock);
  kfree(file);
  return 0;
}

static ssize_t scanner_read(struct file *filp,
			    char __user *buf,
			    size_t count,
			    loff_t *f_pos) {
  File *file=filp->private_data;
  size_t start=0;
  long n;
  ssize_t ret;
  if (mutex_lock_interruptible(&file->lock))
    return -ERESTARTSYS;
  n=scan_next(&file->scan,count,&start);
  if (n==SCAN_EOD)
    ret=-ENODATA;		/* user sees -1: end of data */
  else if (n==SCAN_EOT)
    ret=0;			/* end of token */
  else if (copy_to_user(buf,file->data+start,n)) {
    printk(KERN_ERR "%s: copy_to_user() failed\n",DEVNAME);
    scan_unread(&file->scan,start); /* don't lose those bytes */
    ret=-EFAULT;
  } else
    ret=n;
  mutex_unlock(&file->lock);
  return ret;
}

static ssize_t scanner_write(struct file *filp,
			     const char __user *buf,
			     size_t count,
			     loff_t *f_pos) {
  File *file=filp->private_data;
  char *k;
  if (count>MAXWRITE) {		/* check before allocating, and locking */
    printk(KERN_ERR "%s: write() of %zu bytes exceeds limit of %d\n",
	   DEVNAME,count,MAXWRITE);
    return -EFBIG;
  }
  k=copy_in(buf,count);
  if (IS_ERR(k))
    return PTR_ERR(k);
  if (mutex_lock_interruptible(&file->lock)) {
    kvfree(k);
    return -ERESTARTSYS;
  }
  if (file->setseps) {		/* these bytes are the new separators */
    scan_setseps(&file->scan,k,count);
    file->setseps=0;
    kvfree(k);
  } else {			/* these bytes are the new data */
    kvfree(file->data);
    file->data=k;
    scan_setdata(&file->scan,file->data,count);
  }
  mutex_unlock(&file->lock);
  return count;
}

static long scanner_ioctl(struct file *filp,
			  unsigned int cmd,
			  unsigned long arg) {
  File *file=filp->private_data;
  if (cmd!=SCANNER_IOCTL_SETSEPS) {
    printk(KERN_WARNING "%s: unknown ioctl() request %u\n",DEVNAME,cmd);
    return -ENOTTY;
  }
  if (mutex_lock_interruptible(&file->lock))
    return -ERESTARTSYS;
  file->setseps=1;
  mutex_unlock(&file->lock);
  return 0;
}

static struct file_operations ops={
  .open=scanner_open,
  .release=scanner_release,
  .read=scanner_read,
  .write=scanner_write,
  .unlocked_ioctl=scanner_ioctl,
  .owner=THIS_MODULE
};

static int __init my_init(void) {
  int err;
  scan_init(&device.defaults);
  scan_setseps(&device.defaults,default_seps,sizeof(default_seps));
  err=alloc_chrdev_region(&device.devno,0,1,DEVNAME);
  if (err<0) {
    printk(KERN_ERR "%s: alloc_chrdev_region() failed\n",DEVNAME);
    return err;
  }
  cdev_init(&device.cdev,&ops);
  device.cdev.owner=THIS_MODULE;
  err=cdev_add(&device.cdev,device.devno,1);
  if (err) {
    printk(KERN_ERR "%s: cdev_add() failed\n",DEVNAME);
    unregister_chrdev_region(device.devno,1);
    return err;
  }
  printk(KERN_INFO "%s: init (major %d)\n",DEVNAME,MAJOR(device.devno));
  return 0;
}

static void __exit my_exit(void) {
  cdev_del(&device.cdev);
  unregister_chrdev_region(device.devno,1);
  printk(KERN_INFO "%s: exit\n",DEVNAME);
}

module_init(my_init);
module_exit(my_exit);
