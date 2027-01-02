/* kernel_net_events.h — NT10 kernel dispatcher objects for user handles.
 * Real NtCreateEvent / NtSetEvent / NtResetEvent / NtPulseEvent /
 * NtWaitForSingleObject / NtWaitForMultipleObjects backing store, plus the
 * event-object bridge used by native AFD EVENT_SELECT. */
#ifndef NT10_KERNEL_NET_EVENTS_H
#define NT10_KERNEL_NET_EVENTS_H

typedef struct nt10_kobj nt10_kobj;

/* Create a real handle-backed kernel event (type 0=Notification,
 * 1=Synchronization). Returns 0 on failure (pool exhausted / bad args). */
u64 nt10_kobj_create_event(u32 type, u32 initial, const char *name);
/* True when a live named object with this name already exists. */
int nt10_kobj_name_in_use(const char *name);
/* Open an existing named event (increments refcount, returns new handle). */
u64 nt10_kobj_open_event(const char *name);
/* Close a kernel-object handle. Returns 1 when the handle was ours. */
int nt10_kobj_close(u64 handle);
/* Reference an event object by handle for AFD/long-lived use. */
nt10_kobj *nt10_kobj_event_ref(u64 handle);
void nt10_kobj_put(nt10_kobj *obj);
/* Signal an event object (Notification wakes all, Synchronization wakes one). */
void nt10_kobj_signal(nt10_kobj *obj);
u32 nt10_kobj_reset(nt10_kobj *obj);
u32 nt10_kobj_pulse(nt10_kobj *obj);
u32 nt10_kobj_read_state(nt10_kobj *obj);
/* Legacy FAT12/16/32-style semaphore objects (ReactOS KeSemaphore semantics). */
u64 nt10_kobj_create_semaphore(u32 initial, u32 limit, const char *name);
u64 nt10_kobj_open_semaphore(const char *name);
u32 nt10_kobj_release_semaphore(u64 handle, u32 release_count, u32 *prev_out);
u32 nt10_kobj_query_semaphore(u64 handle, u32 *cur_out, u32 *max_out);
/* Mutant objects (recursive ownership, ReactOS/Windows semantics). */
u64 nt10_kobj_create_mutant(u32 initial_owner, const char *name);
u64 nt10_kobj_open_mutant(const char *name);
u32 nt10_kobj_release_mutant(u64 handle, u32 *prev_out);
u32 nt10_kobj_query_mutant(u64 handle, u32 *count_out, u32 *owned_by_caller,
                           u32 *abandoned_out, u32 *owner_tid_out);
/* Wait for a single event, semaphore or mutant; timeout is a relative 100ns
 * interval, NULL means infinite. Returns NTSTATUS_WAIT_0 (0), 0x80
 * STATUS_ABANDONED_WAIT_0, or 0x102 STATUS_TIMEOUT. */
u32 nt10_kobj_wait(nt10_kobj *obj, const i64 *rel_timeout_100ns);
u32 nt10_kobj_wait_handle(u64 handle, const i64 *rel_timeout_100ns);
/* Wait for an array of event handles. Returns 0..count-1 on success. */
u32 nt10_kobj_wait_multi(const u64 *handles, u32 count, u8 wait_all,
                         const i64 *rel_timeout_100ns);
int kernel_net_events_selftest(void);

#endif
