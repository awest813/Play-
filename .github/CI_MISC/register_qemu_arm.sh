#!/bin/sh
# Has the kernel run 32 bit ARM programs with QEMU, in containers too (F: the
# interpreter is opened now, so it needn't exist where the programs run).
# Debian's packages don't do it on ARM64, where the CPU is expected to do it.
set -e
BINFMT=/proc/sys/fs/binfmt_misc
[ -e $BINFMT/register ] || mount -t binfmt_misc binfmt_misc $BINFMT
if [ -e $BINFMT/qemu-arm ]; then echo -1 > $BINFMT/qemu-arm; fi
MAGIC='\x7fELF\x01\x01\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\x28\x00'
MASK='\xff\xff\xff\xff\xff\xff\xff\x00\xff\xff\xff\xff\xff\xff\xff\xff\xfe\xff\xff\xff'
printf '%s' ":qemu-arm:M::$MAGIC:$MASK:$(command -v qemu-arm-static):OCF" > $BINFMT/register
