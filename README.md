# x86_64-os

An x86_64 operating system written in C and assembly: its own kernel, a
graphical desktop, a live ISO with an installer, and a package manager.
It boots with Limine on BIOS and UEFI.

## Build

Ubuntu or Debian:

```sh
sudo apt install build-essential nasm make xorriso dosfstools mtools qemu-system-x86 python3 curl
make
```

macOS:

```sh
brew install x86_64-elf-gcc nasm qemu xorriso dosfstools mtools
make
```

`make toolchain-check` lists missing tools. The first build downloads Limine.

## Run

```sh
make run        # UEFI in QEMU
make run-bios   # BIOS in QEMU
```

## Test

```sh
make test       # boots the ISO in QEMU and runs every test suite
make release    # ISO and SHA256SUMS in build/release
```

## License

MIT, see [LICENSE](LICENSE).
