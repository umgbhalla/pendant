"""Stock fw 1.1.5 (0e21a768aec0) app-core addresses used by the RAM payload loader.

Recovered 2026-12-17 from our own slot dump (dumps/flash, 0x14000-0x94000) with
arm-zephyr-eabi-objdump; evidence column = how each was identified. Thumb calls need |1.
"""
FW = '1.1.5 0e21a768aec0'

FUNCS = {
    # name: (address, evidence)
    'k_thread_create':   (0x4F0BC, 'BT TX init 0x3984C: r0=thread r1=stack r2=1024 r3=entry, sp+12 prio=-9, sp+24/28 K_NO_WAIT; matches kernel threads "BT TX" prio -9'),
    'k_thread_name_set': (0x4EB84, 'called right after with (thread, "BT TX" @0x8B59B) and (rx queue, "BT RX" @0x8B5A1)'),
    'k_work_queue_init': (0x50484, 'BT RX init 0x3985A, before k_work_queue_start'),
    'k_work_queue_start': (0x504B8, 'BT RX 0x3986C: (q, stack, 2200, prio -8, cfg)'),
    'k_work_submit':     (0x50288, 'mov r1,r0; ldr r0,=k_sys_work_q(0x200084D0); b.w k_work_submit_to_queue'),
    'k_work_submit_to_queue': (0x744CA, 'z_work_submit_to_queue 0x501B4 then BASEPRI-locked reschedule'),
    'k_msleep':          (0x67220, 'ResetDevice 0x2044C: r0=1000; ms->ticks (x32768/1000, ceil) then b.w z_impl_k_sleep'),
    'z_impl_k_sleep':    (0x51CD0, 'tail of k_msleep, takes k_timeout_t ticks (r0:r1)'),
    'getopt':            (0x2BB64, 'devmem dump 0x31D68 call with "a:s:w:" @0x88D78'),
    'getopt_state_get':  (0x2BCC8, 'ldr r0,=0x200023A0; bx lr'),
    'devmem_dump_cmd':   (0x31D44, 'loads "a:s:w:"; sets global optind 0x200023B8=1 but getopt reads state struct -> one-shot bug'),
}

DATA = {
    'k_sys_work_q':        (0x200084D0, 'literal in k_work_submit; == "sysworkq" thread in kernel threads'),
    'getopt_state':        (0x200023A0, '{opterr,+4 optind,+8 optopt,+12 optreset,+16 optarg,+20 place}'),
    'getopt_state.optind': (0x200023A4, 'reset to 1 to re-arm devmem dump'),
    'getopt_state.place':  (0x200023B4, 'EMSG "" = 0x0008D20D (literal 0x2BC84)'),
    'getopt_global_optind': (0x200023B8, 'written =1 by devmem dump; not read by getopt'),
    'getopt_EMSG':         (0x0008D20D, 'empty string'),
}

CONST = {
    'sizeof_k_thread_est': 0x108,   # BT TX 0x20007A70 -> BT RX 0x20007B78; poll 0x200039C0 -> storage 0x20003AC8
    'sys_clock_hz': 32768,
    'CONFIG_ASSERT': True,          # __ASSERT calls in kernel/work.c (lines 958/994) -> never k_thread_create from ISR
    'num_irqs': 69, 'vtor_flash': 0x14200, 'mpu_ram_rbar': 0x20002001,
}
