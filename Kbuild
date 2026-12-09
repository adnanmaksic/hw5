# Kbuild -- read by the kernel build system (instead of Makefile).
# The module, Scanner.ko, is the driver plus the scanning core.
obj-m := Scanner.o
Scanner-objs := Driver.o scan.o
ccflags-y := -DDEVNAME='"Scanner"'
