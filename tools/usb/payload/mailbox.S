/* mailbox.S: RPC mailbox thread "rpc" for stock fw 1.1.5. Linked at 0x20068500.
 * Host writes REQ.arg0/arg1, then REQ.opcode (non-zero) via devmem. The thread polls every 50 ms,
 * calls ONE of a fixed allowlist of read-only firmware functions, writes RES, then clears REQ.opcode.
 * Safe by construction: no call-by-address, no NVMC/UICR/NAND/flash access.
 *   op 1  k_uptime_ticks()        0x74570  -> RES.lo/hi = u64 ticks (32768 Hz)   [kernel uptime]
 *   op 2  k_cycle_get_32()        0x711EE  -> RES.lo    = u32 hw cycles          [kernel cycles]
 *   op 3  battery_get(buf, 1)     0x1B10C  -> RES.lo/hi = {u16 mV, s16 mA, s8 C, u8 %, u8 mAh, -} [battery info]
 *   other -> RES.status = 0xBAD0C0DE
 */
    .syntax unified
    .thumb
    .equ K_UPTIME_TICKS,    0x74570 | 1
    .equ K_CYCLE_GET_32,    0x711EE | 1
    .equ BATTERY_GET,       0x1B10C | 1
    .equ K_WORK_SUBMIT,     0x50288 | 1
    .equ K_THREAD_CREATE,   0x4F0BC | 1
    .equ K_THREAD_NAME_SET, 0x4EB84 | 1
    .equ K_MSLEEP,          0x67220 | 1
    .equ REQ,     0x20068430   /* +0 opcode, +4 arg0, +8 arg1 */
    .equ RES,     0x20068440   /* +0 status, +4 lo, +8 hi, +12 seq, +16 echo opcode */
    .equ WORK2,   0x20068460   /* struct k_work */
    .equ STATUS2, 0x20068470   /* +0 tid, +4 submit rc, +8 isr hits, +12 poll loops */
    .equ NAME2,   0x20068480   /* "rpc" */
    .equ THREAD2, 0x20068A00
    .equ STACK2,  0x2006A000
    .equ STACK2_SIZE, 0x1000
    .equ PRIO,    14

    .text
    .global isr2, work_handler2, rpc_entry

    .thumb_func
isr2:
    push    {r4, lr}
    ldr     r4, =STATUS2
    ldr     r0, [r4, #8]
    adds    r0, #1
    str     r0, [r4, #8]
    ldr     r0, =WORK2
    ldr     r3, =K_WORK_SUBMIT
    blx     r3
    str     r0, [r4, #4]
    pop     {r4, pc}

    .thumb_func
work_handler2:
    push    {r4, lr}
    sub     sp, #32
    movs    r4, #0
    str     r4, [sp, #0]
    str     r4, [sp, #4]
    str     r4, [sp, #8]
    movs    r3, #PRIO
    str     r3, [sp, #12]
    str     r4, [sp, #16]
    str     r4, [sp, #24]
    str     r4, [sp, #28]
    ldr     r0, =THREAD2
    ldr     r1, =STACK2
    ldr     r2, =STACK2_SIZE
    ldr     r3, =rpc_entry
    ldr     ip, =K_THREAD_CREATE
    blx     ip
    ldr     r1, =STATUS2
    str     r0, [r1, #0]
    ldr     r1, =NAME2
    ldr     ip, =K_THREAD_NAME_SET
    blx     ip
    add     sp, #32
    pop     {r4, pc}

    .thumb_func
rpc_entry:
    ldr     r4, =REQ
    ldr     r5, =RES
loop:
    ldr     r6, =STATUS2
    ldr     r0, [r6, #12]
    adds    r0, #1
    str     r0, [r6, #12]
    ldr     r7, [r4, #0]          /* opcode */
    cmp     r7, #0
    beq     idle
    movs    r0, #0
    str     r0, [r5, #4]
    str     r0, [r5, #8]
    cmp     r7, #1
    beq     op_uptime
    cmp     r7, #2
    beq     op_cycles
    cmp     r7, #3
    beq     op_battery
    ldr     r0, =0xBAD0C0DE
    b       done
op_uptime:
    ldr     ip, =K_UPTIME_TICKS
    blx     ip
    str     r0, [r5, #4]
    str     r1, [r5, #8]
    movs    r0, #0
    b       done
op_cycles:
    ldr     ip, =K_CYCLE_GET_32
    blx     ip
    str     r0, [r5, #4]
    movs    r0, #0
    b       done
op_battery:
    adds    r0, r5, #4            /* 8-byte struct -> RES.lo/hi */
    movs    r1, #1                /* fetch, exactly as 'battery info' */
    ldr     ip, =BATTERY_GET
    blx     ip
done:
    str     r0, [r5, #0]          /* status */
    str     r7, [r5, #16]         /* echo opcode */
    ldr     r0, [r5, #12]
    adds    r0, #1
    str     r0, [r5, #12]         /* seq */
    movs    r0, #0
    str     r0, [r4, #0]          /* clear REQ.opcode last = completion */
idle:
    movs    r0, #50
    ldr     ip, =K_MSLEEP
    blx     ip
    b       loop

    .ltorg
