// Minimal test program for ELF loader
// Compiled as a standalone ELF64 executable
// Just loops forever after boot
__attribute__((section(".text.start"))) void _start(void) {
    while (1) {
        __asm__ volatile("hlt");
    }
}
