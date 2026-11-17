#include <stdint.h>
#include <stddef.h>
#include <kernel/boot_info.h>

__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

__attribute__((used, section(".limine_requests")))
static volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST_ID,
    .revision = 0,
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_mp_request mp_request = {
    .id = LIMINE_MP_REQUEST_ID,
    .revision = 0,
    .flags = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_firmware_type_request firmware_request = {
    .id = LIMINE_FIRMWARE_TYPE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_bootloader_info_request loader_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_executable_cmdline_request cmdline_request = {
    .id = LIMINE_EXECUTABLE_CMDLINE_REQUEST_ID,
    .revision = 0
};

static struct boot_info info;

static int ends_with(const char *s, const char *tail) {
    uint64_t n = 0, m = 0;
    while (s[n])
        n++;
    while (tail[m])
        m++;
    if (m > n)
        return 0;
    for (uint64_t i = 0; i < m; i++)
        if (s[n - m + i] != tail[i])
            return 0;
    return 1;
}

const void *boot_module(const char *name, uint64_t *size) {
    if (!module_request.response)
        return 0;
    for (uint64_t i = 0; i < module_request.response->module_count; i++) {
        struct limine_file *m = module_request.response->modules[i];
        if (m->path && ends_with(m->path, name)) {
            *size = m->size;
            return m->address;
        }
    }
    return 0;
}

int boot_info_collect(void) {
    if (!LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision))
        return -1;
    if (!framebuffer_request.response || framebuffer_request.response->framebuffer_count < 1)
        return -1;
    if (!memmap_request.response || !hhdm_request.response)
        return -1;
    info.framebuffer = framebuffer_request.response->framebuffers[0];
    info.memmap = memmap_request.response;
    info.hhdm_offset = hhdm_request.response->offset;
    info.rsdp = rsdp_request.response ? rsdp_request.response->address : 0;
    info.mp = mp_request.response;
    if (module_request.response && module_request.response->module_count > 0) {
        struct limine_file *m = module_request.response->modules[0];
        info.initrd = m->address;
        info.initrd_size = m->size;
    }
    info.uefi = firmware_request.response &&
                firmware_request.response->firmware_type != LIMINE_FIRMWARE_TYPE_X86BIOS;
    info.loader_name = loader_request.response ? loader_request.response->name : "Limine";
    info.loader_version = loader_request.response ? loader_request.response->version : "";
    info.cmdline = cmdline_request.response && cmdline_request.response->cmdline
                 ? cmdline_request.response->cmdline : "";
    return 0;
}

int boot_option(const char *key, char *value, int size) {
    const char *p = info.cmdline;
    int klen = 0;
    while (key[klen])
        klen++;
    while (p && *p) {
        while (*p == ' ')
            p++;
        int match = 1;
        for (int i = 0; i < klen; i++)
            if (p[i] != key[i])
                match = 0;
        if (match && p[klen] == '=') {
            p += klen + 1;
            int n = 0;
            while (*p && *p != ' ' && n < size - 1)
                value[n++] = *p++;
            value[n] = 0;
            return 1;
        }
        while (*p && *p != ' ')
            p++;
    }
    return 0;
}

int boot_flag_off(const char *key) {
    char v[8];
    return boot_option(key, v, sizeof v) && v[0] == 'o' && v[1] == 'f' && v[2] == 'f';
}

const struct boot_info *boot_info(void) {
    return &info;
}
