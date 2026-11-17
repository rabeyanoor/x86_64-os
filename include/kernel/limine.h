#pragma once

#include <stdint.h>

#define LIMINE_MAGIC_A 0xc7b1dd30df4c8b88
#define LIMINE_MAGIC_B 0x0a82e883a194f07b

#define LIMINE_BASE_REVISION(N) { 0xf9562b2d5c95a6c8, 0x6a7b384944536bdc, (N) }
#define LIMINE_BASE_REVISION_SUPPORTED(v) ((v)[2] == 0)

#define LIMINE_REQUESTS_START_MARKER \
    { 0xf6b8f4b39de7d1ae, 0xfab91a6940fcb9cf, 0x785c6ed015d3e316, 0x181e920a7852b9d9 }
#define LIMINE_REQUESTS_END_MARKER { 0xadc0e0531bb10d03, 0x9572709f31764c62 }

#define LIMINE_FRAMEBUFFER_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x9d5827dcd881dd75, 0xa3148604f6fab11b }
#define LIMINE_FRAMEBUFFER_RGB 1

struct limine_framebuffer {
    void *address;
    uint64_t width, height;
    uint64_t pitch;
    uint16_t bpp;
    uint8_t memory_model;
    uint8_t red_mask_size, red_mask_shift;
    uint8_t green_mask_size, green_mask_shift;
    uint8_t blue_mask_size, blue_mask_shift;
    uint8_t reserved[7];
    uint64_t edid_size;
    void *edid;
};

struct limine_framebuffer_response {
    uint64_t revision;
    uint64_t framebuffer_count;
    struct limine_framebuffer **framebuffers;
};

struct limine_framebuffer_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_framebuffer_response *response;
};

#define LIMINE_MEMMAP_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x67cf3d9d378a806f, 0xe304acdfc50c3c62 }

enum {
    LIMINE_MEMMAP_USABLE,
    LIMINE_MEMMAP_RESERVED,
    LIMINE_MEMMAP_ACPI_RECLAIMABLE,
    LIMINE_MEMMAP_ACPI_NVS,
    LIMINE_MEMMAP_BAD_MEMORY,
    LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE,
    LIMINE_MEMMAP_EXECUTABLE_AND_MODULES,
    LIMINE_MEMMAP_FRAMEBUFFER,
    LIMINE_MEMMAP_RESERVED_MAPPED,
};

struct limine_memmap_entry {
    uint64_t base;
    uint64_t length;
    uint64_t type;
};

struct limine_memmap_response {
    uint64_t revision;
    uint64_t entry_count;
    struct limine_memmap_entry **entries;
};

struct limine_memmap_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_memmap_response *response;
};

#define LIMINE_HHDM_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x48dcf1cb8ad2b852, 0x63984e959a98244b }

struct limine_hhdm_response {
    uint64_t revision;
    uint64_t offset;
};

struct limine_hhdm_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_hhdm_response *response;
};

#define LIMINE_MODULE_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x3e7e279702be32af, 0xca1c4f3bd1280cee }

struct limine_file {
    uint64_t revision;
    void *address;
    uint64_t size;
    char *path;
    char *string;
};

struct limine_module_response {
    uint64_t revision;
    uint64_t module_count;
    struct limine_file **modules;
};

struct limine_module_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_module_response *response;
};

#define LIMINE_FIRMWARE_TYPE_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x8c2f75d90bef28a8, 0x7045a4688eac00c3 }
#define LIMINE_FIRMWARE_TYPE_X86BIOS 0
#define LIMINE_FIRMWARE_TYPE_UEFI32  1
#define LIMINE_FIRMWARE_TYPE_UEFI64  2

struct limine_firmware_type_response {
    uint64_t revision;
    uint64_t firmware_type;
};

struct limine_firmware_type_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_firmware_type_response *response;
};

#define LIMINE_BOOTLOADER_INFO_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0xf55038d8e2a1202f, 0x279426fcf5f59740 }

struct limine_bootloader_info_response {
    uint64_t revision;
    char *name;
    char *version;
};

struct limine_bootloader_info_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_bootloader_info_response *response;
};

#define LIMINE_RSDP_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0xc5e77b6b397e7b43, 0x27637845accdcf3c }

struct limine_rsdp_response {
    uint64_t revision;
    uint64_t address;
};

struct limine_rsdp_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_rsdp_response *response;
};

#define LIMINE_EXECUTABLE_CMDLINE_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x4b161536e598651e, 0xb390ad4a2f1f303a }

struct limine_executable_cmdline_response {
    uint64_t revision;
    char *cmdline;
};

struct limine_executable_cmdline_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_executable_cmdline_response *response;
};

#define LIMINE_MP_REQUEST_ID \
    { LIMINE_MAGIC_A, LIMINE_MAGIC_B, 0x95a67b819a1b857e, 0xa0b61b723b6a73e0 }

struct limine_mp_info;
typedef void (*limine_goto_address)(struct limine_mp_info *);

struct limine_mp_info {
    uint32_t processor_id;
    uint32_t lapic_id;
    uint64_t reserved;
    limine_goto_address goto_address;
    uint64_t extra_argument;
};

struct limine_mp_response {
    uint64_t revision;
    uint32_t flags;
    uint32_t bsp_lapic_id;
    uint64_t cpu_count;
    struct limine_mp_info **cpus;
};

struct limine_mp_request {
    uint64_t id[4];
    uint64_t revision;
    struct limine_mp_response *response;
    uint64_t flags;
};
