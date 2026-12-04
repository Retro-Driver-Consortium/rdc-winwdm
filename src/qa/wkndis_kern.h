/* The test kernel of WKNDIS.SYS's host test (qa/wkndis_test.c): the NT
 * kernel, HAL and I/O manager services the host image calls
 * (qa/wkndis_host/ntddk.h), over processors simulated by threads of which
 * exactly one runs at a time. Which one runs next is decided at every
 * service call, from a seed: the same seed gives the same interleaving.
 * DPCs run on processors of their own, timers on a virtual clock that moves
 * only when no processor can run, and IRQL and spin locks are tracked per
 * processor. Pool, device extensions and MDLs are each given pages of their
 * own, and made unreadable when freed, so that a use after free faults.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKNDIS_KERN_H
#define WINWDM_QA_WKNDIS_KERN_H
#include <ntddk.h>

/* A scenario: seed, the chance in percent of a switch at each service call,
 * and the number of DPC processors (each a processor of its own). */
void kern_start(unsigned seed, unsigned preempt, unsigned dpcProcessors);
/* A processor running fn at PASSIVE_LEVEL; at most 12. */
int kern_spawn(void (*fn)(void *), void *arg, const char *name);
/* Runs every processor until each spawned one has returned. */
void kern_run(void);

/* The test's own checks: a failure ends the scenario (and the process). */
void kern_fail(const char *format, ...) __attribute__((noreturn, format(printf, 1, 2)));
#define KCHECK(c) do { if (!(c)) kern_fail("%s:%d: %s", __FILE__, __LINE__, #c); } while (0)
void kern_point(void);                   /* a point where another processor may run */
void kern_sleep(unsigned ms);            /* this processor waits, virtual time */
void kern_stall(unsigned ms);            /* the same at any IRQL, as a stall spins while time passes */
void kern_quiesce(void);                 /* waits until no DPC is queued or running */
int kern_done(int thread);
ULONGLONG kern_now(void);
void kern_fail_mapping(int on);          /* MmMapLockedPages fails for an MDL with the can-fail flag */
int kern_map_flags(void);                /* the MDL flags the last MmMapLockedPages was given */
/* Queue a same-processor ISR at the next acquisition of this lock.
 * Interrupt masking defers it until the saved interrupt flag is restored. */
void kern_interrupt_on_lock(PKSPIN_LOCK lock, void (*fn)(void *), void *arg);
int kern_interrupts_enabled(void);
int kern_irql(void);
int kern_locks(void);                    /* spin locks this processor holds */
int kern_self(void);
unsigned kern_random(unsigned n);       /* from the seed's sequence */

/* Memory: what is outstanding of each kind, and a forced failure of the
 * n-th pool allocation from now (0: none). */
enum { KM_POOL, KM_MDL, KM_DEVICE, KM_KEY, KM_KINDS };
long kern_outstanding(int kind);
void kern_fail_pool_after(unsigned n);

/* Devices: a physical device object of the test's bus, its counts of the
 * Plug and Play minors that reached it, and a Plug and Play IRP sent to the
 * top of a stack. */
PDEVICE_OBJECT kern_make_pdo(void);
unsigned kern_pdo_seen(PDEVICE_OBJECT pdo, UCHAR minor);
NTSTATUS kern_power(PDEVICE_OBJECT top, SYSTEM_POWER_STATE state);
NTSTATUS kern_pnp(PDEVICE_OBJECT top, UCHAR minor);
NTSTATUS kern_irp(PDEVICE_OBJECT top, UCHAR major, UCHAR minor);
PDEVICE_OBJECT kern_named(const char *name);
PDRIVER_OBJECT kern_make_driver(void);
/* An IRP with one query parameter (the relation, id or text type), its
 * answer's Information in *information; the bus PDO's count of
 * IoInvalidateDeviceRelations for its BusRelations; the references
 * ObReferenceObject took on an object and ObDereferenceObject has not
 * dropped. */
NTSTATUS kern_irp_info(PDEVICE_OBJECT top, UCHAR major, UCHAR minor, ULONG parameter, ULONG_PTR *information);
unsigned kern_pdo_invalidated(PDEVICE_OBJECT pdo);
long kern_references(PVOID object);

/* The driver key of a physical device object. */
void kern_reg_set(PDEVICE_OBJECT pdo, const char *name, ULONG type, const void *data, ULONG length);
int kern_reg_get(PDEVICE_OBJECT pdo, const char *name, ULONG *type, void *data, ULONG *length);

/* The driver host's own key, which ZwOpenKey finds by this absolute path (what
 * DllInitialize is given), emptied of values; and a value of it. A path of NULL
 * or another path finds nothing. */
void kern_host_key(const char *path);
void kern_host_set(const char *name, ULONG type, const void *data, ULONG length);

/* A subkey of the driver key that ZwOpenKey finds ("Sub", "Sub\\Deeper"); its
 * values are set by kern_reg_set with the path before the name. */
void kern_reg_subkey(PDEVICE_OBJECT pdo, const char *path);

/* Files the host may open by path: their bytes, the size the system reports
 * for them (more than the bytes: a file that ends early) and a read that
 * fails; the most a read gives at once (0: all asked); files open now. */
void kern_file_set(const char *path, const void *data, ULONG length, ULONG reported, int failRead);
void kern_file_chunk(ULONG bytes);
unsigned kern_files_open(void);
/* Symbolic links: the target of one, NULL when none; one made by the test. */
const char *kern_link(const char *link);
void kern_link_set(const char *link, const char *target);
/* The next IoCreateDevice fails. */
void kern_fail_device(void);
/* A timer expires now, its DPC not queued: the test runs it itself. */
void kern_expire_timer(PKTIMER timer);

/* What DbgPrint was given: the number of lines that contain text. */
unsigned kern_logged(const char *text);

/* The supplicant's door (record 0036, section 3.3): the privilege a user-mode
 * caller holds (SeSinglePrivilegeCheck's answer, yes unless set), and its
 * file objects and controls: a create, cleanup and close of a file object of
 * a device, and a control sent on one, the output written into out and its
 * Information in *information. kern_ioctl_start sends a control without
 * waiting: kern_ioctl_done says whether it has completed, kern_ioctl_end
 * waits for it and answers its status, kern_cancel cancels it. */
void kern_set_privilege(int held);
PFILE_OBJECT kern_file(void);
NTSTATUS kern_open(PDEVICE_OBJECT device, PFILE_OBJECT file, KPROCESSOR_MODE mode);
NTSTATUS kern_cleanup(PDEVICE_OBJECT device, PFILE_OBJECT file);
NTSTATUS kern_close(PDEVICE_OBJECT device, PFILE_OBJECT file);
PIRP kern_ioctl_start(PDEVICE_OBJECT device, PFILE_OBJECT file, ULONG code, const void *in, ULONG inLength,
    ULONG outLength);
int kern_ioctl_done(PIRP irp);
NTSTATUS kern_ioctl_end(PIRP irp, void *out, ULONG outLength, ULONG_PTR *information);
void kern_cancel(PIRP irp);
NTSTATUS kern_ioctl(PDEVICE_OBJECT device, PFILE_OBJECT file, ULONG code, const void *in, ULONG inLength,
    void *out, ULONG outLength, ULONG_PTR *information);

#endif
