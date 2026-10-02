#include <stdint.h>
#include <boot/limine.h>

__attribute__((used, section(".limine_requests")))
static volatile uint64_t base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request fb_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t requests_start[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t requests_end[] = LIMINE_REQUESTS_END_MARKER;

static void halt(void) {
    for (;;)
        asm volatile ("cli; hlt");
}

void kmain(void) {
    if (!LIMINE_BASE_REVISION_SUPPORTED(base_revision))
        halt();
    if (!fb_request.response || fb_request.response->framebuffer_count < 1)
        halt();

    struct limine_framebuffer *fb = fb_request.response->framebuffers[0];
    volatile uint32_t *px = fb->address;
    uint64_t pitch = fb->pitch / 4;

    for (uint64_t y = 0; y < fb->height; y++)
        for (uint64_t x = 0; x < fb->width; x++)
            px[y * pitch + x] = 0x001E3A5F;

    uint64_t bx = (fb->width - 200) / 2, by = (fb->height - 100) / 2;
    for (uint64_t y = by; y < by + 100; y++)
        for (uint64_t x = bx; x < bx + 200; x++)
            px[y * pitch + x] = 0x00FFFFFF;

    halt();
}
