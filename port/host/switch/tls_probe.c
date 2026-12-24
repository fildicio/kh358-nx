/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* One thread-local access, for the build to read back (scripts/check-switch-tls.py, run by
 * scripts/build-switch.sh on the linked ELF).
 *
 * The Switch build's thread pointer is libnx's soft one: -mtp=soft makes GCC call __aarch64_read_tp
 * and address _Thread_local storage off what it returns, TP + offset in two adds. GCC 15.2 does
 * something else under -fPIC (which port/switch/CMakeLists.txt must never add again): the address
 * becomes 2*TP + offset, and the first such access is a data abort. compose_cpu.c's per-thread state
 * is the port's TLS user, and its first read on hardware (24 Nov) was that abort.
 *
 * Nothing calls it, the build reads it: port/switch/CMakeLists.txt roots it for the NRO link's
 * --gc-sections (--undefined=khdays_tls_probe; this GCC ignores `retain`). */
static _Thread_local unsigned long khdays_tls_probe_slot;

unsigned long *khdays_tls_probe(void);

unsigned long *khdays_tls_probe(void)
{
    return &khdays_tls_probe_slot;
}
