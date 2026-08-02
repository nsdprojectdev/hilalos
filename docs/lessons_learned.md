# Lessons Learned

## LL-0001

**Topic:** `EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL` function offsets

**Error:** Assumed the protocol struct started with a `Revision` field that doesn't exist. In reality the struct starts directly with `Reset`.

**Result:** All function pointers shifted by 8 bytes. `OutputString` was read at (+)0x10 instead of (+)0x08 → actually called `TestString`. `ClearScreen` was read at (+)0x38 instead of (+)0x30 → called `SetCursorPosition`.

**Symptom:** Bootloader doesn't crash; because `TestString` and `SetCursorPosition` return success silently, the bug goes unnoticed, but nothing is printed to screen.

**Fix:** Reviewed the UEFI 2.10 spec. `EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL` has no Revision field; it starts with Reset directly. Offsets corrected: OutputString (+)0x08, ClearScreen (+)0x30.

**To avoid recurrence:** When defining UEFI protocol structs, use the definition straight from EDK2 or the UEFI spec; never add guessed fields.

---

## LL-0002

**Topic:** Wrong GOP (Graphics Output Protocol) GUID

**Error:** The last two bytes of `gop_guid` were wrong: `0x86, 0xA0` (spec has `0x51, 0x6A`).

**Result:** `LocateProtocol` couldn't find GOP. Framebuffer info could not be obtained.

**Symptom:** "FB .... FAIL" printed, framebuffer address stays 0 in BIT.

**Fix:** GUID checked against the spec and corrected. The `((u8*)NULL)[0xDEA99D42]` hack in C code was also removed in favor of a proper static GUID array.

**To avoid recurrence:** Check every byte when copying GUIDs. Compile-time assertions or GUID constants can be used.

---

## LL-0003

**Topic:** Writing BIT (Boot Information Table) fields via a `u64*` array

**Error:** Array access like `u64 *bit = (u64*)0x80000; bit[0] = 0x414C4948;` didn't match the struct layout. `magic[4]` and `total_size` collided inside the same `u64`.

**Result:** `total_size` was written as 0 (the upper 32 bits of `bit[0]` were zero). `bit[1]=192` wrote to the wrong place instead of `version`/`total_size`. All other fields went to completely wrong offsets.

**Symptom:** Kernel reads wrong info from BIT (undetectable at the time because the kernel wasn't ready to read BIT).

**Fix:** After defining the struct, member access used: `BIT *bit = (BIT*)0x80000; bit->magic[0] = 'H';`.

**To avoid recurrence:** When placing a struct in a memory region, always use a struct pointer; never hand-compute offsets and write via arrays. Struct layout can be validated at compile time with `offsetof`/`sizeof`.

---

## LL-0004

**Topic:** `-e EfiMain` entry point in a UEFI PE image built with NASM

**Error:** When linking with `ld --subsystem 10 -e EfiMain`, the EfiMain symbol exists but `ld` sometimes doesn't mark the entry point correctly (relocation issue).

**Result:** AddressOfEntryPoint in the PE header may point to the wrong address; firmware crashes during boot.

**Symptom:** "Application failed to load" or QEMU drops straight to the UEFI shell.

**Fix:** Ensured `global EfiMain` is defined at the start of `.text` in NASM. Additionally passing `--image-base 0` to `ld` behaves more consistently.

**To avoid recurrence:** After linking, verify the entry point with `objcopy -O binary` or a PE header dump. Alternatively, use GNU-EFI's CRT.

---

## LL-0005

**Topic:** GOP output not visible in QEMU

**Error:** When running QEMU in `-nographic` mode, UEFI output written to the GOP framebuffer is not redirected to the serial port. Serial port and GOP are completely independent.

**Result:** Text written to GOP is not visible in `-nographic` mode. `screendump` also only captures legacy VGA, not GOP.

**Symptom:** Bootloader is running (waiting at HLT) but no output is visible. Can be mistaken for a crash, leading to unnecessary debugging.

**Fix:** The bootloader should write to both GOP and serial (dual output), or test with QEMU virtio-gpu. Real hardware testing is required.

**To avoid recurrence:** Add "serial console" output to the bootloader during development, or test with VNC/RFB.

---

## LL-0006

**Topic:** Register preservation while debugging over the serial port

**Error:** Instructions like `mov dx, 0x3F8; mov al, 'X'; out dx, al` were used to write characters to the serial port in the middle of the bootloader. These instructions clobbered RDX and RAX.

**Result:** Adding serial debug caused a GP fault in the bootloader; removing it made it work. Led to hours of searching for the error in the wrong place.

**Symptom:** Crash when the serial debug line is added, works when removed.

**Fix:** For debugging, either save registers to the stack in the function prologue (`push/pop`) or back up the registers used before entering debug code.

**To avoid recurrence:** Note which registers every asm line added for debugging modifies. Especially be aware of the volatile register list in the UEFI calling convention (Microsoft x64): RCX, RDX, R8, R9, R10, R11, RAX, XMM0-5 are volatile.

---

## LL-0007

**Topic:** GOP not found with QEMU `-display none` → kernel hangs at framebuffer init

**Date:** 2026-07-26

**Error:** `kernel/entry.c` does `goto halt` if the framebuffer address is 0. With QEMU `-display none`, the GOP protocol is not available, so `fb.addr = 0` in BIT. The kernel goes straight to halt after serial init; the CLI is never reached.

**Result:** Automated testing (capture with `-serial file:`) becomes impossible. Every test requires `-nographic` + a manual terminal.

**Symptom:** Prints "No framebuffer info in BIT" on serial and stops. Kernel data is not visible at `0x100000` via QEMU HMP `xp` because the kernel halts before starting.

**Fix:** If there's no framebuffer in entry.c, skip it and continue in serial-only mode. CLI and all kernel functions must work without a framebuffer. If there's no framebuffer, skip fb_puts calls.

**To avoid recurrence:** No hardware component should be mandatory at kernel startup. If framebuffer, ACPI, etc. are missing, skip them and continue. Standardize `-display none` + serial capture for testing.

---

## LL-0008

**Topic:** Using TCP backend for QEMU serial capture

**Date:** 2026-07-26

**Error:** Serial output couldn't be captured with `-serial file:` and `-serial pty` (devpts mode=600, file backend 0 bytes). `-nographic` works but can't be captured in a non-TTY environment.

**Result:** Hours spent trying wrong solutions.

**Fix:** Use `-serial tcp:127.0.0.1:PORT,server=on,wait=off`. Connect with a Python socket, read/write. Works bidirectionally, no PTY/file restrictions.

**To avoid recurrence:** First choice should be `-serial tcp:`. `-serial file:` is output-only, `-serial pty` has permission issues, `-nographic` requires a TTY. TCP socket works in every environment.

---

## LL-0009

**Topic:** GDT Code Segment Index Error → #GP on iretq

**Date:** 2026-07-29

**Error:** The kernel code segment was defined at GDT index 3 (0x18). In the GDT: index 1 = 64-bit code, index 2 = 32-bit code, index 3 = 64-bit code. TSS descriptors (index 7 and 8) were placed right after index 3. When `iretq` wrote 0x18 into CS, the selector ran into the high bytes of the TSS descriptor adjacent to that GDT entry. Result: selector exceeded limits, #GP(0x18).

**Symptom:** First `iretq` (keyboard/mouse interrupt return) gives #GP. QEMU: `error code 0x0000000000000018`. Behaves differently in UEFI boot than BIOS boot because UEFI leaves the GDT in a different initial state.

**Fix:** Use `GDT_CODE64 0x08` (index 1). GDT[1] is the 64-bit code segment followed by data segment (GDT[2]) and 32-bit code segment (GDT[3]) — all valid segment selectors. TSS moved to the end (index 7-8). Verified with `lretq` that CS == 0x08.

**To avoid recurrence:** The code segment index in the GDT should always be GDT[1]=0x08. If segment selector values change, all IDT gates (CS_SEL) and GDT references must be updated too. Keep the kernel code segment at the front of the GDT (index 1-2) and put wide descriptors like TSS at the end.

---

## LL-0010

**Topic:** Assembly Interrupt Handler vs GCC `__attribute__((interrupt))` — Stack Frame Mismatch

**Date:** 2026-07-29

**Error:** The NASM-written `isr_keyboard_raw` handler couldn't build the correct stack frame for `iretq`. Especially because GCC-derived C code uses GS/FS base (TLS, stack cookie, etc.), the frame left on the stack by the assembly handler before `iretq` didn't match the frame GCC expected. Result: #GP(0x30) — "segment selector index out of range or beyond GDT limits".

**Symptom:** Keyboard interrupt is received, handler enters, EOI sent, `iretq` crashes. Error code 0x30 = bits 13-15 (index) 0x6, pointing to GDT[6]. Despite CS_SEL=0x08 in the IDT keyboard gate, `iretq` loads 0x30 (GDT[6]) into CS.

**Fix:** Assembly handler removed, GCC `__attribute__((interrupt))` used. The compiler handles the iretq frame correctly (error code, interrupt frame, segment registers). GS/FS bases are preserved automatically.

**To avoid recurrence:** Use GCC `__attribute__((interrupt))` for x86_64 interrupt handlers whenever possible. If an assembly handler is required, ensure GS/FS MSRs are preserved and the `iretq` frame is in the correct format (SS:RSP, RFLAGS, CS:RIP, optional error code).

---

## LL-0011

**Topic:** Pending Interrupt After UEFI ExitBootServices (IRQ12)

**Date:** 2026-07-29

**Error:** UEFI firmware leaves certain interrupts unmasked after ExitBootServices(). Especially the PS/2 mouse (IRQ12) can be left unmasked by the firmware if present in the hardware. This pending interrupt fires as soon as the kernel executes `sti`. Since interrupt handlers and PIC aren't ready yet, it goes to #GP.

**Symptom:** #GP immediately after `sti` in UEFI boot. BIOS boot doesn't have this issue because BIOS leaves a cleaner state. Works fine in QEMU if no mouse is present. Inconsistent on real hardware.

**Fix:** All PIC masks set to 0xFF right before `sti`. Pending interrupts are blocked by the PIC; after kernel init completes, only needed IRQs are unmasked one by one.

**To avoid recurrence:** PIC/APIC initialization order should be: (1) PIC remap + mask all (0xFF) → (2) IDT setup → (3) STI → (4) Unmask needed IRQs. There's no guarantee which interrupts the firmware leaves unmasked in UEFI boot, so the kernel should always reset all masks.

---

## LL-0012

**Topic:** 64-bit `iretq` always pops 5 items (RIP, CS, RFLAGS, RSP, SS) — missing frame #GP(0x3E00)

**Date:** 2026-07-31

**Error:** In 64-bit long mode, even for ring 0→0 transitions, `iretq` **always** pops 5 qwords: RIP, CS, RFLAGS, RSP, SS. The task frame only contained 3 items (RIP, CS, RFLAGS). `iretq` read garbage memory below the frame for RSP and SS.

**Symptom:** First `iretq` gives #GP: QEMU `error code 0x0000000000003E00` (segment-selector error), `RIP=0x105831` (the iretq instruction in `.restore`). With an old (stale) kernel image, `RIP=0x200000B000001` (non-canonical) and `Err=0` were seen — the real error surfaced after refreshing the image. QEMU does not enforce 16-byte alignment for 64-bit iretq; alignment was not the issue.

**Fix:** Task frame expanded to 21 qwords: `[0..14] RAX..R15, [15] flag, [16] RIP, [17] CS, [18] RFLAGS, [19] saved_RSP, [20] SS (0x10)`. `task_go`/`task_create` (C) and `task_yield_asm` (.S) updated to use the same layout. The timer handler (interrupt from CPU) already includes SS:RSP, so it didn't change.

**To avoid recurrence:** Every frame returned via `iretq`/`sysretq` must contain 5 items: RIP, CS, RFLAGS, RSP, SS. The assumption "RSP/SS not needed since ring 0→0" is wrong — iretq always pops them in 64-bit mode. Frame layout must be consistent between C and asm.

---

## LL-0013

**Topic:** `sched_locked` completely blocked task switching during yield

**Date:** 2026-07-31

**Error:** `task_yield()` set `sched_locked = 1` then called `task_yield_asm()`. Inside `task_yield_asm`, `call task_sched` saw `sched_locked` = 1 and **returned immediately** → task switch never happened. Also, since `sched_locked` stayed 1 through the switch, when the new task called `task_yield()`, it returned immediately via `if (sched_locked) return;`, spinning in a loop, hogging the CPU and starving the CLI.

**Symptom:** The `counter` command didn't increment the demo counter; demo/worker seemed to never run. The system appeared stuck at the CLI.

**Fix:** 1) `sched_locked` check removed inside `task_sched()` — all callers (task_yield, timer handler, task_preempt) already check it themselves. 2) In `task_yield_asm`, `sched_locked = 0` is written **before** `call task_sched` — so the newly selected task can do its own yield. The timer handler (isr_timer_preempt) still only restores if `sched_locked != 0`, providing reentrancy protection.

**To avoid recurrence:** `sched_locked` is a reentrancy guard; it must not block task selection. The lock should only be held during the critical section (frame save/restore) and released before calling `task_sched`. Track who clears the lock and when: the lock "owner" (task_yield_asm) releases it.

---

## LL-0014

**Topic:** SS and saved_RSP swapped during `task_yield_asm` push

**Date:** 2026-07-31

**Error:** The push order in `task_yield_asm` was `pushq $0 (placeholder); pushq $0x10 (SS)`. Since the stack grows downward, the first push lands at the highest address (frame[20]) — so the placeholder went to frame[20] and SS was written to frame[19]. Then `movq %r10, 152(%rsp)` (offset 152 = frame[19]) overwrote SS with saved_RSP.

**Symptom:** Silent on AMD/QEMU because ring 0→0 iretq doesn't load SS (#GP none); would cause #GP on Intel or on ring changes.

**Fix:** Push order corrected: `pushq $0x10 (SS)` first, `pushq $0 (placeholder)` second. So SS goes to frame[20], the placeholder to frame[19], and then frame[19] = saved_RSP is written correctly. Layout is now identical to the C code (`task_go`/`task_create`).

**To avoid recurrence:** When pushing multiple items to the stack, order is critical: **the last push is at the lowest address**. Instead of thinking "this value goes to this frame index", verify the memory equivalent of the push order by address. Keep a comment block comparing the C and asm layouts in both files.
