ifeq ($(origin CC),default)
CC := $(if $(shell command -v x86_64-elf-gcc 2>/dev/null),x86_64-elf-gcc,gcc)
endif
HOSTCC  ?= cc
NASM    ?= nasm
QEMU    ?= qemu-system-x86_64
ISO     := x86_64-os.iso
KERNEL  := build/kernel.elf
LIMINE  := build/limine
OVMF    := build/ovmf/ovmf-code-x86_64.fd
DISK    := disk.img

LIMINE_URL := https://github.com/limine-bootloader/limine/releases/latest/download/limine-binary.tar.gz
OVMF_URL   := https://github.com/osdev0/edk2-ovmf-stable-bins/releases/latest/download/edk2-ovmf-bins.tar.gz

CFLAGS := -O2 -g -std=gnu11 -Wall -Wextra -Wframe-larger-than=4096 \
          -ffreestanding -fno-stack-check -fno-pic \
          -fstack-protector-strong -mstack-protector-guard=global -fno-stack-clash-protection -fcf-protection=none \
          -fno-tree-loop-distribute-patterns \
          -m64 -march=x86-64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -mno-80387 \
          -mcmodel=kernel -ffunction-sections -fdata-sections \
          -I include -iquote user/libc -MMD -MP
ifeq ($(SANITIZE),1)
CFLAGS += -fsanitize=undefined -fno-sanitize=alignment
endif
NASMFLAGS := -f elf64 -g -F dwarf
LDFLAGS := -nostdlib -static -no-pie -Wl,--gc-sections -Wl,-z,max-page-size=0x1000 \
           -Wl,-z,noexecstack -Wl,--build-id=none -T linker.ld

ifeq ($(shell uname -s),Darwin)
RUN_VIEW := -display cocoa,zoom-to-fit=on -audiodev coreaudio,id=snd0
else
RUN_VIEW := -display gtk,zoom-to-fit=on -audiodev none,id=snd0
endif

QEMUFLAGS := -M q35,i8042=off -m 1G -smp 4 -serial stdio -no-reboot $(RUN_VIEW) \
             -drive file=$(DISK),if=none,format=raw,id=disk0 -device virtio-blk-pci,drive=disk0 \
             -netdev user,id=net0 -device virtio-net-pci,netdev=net0,romfile= \
             -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0 \
             -device ich9-intel-hda -device hda-output,audiodev=snd0

KSRCS := $(shell find boot kernel gui -name '*.c' -o -name '*.asm') user/libc/sha256.c
KOBJS := $(patsubst %,build/obj/%.o,$(KSRCS)) build/obj/gen/font.c.o build/obj/gen/icons.c.o build/obj/gen/uifont.c.o

UCFLAGS := -O2 -std=gnu11 -Wall -Wextra -ffreestanding -fstack-protector-strong -mstack-protector-guard=global \
           -fno-pic -fcf-protection=none -fno-tree-loop-distribute-patterns \
           -fno-math-errno -I user/libc -I user/gui -I include/uapi -MMD -MP
ULDFLAGS := -nostdlib -static -no-pie -Wl,--gc-sections -Wl,--build-id=none \
            -Wl,-z,noexecstack -T user/linker.ld
ULIBSRCS := $(wildcard user/libc/*.c) $(wildcard user/gui/*.c)
ULIB := build/user/crt0.o $(patsubst user/%.c,build/user/%.o,$(ULIBSRCS)) build/user/gen/font.o
UPROGS := $(patsubst user/apps/%.c,build/initrd/bin/%,$(wildcard user/apps/*.c)) build/initrd/bin/shell build/initrd/bin/pkg
UFILES := $(patsubst user/rootfs/%,build/initrd/%,$(shell find user/rootfs -type f))
INITRD := build/initrd.tar
PKGS := $(notdir $(wildcard user/packages/*))
PKGFILES := $(patsubst %,build/initrd/var/pkg/%.pkg,$(PKGS))
PKGINDEX := build/initrd/var/pkg/INDEX

.PHONY: all kernel user desktop installer live-rootfs iso disk run run-bios debug test bench release toolchain-check \
        clean distclean

all: iso
kernel: $(KERNEL)
desktop: $(KERNEL)
installer: $(KERNEL)
user: $(INITRD)
live-rootfs: $(INITRD)

toolchain-check:
	@ok=1; for t in $(CC) $(NASM) $(QEMU) xorriso mkfs.fat python3 curl tar; do \
	    if command -v $$t >/dev/null 2>&1; then printf '  ok       %s\n' $$t; \
	    else printf '  missing  %s\n' $$t; ok=0; fi; done; \
	if [ $$ok = 1 ]; then echo "toolchain complete"; else echo "install the missing tools (see README)"; exit 1; fi

release: $(ISO)
	@mkdir -p build/release
	cp $(ISO) build/release/
	cd build/release && python3 -c "import hashlib,sys; d=open('$(ISO)','rb').read(); \
	    open('SHA256SUMS','w').write(hashlib.sha256(d).hexdigest()+'  $(ISO)\n')"
	@cat build/release/SHA256SUMS
iso: $(ISO)
disk: $(DISK)

$(KERNEL): $(KOBJS) linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(LDFLAGS) $(KOBJS) -o $@

build/obj/%.c.o: %.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/obj/%.asm.o: %.asm
	@mkdir -p $(dir $@)
	$(NASM) $(NASMFLAGS) $< -o $@

build/gen/font.c: assets/fonts/x86_64-os-8x16.txt scripts/mkfont.py
	@mkdir -p $(dir $@)
	python3 scripts/mkfont.py $< $@

build/gen/uifont.c: $(wildcard assets/fonts/inter-*.txt) scripts/mkglyphs.py
	@mkdir -p $(dir $@)
	python3 scripts/mkglyphs.py $@ assets/fonts/inter-regular.txt assets/fonts/inter-bold.txt assets/fonts/inter-large.txt

build/gen/icons.c: $(wildcard assets/icons/*.txt) scripts/mkicons.py
	@mkdir -p $(dir $@)
	python3 scripts/mkicons.py assets/icons $@

build/obj/gen/%.c.o: build/gen/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

build/user/gen/font.o: build/gen/font.c
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/user/crt0.o: user/crt0.asm
	@mkdir -p $(dir $@)
	$(NASM) $(NASMFLAGS) $< -o $@

build/user/%.o: user/%.c Makefile
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

build/initrd/bin/shell: build/user/shell/sh.o $(ULIB) user/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) $(ULDFLAGS) $(ULIB) $< -o $@

build/initrd/bin/%: build/user/apps/%.o $(ULIB) user/linker.ld
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) $(ULDFLAGS) $(ULIB) $< -o $@

build/initrd/bin/pkg: build/initrd/bin/xpm
	cp $< $@

build/initrd/%: user/rootfs/%
	@mkdir -p $(dir $@)
	cp $< $@

.SECONDEXPANSION:
build/initrd/var/pkg/%.pkg: user/packages/%/package.txt $$(wildcard user/packages/$$*/*.c) $(ULIB) user/linker.ld
	@mkdir -p build/pkg/$*/bin $(dir $@)
	$(CC) $(filter-out -MMD -MP,$(UCFLAGS)) $(ULDFLAGS) $(ULIB) $(filter %.c,$^) -o build/pkg/$*/bin/$*
	cp $< build/pkg/$*/MANIFEST
	tar --format=ustar --owner=0 --group=0 -C build/pkg/$* -cf $@ MANIFEST bin/$*

$(PKGINDEX): $(PKGFILES) scripts/mkindex.py
	python3 scripts/mkindex.py build/initrd/var/pkg $@

build/initrd/usr/share/backgrounds/lake.png: build/gen/wallpaper.png
	@mkdir -p $(dir $@)
	cp $< $@

build/initrd/usr/share/sounds/chime.wav: scripts/mkchime.py
	@mkdir -p $(dir $@)
	python3 scripts/mkchime.py $@

$(INITRD): $(UPROGS) $(UFILES) $(PKGFILES) $(PKGINDEX) build/initrd/usr/share/backgrounds/lake.png \
           build/initrd/usr/share/sounds/chime.wav
	tar --format=ustar --owner=0 --group=0 -C build/initrd -cf $@ .

$(LIMINE)/limine:
	@mkdir -p build
	curl -fL $(LIMINE_URL) | tar -xz -C build
	rm -rf $(LIMINE) && mv build/limine-binary $(LIMINE)
	$(MAKE) -C $(LIMINE) CC=$(HOSTCC)

$(OVMF):
	@mkdir -p build
	curl -fL $(OVMF_URL) | tar -xz -C build
	rm -rf build/ovmf && mv build/edk2-ovmf-bins build/ovmf

$(ISO): $(KERNEL) $(INITRD) boot/limine.conf build/gen/wallpaper.png $(LIMINE)/limine
	sh scripts/create_iso.sh $(KERNEL) $(INITRD) $(LIMINE) $@

build/gen/wallpaper.png: scripts/mkwallpaper.py
	@mkdir -p $(dir $@)
	python3 scripts/mkwallpaper.py $@

$(DISK):
	truncate -s 64M $@
	mkfs.fat -F 32 -n X86_64OS $@ >/dev/null

run: $(ISO) $(OVMF) $(DISK)
	$(QEMU) $(QEMUFLAGS) -drive if=pflash,unit=0,format=raw,file=$(OVMF),readonly=on -cdrom $(ISO)

run-bios: $(ISO) $(DISK)
	$(QEMU) $(QEMUFLAGS) -cdrom $(ISO) -boot d

debug: $(ISO) $(DISK)
	@echo "QEMU is waiting for gdb: gdb $(KERNEL) -ex 'target remote :1234'"
	$(QEMU) $(QEMUFLAGS) -cdrom $(ISO) -boot d -s -S

test: $(ISO) $(OVMF)
	python3 tests/run_tests.py

bench: $(ISO)
	python3 tests/benchmark.py

clean:
	rm -rf build/obj build/iso build/user build/initrd $(INITRD) $(KERNEL) $(ISO)

distclean:
	rm -rf build $(ISO) $(DISK)

-include $(KOBJS:.o=.d) $(shell find build/user -name '*.d' 2>/dev/null)
