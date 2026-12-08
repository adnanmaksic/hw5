PATH=/usr/bin:/bin:/sbin

# The module, Scanner.ko, is built by the kernel's build system, as
# described in Kbuild.  Everything else here is for user-space programs.
name:=Scanner
module:=$(name).ko

KDIR :=/lib/modules/$(shell uname -r)/build
PWD  :=$(shell pwd)

UCFLAGS:=-Wall -Wextra -g -std=gnu11

.PHONY: modules clean install uninstall try test unit valgrind transcript

modules: ; $(MAKE) -C $(KDIR) M=$(PWD) $@

$(module): Driver.c scan.c scan.h Kbuild ; $(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) $@ || true
	rm -f TryScanner TestScan TestScanner try.out try.ref

install: $(module)
	sudo rmmod $(name) || true
	sudo insmod $(module)
	sudo rm -f /dev/$(name) || true
	sudo mknod -m a+rw /dev/$(name) c $$(bash ./getmaj $(name)) 0

uninstall:
	sudo rmmod $(name) || true
	sudo rm -f /dev/$(name) || true

# --- user-space programs ---

TryScanner: TryScanner.c
	gcc -o $@ $< $(UCFLAGS)

TestScan: TestScan.c Suite.c scan.c Suite.h scan.h
	gcc -o $@ TestScan.c Suite.c scan.c $(UCFLAGS)

TestScanner: TestScanner.c Suite.c Suite.h
	gcc -o $@ TestScanner.c Suite.c $(UCFLAGS) -pthread

# The example from the assignment, on /etc/passwd, compared with the
# same split done by tr(1): one token per line, empty fields dropped.
try: TryScanner
	./TryScanner </etc/passwd >try.out
	tr -s ':\n' '\n\n' </etc/passwd | sed '/^$$/d' >try.ref
	cat try.out
	cmp try.out try.ref && echo "TryScanner output matches tr(1)"

# Unit test of the scanning core, in user space (no driver needed).
unit: TestScan
	./TestScan

# Full test of the installed driver.
test: TestScanner
	./TestScanner

# Unit test under valgrind, for user-space leaks in the core and suite.
valgrind: TestScan
	valgrind --leak-check=full --error-exitcode=1 ./TestScan >/dev/null

# Everything, on the VM, recorded in transcript.txt for submission.
transcript:
	script -q -e -c '\
	  set -x; uname -a; \
	  make clean && make && make install && \
	  ls -l /dev/$(name) && grep $(name) /proc/devices && \
	  make unit && make test && make try; \
	  make uninstall; sudo dmesg | grep $(name): | tail -5' transcript.txt
