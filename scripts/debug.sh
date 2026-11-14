#!/bin/sh
set -e
cd "$(dirname "$0")/.."
make iso disk
qemu-system-x86_64 -M q35 -m 1G -serial stdio -no-reboot -cdrom x86_64-os.iso -boot d \
    -drive file=disk.img,if=none,format=raw,id=disk0 -device virtio-blk-pci,drive=disk0 \
    -s -S &
sleep 1
gdb build/kernel.elf -ex "target remote :1234" -ex "break kmain" -ex "continue"
