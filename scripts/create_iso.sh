#!/bin/sh
set -e
KERNEL=${1:-build/kernel.elf}
INITRD=${2:-build/initrd.tar}
LIMINE=${3:-build/limine}
ISO=${4:-x86_64-os.iso}
rm -rf build/iso
mkdir -p build/iso/boot/limine build/iso/EFI/BOOT
cp "$KERNEL" build/iso/boot/kernel.elf
cp "$INITRD" build/iso/boot/initrd.tar
cp build/gen/wallpaper.png build/iso/boot/wallpaper.png
cp boot/limine.conf "$LIMINE/limine-bios.sys" "$LIMINE/limine-bios-cd.bin" \
   "$LIMINE/limine-uefi-cd.bin" build/iso/boot/limine/
cp "$LIMINE/BOOTX64.EFI" build/iso/EFI/BOOT/
xorriso -as mkisofs -R -r -J -b boot/limine/limine-bios-cd.bin \
    -no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
    -apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
    -efi-boot-part --efi-boot-image --protective-msdos-label \
    build/iso -o "$ISO" 2>/dev/null
"$LIMINE/limine" bios-install "$ISO" >/dev/null 2>&1
echo "created $ISO"
