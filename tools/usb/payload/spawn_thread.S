/* spawn_thread.S: RAM payload for stock fw 1.1.5. Linked at 0x20068200.
 * isr_stub (IRQ32 via RAM vector table) -> k_work_submit(&work) -> [sysworkq thread]
 * work_handler -> k_thread_create(thread_entry) + k_thread_name_set("ours").
 * thread_entry: heartbeat++ every 1000 ms forever. RAM only; reboot removes it.
 * NO NVMC / UICR / NAND access anywhere in this file. Do not add any.
 */
    .syntax unified
    .thumb
    .equ K_WORK_SUBMIT,     0x50288 | 1
    .equ K_THREAD_CREATE,   0x4F0BC | 1
    .equ K_THREAD_NAME_SET, 0x4EB84 | 1
    .equ K_MSLEEP,          0x67220 | 1
    .equ WORK,       0x20068400      /* struct k_work {node, handler, queue, flags} */
    .equ HEARTBEAT,  0x20068410
    .equ STATUS,     0x20068414      /* +0 tid, +4 submit rc, +8 isr hits */
    .equ NAME,       0x20068420
    .equ THREAD,     0x20068800      /* struct k_thread (0x108 est., 0x200 reserved) */
    .equ STACK,      0x20069000
    .equ STACK_SIZE, 0x1000
    .equ PRIO,       14              /* preemptible, same as shell_uart */

    .text
    .global isr_stub, work_handler, thread_entry

    .thumb_func
isr_stub:                    /* handler mode; only ISR-safe calls here */
    push    {r4, lr}
    ldr     r4, =STATUS
    ldr     r0, [r4, #8]
    adds    r0, #1
    str     r0, [r4, #8]
    ldr     r0, =WORK
    ldr     r3, =K_WORK_SUBMIT
    blx     r3
    str     r0, [r4, #4]
    pop     {r4, pc}             /* EXC_RETURN */

    .thumb_func
work_handler:                /* sysworkq thread context, r0 = &work */
    push    {r4, lr}
    sub     sp, #32
    movs    r4, #0
    str     r4, [sp, #0]         /* p1 */
    str     r4, [sp, #4]         /* p2 */
    str     r4, [sp, #8]         /* p3 */
    movs    r3, #PRIO
    str     r3, [sp, #12]        /* prio */
    str     r4, [sp, #16]        /* options */
    str     r4, [sp, #24]        /* delay = K_NO_WAIT (lo) */
    str     r4, [sp, #28]        /* delay (hi) */
    ldr     r0, =THREAD
    ldr     r1, =STACK
    ldr     r2, =STACK_SIZE
    ldr     r3, =thread_entry
    ldr     ip, =K_THREAD_CREATE
    blx     ip
    ldr     r1, =STATUS
    str     r0, [r1, #0]         /* tid */
    ldr     r1, =NAME
    ldr     ip, =K_THREAD_NAME_SET
    blx     ip
    add     sp, #32
    pop     {r4, pc}

    .thumb_func
thread_entry:
    ldr     r4, =HEARTBEAT
1:  ldr     r0, [r4]
    adds    r0, #1
    str     r0, [r4]
    mov.w   r0, #1000
    ldr     ip, =K_MSLEEP
    blx     ip
    b       1b

    .ltorg
