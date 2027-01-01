/* compat_ps.c — NT10 process/thread (Ps*) compatibility exports.
 * NT10 currently has a kernel scheduler thread table and a single user
 * environment; these entry points expose real current IDs and minimal
 * process/thread descriptors, and report honest status for unsupported queries. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGE")

typedef struct {
    u32 pid;
    u32 ppid;
    u32 session_id;
    u32 exit_status;
    u64 image_base;
    u64 peb;
    u64 create_time;
    u64 exit_time;
    u64 sequence;
    char image_name[16];
    u64 job;
    u64 win32_process;
} ps_proc_t;

typedef struct {
    u32 tid;
    u32 pid;
    u32 exit_status;
    u32 freeze_count;
    u64 teb;
    u64 start_time;
    u64 process;
    u64 win32_thread;
} ps_thread_t;

static ps_proc_t g_ps_system_proc = {
    4, 0, 0, 0, 0, 0, 133500000000000000ULL, 0, 1, "System", 0, 0
};
static ps_thread_t g_ps_threads[16];
static u64 g_ps_proc_notify[8];
static u64 g_ps_thread_notify[8];
static u64 g_ps_image_notify[8];

EXPORT u64 PsGetCurrentProcess(void) { return (u64)&g_ps_system_proc; }
EXPORT u64 PsGetCurrentThread(void)
{
    int tid = sched_current_tid();
    if (tid < 0) tid = 0;
    if (tid > 15) tid = 15;
    g_ps_threads[tid].tid = (u32)tid;
    g_ps_threads[tid].pid = 4;
    g_ps_threads[tid].teb = ps_get_teb();
    g_ps_threads[tid].process = (u64)&g_ps_system_proc;
    return (u64)&g_ps_threads[tid];
}
EXPORT u32 PsGetCurrentProcessId(void) { return 4; }
EXPORT u32 PsGetCurrentThreadId(void)
{
    int tid = sched_current_tid();
    return tid < 0 ? 0 : (u32)tid;
}
EXPORT u64 PsGetCurrentThreadProcess(void) { return PsGetCurrentProcess(); }
EXPORT u32 PsGetCurrentThreadProcessId(void) { return 4; }
EXPORT u64 PsGetCurrentThreadStackBase(void)
{
    u64 x = (u64)&x;
    return (x + 0x3fffULL) & ~0x3fffULL;
}
EXPORT u64 PsGetCurrentThreadStackLimit(void)
{
    u64 x = (u64)&x;
    return ((x + 0x3fffULL) & ~0x3fffULL) - 0x4000ULL;
}
EXPORT u64 PsGetCurrentThreadTeb(void) { return ps_get_teb(); }
EXPORT u8 PsGetCurrentThreadPreviousMode(void) { return 0; }
EXPORT u32 PsGetCurrentProcessSessionId(void) { return 0; }
EXPORT u64 PsGetCurrentProcessWow64Process(void) { return 0; }
EXPORT u64 PsGetCurrentThreadWin32Thread(void) { return 0; }
EXPORT u64 PsGetCurrentProcessWin32Process(void) { return 0; }
EXPORT u64 PsGetCurrentServerSilo(void) { return 0; }
EXPORT u64 PsGetCurrentServerSiloName(void) { return 0; }
EXPORT u64 PsGetCurrentSilo(void) { return 0; }
EXPORT u64 PsGetHostSilo(void) { return 0; }

EXPORT u32 PsGetProcessId(void *proc)
{
    if (!proc) return 0;
    if (proc == (void *)&g_ps_system_proc) return g_ps_system_proc.pid;
    return *(u32 *)proc;
}
EXPORT u32 PsGetProcessInheritedFromUniqueProcessId(void *proc)
{
    if (!proc) return 0;
    if (proc == (void *)&g_ps_system_proc) return g_ps_system_proc.ppid;
    return *((u32 *)proc + 1);
}
EXPORT u64 PsGetProcessPeb(void *proc)
{
    if (!proc) return 0;
    if (proc == (void *)&g_ps_system_proc) return ps_get_peb();
    return *((u64 *)proc + 2);
}
EXPORT u64 PsGetProcessCreateTimeQuadPart(void *proc)
{
    if (!proc) return 0;
    if (proc == (void *)&g_ps_system_proc) return g_ps_system_proc.create_time;
    return *((u64 *)proc + 3);
}
EXPORT u32 PsGetProcessExitStatus(void *proc) { return proc ? *((u32 *)proc + 3) : 0; }
EXPORT u64 PsGetProcessExitTime(void *proc) { (void)proc; return 0; }
EXPORT u8 PsGetProcessExitProcessCalled(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessDebugPort(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessImageFileName(void *proc)
{
    if (proc == (void *)&g_ps_system_proc) return (u64)g_ps_system_proc.image_name;
    return 0;
}
EXPORT u64 PsGetProcessSectionBaseAddress(void *proc)
{
    if (!proc) return 0;
    if (proc == (void *)&g_ps_system_proc) return g_ps_system_proc.image_base;
    return *((u64 *)proc + 2);
}
EXPORT u32 PsGetProcessPriorityClass(void *proc) { (void)proc; return 32; /* NORMAL_PRIORITY_CLASS? */ }
EXPORT u32 PsGetProcessProtection(void *proc) { (void)proc; return 0; }
EXPORT u32 PsGetProcessSessionId(void *proc) { (void)proc; return 0; }
EXPORT u32 PsGetProcessSessionIdEx(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessWow64Process(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessWin32Process(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessWin32WindowStation(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessStartKey(void *proc) { (void)proc; return 0; }
EXPORT u32 PsGetProcessSequenceNumber(void *proc) { return proc == (void *)&g_ps_system_proc ? g_ps_system_proc.sequence : 0; }
EXPORT u64 PsGetProcessJob(void *proc) { (void)proc; return 0; }
EXPORT u64 PsGetProcessCommonJob(void *proc) { (void)proc; return 0; }

EXPORT u32 PsGetThreadId(void *thread)
{
    if (!thread) return 0;
    return *(u32 *)thread;
}
EXPORT u64 PsGetThreadProcess(void *thread)
{
    if (!thread) return 0;
    return *((u64 *)thread + 6);
}
EXPORT u32 PsGetThreadProcessId(void *thread) { return PsGetProcessId((void *)PsGetThreadProcess(thread)); }
EXPORT u64 PsGetThreadTeb(void *thread) { return thread ? *((u64 *)thread + 1) : 0; }
EXPORT u32 PsGetThreadExitStatus(void *thread) { return thread ? *((u32 *)thread + 2) : 0; }
EXPORT u64 PsGetThreadCreateTime(void *thread) { return thread ? *((u64 *)thread + 2) : 0; }
EXPORT u32 PsGetThreadFreezeCount(void *thread) { return thread ? *((u32 *)thread + 3) : 0; }
EXPORT u64 PsGetThreadWin32Thread(void *thread) { (void)thread; return 0; }
EXPORT u64 PsGetThreadProperty(void *thread, u32 a2) { (void)thread; (void)a2; return 0; }
EXPORT u8 PsGetThreadHardErrorsAreDisabled(void *thread) { (void)thread; return 0; }

EXPORT u32 PsLookupProcessByProcessId(u64 pid, u64 *out)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    if (pid == 4 || pid == 0) { *out = (u64)&g_ps_system_proc; return 0; }
    *out = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 PsLookupThreadByThreadId(u64 tid, u64 *out)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    if (tid < 16) { *out = (u64)PsGetCurrentThread(); return 0; }
    *out = 0;
    return STATUS_NOT_FOUND;
}
EXPORT u32 PsLookupProcessThreadByCid(void *cid, u64 *proc, u64 *thread)
{
    u32 pid = cid ? *(u32 *)cid : 4;
    u32 tid = cid ? *((u32 *)cid + 1) : 0;
    if (proc) *proc = 0; if (thread) *thread = 0;
    if (pid != 4 && pid != 0) return STATUS_NOT_FOUND;
    if (proc) *proc = (u64)&g_ps_system_proc;
    if (thread) *thread = PsGetCurrentThread();
    (void)tid;
    return 0;
}

EXPORT u8 PsIsSystemProcess(void *proc) { return proc == (void *)&g_ps_system_proc || PsGetProcessId(proc) == 4; }
EXPORT u8 PsIsSystemThread(void *thread) { return thread == (void *)PsGetCurrentThread() || PsGetThreadId(thread) == 0; }
EXPORT u8 PsIsProtectedProcess(void *proc) { (void)proc; return 0; }
EXPORT u8 PsIsProtectedProcessLight(void *proc) { (void)proc; return 0; }
EXPORT u8 PsIsProcessBeingDebugged(void *proc) { (void)proc; return 0; }
EXPORT u8 PsIsThreadTerminating(void *thread) { (void)thread; return 0; }
EXPORT u8 PsIsThreadImpersonating(void *thread) { (void)thread; return 0; }
EXPORT u8 PsIsProcessCommitRelinquished(void *proc) { (void)proc; return 0; }
EXPORT u8 PsIsCurrentThreadPrefetching(void) { return 0; }
EXPORT void PsSetCurrentThreadPrefetching(u8 v) { (void)v; }
EXPORT u8 PsIsDiskCountersEnabled(void) { return 0; }
EXPORT u8 PsIsComponentEnabled(u32 component) { (void)component; return 0; }

EXPORT u32 PsGetVersion(u32 *major, u32 *minor, u32 *build, void *csd)
{
    if (major) *major = 10;
    if (minor) *minor = 0;
    if (build) *build = 19045;
    if (csd) { *(u16 *)csd = 0; *((u16 *)csd + 1) = 0; }
    return 1;
}
EXPORT u32 PsCreateSystemThread(u64 *handle, u32 access, void *attrib, u64 process,
                                u64 start_routine, u64 start_context)
{
    int tid;
    (void)access; (void)attrib; (void)process;
    if (!start_routine) return STATUS_INVALID_PARAMETER;
    tid = thread_create("system", (u64 (*)(void *))start_routine, (void *)start_context, 16);
    if (tid < 0) return STATUS_INSUFFICIENT_RESOURCES;
    if (handle) *handle = (u64)(tid + 1);
    return 0;
}
EXPORT u32 PsCreateSystemThreadEx(u64 *handle, u64 access, u64 attrib, u64 process,
                                  u64 stack_size, u64 start_routine, u64 start_context, u8 create_flags, u64 *tid_out)
{
    (void)stack_size; (void)create_flags;
    if (tid_out) *tid_out = 0;
    return PsCreateSystemThread(handle, (u32)access, (void *)attrib, process, start_routine, start_context);
}
EXPORT void PsTerminateSystemThread(u32 exit_code) { thread_exit(exit_code); }
EXPORT u32 PsSuspendProcess(void *proc) { (void)proc; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 PsResumeProcess(void *proc) { (void)proc; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 PsGetContextThread(void *thread, void *ctx, u8 mode) { (void)thread; (void)ctx; (void)mode; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 PsSetContextThread(void *thread, void *ctx, u8 mode) { (void)thread; (void)ctx; (void)mode; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 PsQueryProcessCommandLine(void *proc, void *out) { (void)proc; (void)out; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 PsQueryProcessExceptionFlags(void *proc, void *out) { (void)proc; (void)out; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 PsQueryTotalCycleTimeProcess(void *proc, void *out) { (void)proc; if (out) *(u64 *)out = 0; return 0; }
EXPORT u64 PsGetProcessSignatureLevel(void *proc, void *out) { (void)proc; (void)out; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 PsSetProcessPriorityClass(void *proc, u32 cls) { (void)proc; (void)cls; return 0; }
EXPORT u32 PsSetProcessPriorityByClass(void *proc, u32 cls) { (void)proc; (void)cls; return 0; }
EXPORT u32 PsSetThreadHardErrorsAreDisabled(void *thread, u8 v) { (void)thread; (void)v; return 0; }
EXPORT u32 PsSetThreadProperty(void *thread, u32 prop, u64 value) { (void)thread; (void)prop; (void)value; return 0; }
EXPORT u32 PsSetProcessFaultInformation(void *proc, u64 info) { (void)proc; (void)info; return 0; }
EXPORT u32 PsSetProcessWin32Process(void *proc, u64 win32, u64 a3) { (void)proc; (void)win32; (void)a3; return 0; }
EXPORT u32 PsSetProcessWindowStation(void *proc, u64 ws) { (void)proc; (void)ws; return 0; }
EXPORT u32 PsSetThreadWin32Thread(void *thread, u64 win32, u64 a3) { (void)thread; (void)win32; (void)a3; return 0; }
EXPORT u32 PsSetProcessDxgProcess(void *proc, u64 dxg) { (void)proc; (void)dxg; return 0; }
EXPORT u32 PsSetProcessSecurityPort(void *proc, u64 port) { (void)proc; (void)port; return 0; }

EXPORT u32 PsSetCreateProcessNotifyRoutine(u64 routine, u8 remove)
{
    for (u32 i = 0; i < 8; i++) {
        if (!remove && !g_ps_proc_notify[i]) { g_ps_proc_notify[i] = routine; return 0; }
        if (remove && g_ps_proc_notify[i] == routine) { g_ps_proc_notify[i] = 0; return 0; }
    }
    return remove ? STATUS_NOT_FOUND : STATUS_INSUFFICIENT_RESOURCES;
}
EXPORT u32 PsSetCreateProcessNotifyRoutineEx(u64 routine, u8 remove) { return PsSetCreateProcessNotifyRoutine(routine, remove); }
EXPORT u32 PsSetCreateProcessNotifyRoutineEx2(u32 type, u64 routine, u8 remove) { (void)type; return PsSetCreateProcessNotifyRoutine(routine, remove); }
EXPORT u32 PsSetCreateThreadNotifyRoutine(u64 routine) { return PsSetCreateProcessNotifyRoutine(routine, 0); }
EXPORT u32 PsSetCreateThreadNotifyRoutineEx(u32 type, u64 routine) { (void)type; return PsSetCreateProcessNotifyRoutine(routine, 0); }
EXPORT u32 PsRemoveCreateThreadNotifyRoutine(u64 routine) { return PsSetCreateProcessNotifyRoutine(routine, 1); }
EXPORT u32 PsSetLoadImageNotifyRoutine(u64 routine) { return PsSetCreateProcessNotifyRoutine(routine, 0); }
EXPORT u32 PsSetLoadImageNotifyRoutineEx(u64 routine, u32 flags) { (void)flags; return PsSetCreateProcessNotifyRoutine(routine, 0); }
EXPORT u32 PsRemoveLoadImageNotifyRoutine(u64 routine) { return PsSetCreateProcessNotifyRoutine(routine, 1); }

#pragma code_seg()
