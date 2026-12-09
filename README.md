# hw5

CS 452 HW5: Driversity -- a Linux kernel module that implements a scanner
as a character device, /dev/Scanner. Each open of it is a separate scanner
that splits a sequence of bytes into tokens at separators. The separators
are set with ioctl(fd,0,0) followed by write(), the data is set with
write(), and tokens are read with read(). read returns the next piece of the
token, 0 at the end of a token, and -1 at the end of the data.

The full documentation (build, interface, design, testing) is in
[Scanner/README](Scanner/README).

## Layout

    Scanner/        my driver, scanning core, test suite, and README
    Hello/          the skeleton driver (provided, unchanged)
    TryScanner.c    the example program (provided, unchanged)
    hw.pdf          the assignment

## Quick start (on the VM)

    cd Scanner
    make            build Scanner.ko
    make install    insmod it and create /dev/Scanner
    make unit       test suite against the scanning core, in user space
    make test       test suite against /dev/Scanner, plus driver-only tests
    make try        TryScanner on /etc/passwd
    make transcript all of the above, saved in transcript.txt
    make uninstall
