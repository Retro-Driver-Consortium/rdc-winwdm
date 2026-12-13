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
int kern_work_pending(void);             /* work items queued by ExQueueWorkItem not yet returned */
int kern_done(int thread);
ULONGLONG kern_now(void);
void kern_interlock_cpu(int hasXadd, unsigned count);
unsigned kern_interlock_probes(void);
unsigned kern_interlock_saves(void);
unsigned kern_interlock_restores(void);
void kern_fail_mapping(int on);
unsigned kern_legacy_maps(void);
unsigned kern_safe_maps(void);
unsigned kern_map_priority(void);
PMDL kern_last_safe_mdl(void);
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
void kern_fail_mdl(void);
void kern_mdl_probe_fails(int fail);
void kern_mdl_free_hook(void (*hook)(PMDL));
void kern_system_lookup(PVOID (*lookup)(const char *));
void kern_error_log_provider(int nt, PVOID allocate, PVOID write);

/* Devices: a physical device object of the test's bus, its counts of the
 * Plug and Play minors that reached it, and a Plug and Play IRP sent to the
 * top of a stack. */
PDEVICE_OBJECT kern_make_pdo(void);
unsigned kern_pdo_seen(PDEVICE_OBJECT pdo, UCHAR minor);
NTSTATUS kern_power(PDEVICE_OBJECT top, SYSTEM_POWER_STATE state);
NTSTATUS kern_pnp(PDEVICE_OBJECT top, UCHAR minor);
NTSTATUS kern_pci_start(PDEVICE_OBJECT top, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated);
void kern_hold_dpc(PKDPC dpc);
BOOLEAN kern_dpc_waiting(void);
unsigned kern_remove_queue_calls(void);  /* KeRemoveQueueDpc calls so far */
void kern_irq_expect(ULONG vector, KIRQL level, KAFFINITY affinity, BOOLEAN shared, KINTERRUPT_MODE mode);
void kern_irq_status(NTSTATUS status);
void kern_irq_fire_on_connect(void);
int kern_irq_fire_async_on_connect(const BOOLEAN *entered);
void kern_irq_fire_on_disconnect(void);  /* the line fires as IoDisconnectInterrupt is entered */
unsigned kern_irq_connects(void);
unsigned kern_irq_disconnects(void);
unsigned kern_irq_synchronizes(void);
BOOLEAN kern_irq_connected(void);
BOOLEAN kern_irq_fire(void);
/* Once, after the next KeSynchronizeExecution releases the interrupt lock. */
void kern_irq_after_sync(void (*fn)(void));

/* Record 0112: routines a hosted image looks up (absent by bit), the thread's
 * processor and affinity, and the PCI PDO's standard bus interface. */
enum { KR_PROCESSOR = 1, KR_TARGET = 2, KR_AFFINITY = 4 };
void kern_routines_absent(unsigned mask);
void kern_affinity_stuck(int cpu);       /* a move lands here (-1: where asked) */
unsigned kern_affinity_sets(void);
unsigned kern_affinity_reverts(void);
int kern_cpu(void);
void kern_set_cpu(int cpu);
enum { KB_ANSWER, KB_REFUSE, KB_PEND };
void kern_bus_interface(int mode);
unsigned kern_bus_references(void);
unsigned kern_bus_dereferences(void);

enum { KD_REFUSE_ADAPTER = 1, KD_REFUSE_COMMON = 2, KD_REFUSE_GRANT = 4,
       KD_REFUSE_MAP = 8, KD_REFUSE_SCATTER = 16, KD_NO_SLAVE = 32,
       KD_UNALIGNED = 64, KD_ABOVE_LIMIT = 128, KD_FEW_REGISTERS = 256,
       KD_NO_SCATTER = 512, KD_REFUSE_FLUSH = 1024, KD_NO_BUILD = 2048, KD_DEFER = 4096,
       KD_NULL_BUILD = 8192, KD_REFUSE_CALCULATE = 16384, KD_REFUSE_V2 = 32768 };
void kern_physical_fold(int on);
/* A test's own answer for MmGetPhysicalAddress: nonzero replaces the
 * identity address (record 0129: blocks a fixture places below 1 MB). */
extern LONGLONG (*kern_physical_hook)(PVOID address);
void kern_pci_config(ULONG offset, ULONG value);
void kern_interrupt_vector_refused(int refused);
void kern_pci_bar_size(ULONG offset, ULONG size);   /* a BAR's aperture for sizing writes */
enum { KD_PUT, KD_ALLOC_COMMON, KD_FREE_COMMON, KD_GRANT, KD_FREE_MAP,
       KD_MAP, KD_FLUSH, KD_GET_SCATTER, KD_PUT_SCATTER, KD_FREE_CHANNEL, KD_BUILD_SCATTER };
extern BOOLEAN kern_dma_layer;           /* record 0112: lists for a NET_BUFFER's range */
extern ULONG kern_dma_length;
extern PVOID kern_dma_va;
void kern_dma_mark_abandoned(BOOLEAN direct);
int kern_dma_reap_abandoned(void);
int kern_dma_run_deferred(void);         /* KD_DEFER: the held list's routine, at DISPATCH_LEVEL */
extern unsigned kern_dma_fault, kern_dma_refuse_after, kern_dma_count;
extern unsigned kern_dma_events[256];
extern DEVICE_DESCRIPTION kern_dma_description;
extern ULONG kern_dma_bytes;
extern BOOLEAN kern_dma_cached, kern_dma_write;
/* Each common buffer at a physical address of its own (else all at 0x200000). */
void kern_dma_distinct_physical(int on);

void kern_pci_location(PDEVICE_OBJECT pdo, ULONG bus, ULONG device, ULONG function);
void kern_pci_empty(int empty);
/* Called after each PCI configuration read the provider answers, with its offset (NULL: none). */
void kern_pci_read_hook(void (*fn)(ULONG offset));
ULONG_PTR kern_last_pci_port(void);
void kern_fail_pci_mapping(int fail);
unsigned kern_unmaps(void);
ULONGLONG kern_unmapped_address(unsigned index);
NTSTATUS kern_irp(PDEVICE_OBJECT top, UCHAR major, UCHAR minor);
PDEVICE_OBJECT kern_named(const char *name);
PDRIVER_OBJECT kern_make_driver(void);
/* Deletions as WDMHOST.SYS makes them: the token ask gives for a device,
 * asked before the deletion, reported to fn after the kernel's deletion, and
 * a device with one attached above deleted only once that one detaches
 * (kern_delete_waiting until then); the number reported so far. */
void kern_delete_report(PVOID (*ask)(PDEVICE_OBJECT), void (*fn)(PVOID));
int kern_delete_waiting(PDEVICE_OBJECT device);
unsigned kern_deletes_reported(void);
/* While on, the next report is held (one) until kern_delete_report_release,
 * and a deleted device's memory is given to the next unnamed device made,
 * as a pool reuses an address. */
void kern_delete_report_hold(int on);
/* Called before each KeAcquireSpinLock taken at PASSIVE_LEVEL, in the
 * caller's thread (NULL: none). */
void kern_lock_hook(void (*fn)(void));
void kern_delete_report_release(void);
/* A reference a file holds: the device's memory stays after its deletion
 * until released. */
void kern_device_hold(PDEVICE_OBJECT device);
void kern_device_release(PDEVICE_OBJECT device);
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
/* The device's DevicePropertyDriverKeyName (none until it is set). */
void kern_driver_key_name(PDEVICE_OBJECT pdo, const WCHAR *name);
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

/* Fail the next attach, holding its source through deletion for the caller. */
void kern_fail_attach(PDEVICE_OBJECT *held);
void kern_on_attach(void (*action)(PDEVICE_OBJECT));
/* A timer expires now, its DPC not queued: the test runs it itself. */
void kern_expire_timer(PKTIMER timer);

/* What DbgPrint was given: the number of lines that contain text. */
unsigned kern_logged(const char *text);
/* The number of lines ever printed exactly equal to line (its newline
 * included; not limited to the window kern_logged reads), and the number
 * of DbgPrint calls so far. */
unsigned kern_logged_line(const char *line);
unsigned kern_log_count(void);
/* Every line DbgPrint is given, as it is given (NULL: none). */
void kern_log_hook(void (*fn)(const char *line));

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
