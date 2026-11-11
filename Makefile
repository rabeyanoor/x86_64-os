CC      ?= gcc
QEMU    ?= qemu-system-x86_64
ISO     := x86_64-os.iso
KERNEL  := build/kernel.elf
LIMINE  := build/limine
OVMF    := build/ovmf/ovmf-code-x86_64.fd
DISK    := disk.img

LIMINE_URL := https://github.com/limine-bootloader/limine/releases/latest/download/limine-binary.tar.gz
OVMF_URL   := https://github.com/osdev0/edk2-ovmf-stable-bins/releases/latest/download/edk2-ovmf-bins.tar.gz

CFLAGS := -O2 -g -std=gnu11 -Wall -Wextra \
          -ffreestanding -fno-stack-protector -fno-stack-check -fno-pic \
          -fno-stack-clash-protection -fcf-protection=none \
          -fno-tree-loop-distribute-patterns \
          -m64 -march=x86-64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mno-80387 \
          -mcmodel=kernel -ffunction-sections -fdata-sections \
          -I kernel/src -MMD -MP
LDFLAGS := -nostdlib -static -no-pie -Wl,--gc-sections -Wl,-z,max-page-size=0x1000 \
           -Wl,-z,noexecstack -Wl,--build-id=none -T kernel/linker.ld

QEMUFLAGS := -M q35 -m 2G -serial stdio -no-reboot \
             -drive file=$(DISK),if=none,format=raw,id=disk0 -device virtio-blk-pci,drive=disk0

SRCS := $(shell find kernel/src -name '*.c' -o -name '*.S')
OBJS := $(patsubst kernel/src/%,build/obj/%.o,$(SRCS))

UCFLAGS := -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fno-stack-protector \
           -fno-pic -fcf-protection=none -fno-tree-loop-distribute-patterns \
           -fno-math-errno -MMD -MP
ULDFLAGS := -nostdlib -static -no-pie -Wl,--gc-sections -Wl,--build-id=none \
            -Wl,-z,noexecstack -T user/linker.ld
ULIB := build/user/crt0.o build/user/libc.o
UPROGS := $(patsubst user/bin/%.c,build/initrd/bin/%,$(wildcard user/bin/*.c))
UFILES := $(patsubst user/etc/%,build/initrd/etc/%,$(wildcard user/etc/*))
INITRD := build/initrd.tar

.PHONY: all kernel user iso disk run run-bios debug test clean distclean

all: iso
kernel: $(KERNEL)
user: $(INITRD)
iso: $(ISO)
disk: $(DISK)

$(DISK):
	truncate -s 64M $@
	mkfs.fat -F 32 -n X86OS $@ >/dev/null

$(KERNEL): $(OBJS) kernel/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJS) -o $@

build/obj/%.c.o: kernel/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/obj/%.S.o: kernel/src/%.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/user/crt0.o: user/lib/crt0.S
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/user/libc.o: user/lib/libc.c
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/user/%.o: user/bin/%.c
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/initrd/bin/%: build/user/%.o $(ULIB) user/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) $(ULDFLAGS) $(ULIB) $< -o $@

build/initrd/etc/%: user/etc/%
	@mkdir -p $(dir $@)
	cp $< $@

$(INITRD): $(UPROGS) $(UFILES)
	tar --format=ustar --owner=0 --group=0 -C build/initrd -cf $@ bin etc

$(LIMINE)/limine:
	@mkdir -p build
	curl -fL $(LIMINE_URL) | tar -xz -C build
	rm -rf $(LIMINE) && mv build/limine-binary $(LIMINE)
	$(MAKE) -C $(LIMINE)

$(OVMF):
	@mkdir -p build
	curl -fL $(OVMF_URL) | tar -xz -C build
	rm -rf build/ovmf && mv build/edk2-ovmf-bins build/ovmf

$(ISO): $(KERNEL) $(INITRD) limine.conf $(LIMINE)/limine
	rm -rf build/iso
	mkdir -p build/iso/boot/limine build/iso/EFI/BOOT
	cp $(KERNEL) build/iso/boot/kernel.elf
	cp $(INITRD) build/iso/boot/initrd.tar
	cp limine.conf $(LIMINE)/limine-bios.sys $(LIMINE)/limine-bios-cd.bin \
	   $(LIMINE)/limine-uefi-cd.bin build/iso/boot/limine/
	cp $(LIMINE)/BOOTX64.EFI build/iso/EFI/BOOT/
	xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
	   -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
	   -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
	   -efi-boot-part --efi-boot-image --protective-msdos-label \
	   build/iso -o $@ 2>/dev/null
	$(LIMINE)/limine bios-install $@

run: $(ISO) $(OVMF) $(DISK)
	$(QEMU) $(QEMUFLAGS) -drive if=pflash,unit=0,format=raw,file=$(OVMF),readonly=on -cdrom $(ISO)

run-bios: $(ISO) $(DISK)
	$(QEMU) $(QEMUFLAGS) -cdrom $(ISO) -boot d

debug: $(ISO) $(DISK)
	@echo "QEMU is waiting for gdb: run  gdb build/kernel.elf -ex 'target remote :1234'"
	$(QEMU) $(QEMUFLAGS) -cdrom $(ISO) -boot d -s -S

test: $(ISO)
	python3 tests/run_tests.py

clean:
	rm -rf build/obj build/iso build/user build/initrd $(INITRD) $(KERNEL) $(ISO)

distclean:
	rm -rf build $(ISO) $(DISK)

-include $(OBJS:.o=.d) $(wildcard build/user/*.d)
