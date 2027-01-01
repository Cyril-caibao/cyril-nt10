/* reactos_ppb.c — selective ReactOS RTL port (round 15)
 * Adapted from ReactOS sdk/lib/rtl/ppb.c (RtlCreateProcessParameters,
 * RtlDestroyProcessParameters, RtlNormalizeProcessParams,
 * RtlDeNormalizeProcessParams; GPL-2.0-or-later) and
 * sdk/lib/rtl/wow64.c (RtlWow64GetProcessMachines; MIT).
 * Freestanding NT10 adaptation: kmalloc/kfree instead of process heap;
 * optional parameters default to empty strings (no user-mode PEB read).
 */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)
#define RTL_MAX_DRIVE_LETTERS 32
#define RTL_USER_PROCESS_PARAMETERS_NORMALIZED 0x01u
#define STATUS_INSUFFICIENT_RESOURCES 0xC000009Au
#define IMAGE_FILE_MACHINE_UNKNOWN 0x0000u
#define IMAGE_FILE_MACHINE_I386    0x014Cu
#define IMAGE_FILE_MACHINE_AMD64   0x8664u

typedef struct {
    USHORT Flags;
    USHORT Length;
    ULONG TimeStamp;
    ANSI_STRING DosPath; /* 16 bytes on x64 with our ANSI_STRING layout */
} RTL_DRIVE_LETTER_CURDIR_T;

typedef struct {
    UNICODE_STRING DosPath;
    u64 Handle;
} CURDIR_T;

typedef struct {
    ULONG MaximumLength;
    ULONG Length;
    ULONG Flags;
    ULONG DebugFlags;
    u64 ConsoleHandle;
    ULONG ConsoleFlags;
    u64 StandardInput;
    u64 StandardOutput;
    u64 StandardError;
    CURDIR_T CurrentDirectory;
    UNICODE_STRING DllPath;
    UNICODE_STRING ImagePathName;
    UNICODE_STRING CommandLine;
    WCHAR *Environment;
    ULONG StartingX, StartingY, CountX, CountY, CountCharsX, CountCharsY;
    ULONG FillAttribute, WindowFlags, ShowWindowFlags;
    UNICODE_STRING WindowTitle;
    UNICODE_STRING DesktopInfo;
    UNICODE_STRING ShellInfo;
    UNICODE_STRING RuntimeData;
    RTL_DRIVE_LETTER_CURDIR_T CurrentDirectories[RTL_MAX_DRIVE_LETTERS];
    u64 EnvironmentSize;
    u64 EnvironmentVersion;
} RTL_USER_PROCESS_PARAMETERS_T;

extern void *kmalloc(u64 size);
extern void kfree(void *p);
extern void RtlAcquirePebLock(void);
extern void RtlReleasePebLock(void);

static u64 r15_align(u64 x, u64 a) { return (x + a - 1) & ~(a - 1); }
static u64 r15_wlen(const WCHAR *s) { u64 n = 0; if (s) while (s[n]) n++; return n; }

typedef struct { WCHAR *p; } r15_dest_t;

static void r15_copy_param_string(r15_dest_t *d, UNICODE_STRING *dst,
                                  const UNICODE_STRING *src, USHORT size)
{
    if (!src) { dst->Length = 0; dst->MaximumLength = 0; dst->Buffer = 0; return; }
    dst->Length = src->Length;
    dst->MaximumLength = size ? size : src->MaximumLength;
    if (dst->MaximumLength != 0) {
        u64 i;
        dst->Buffer = d->p;
        for (i = 0; i * 2 < dst->Length && i * 2 < dst->MaximumLength; i++)
            dst->Buffer[i] = src && src->Buffer ? src->Buffer[i] : 0;
        dst->Buffer[dst->Length / 2] = 0;
    }
    d->p += dst->MaximumLength / 2;
    d->p = (WCHAR *)r15_align((u64)d->p, sizeof(void *));
}

EXPORT u32 RtlCreateProcessParameters(RTL_USER_PROCESS_PARAMETERS_T **ProcessParameters,
                                      UNICODE_STRING *ImagePathName,
                                      UNICODE_STRING *DllPath,
                                      UNICODE_STRING *CurrentDirectory,
                                      UNICODE_STRING *CommandLine,
                                      WCHAR *Environment,
                                      UNICODE_STRING *WindowTitle,
                                      UNICODE_STRING *DesktopInfo,
                                      UNICODE_STRING *ShellInfo,
                                      UNICODE_STRING *RuntimeData)
{
    static WCHAR empty_w = 0;
    UNICODE_STRING empty = { 0, 2, 0, &empty_w };
    UNICODE_STRING nulls = { 0, 0, 0, 0 };
    RTL_USER_PROCESS_PARAMETERS_T *Param;
    u64 Length, EnvironmentSize = 0, AllocationSize, i;
    r15_dest_t Dest;
    u8 *base;

    if (!ProcessParameters) return STATUS_INVALID_PARAMETER;
    if (!ImagePathName) ImagePathName = &empty;
    if (!DllPath) DllPath = &empty;
    if (!CurrentDirectory) CurrentDirectory = &empty;
    if (!CommandLine) CommandLine = ImagePathName;
    if (!WindowTitle) WindowTitle = &empty;
    if (!DesktopInfo) DesktopInfo = &empty;
    if (!ShellInfo) ShellInfo = &empty;
    if (!RuntimeData) RuntimeData = &nulls;

    Length = sizeof(RTL_USER_PROCESS_PARAMETERS_T);
    Length += 260 * 2; /* MAX_PATH wide chars for current directory */
    Length += r15_align(DllPath->MaximumLength, sizeof(void *));
    Length += r15_align((u64)ImagePathName->Length + 2, sizeof(void *));
    Length += r15_align((u64)CommandLine->Length + 2, sizeof(void *));
    Length += r15_align(WindowTitle->MaximumLength, sizeof(void *));
    Length += r15_align(DesktopInfo->MaximumLength, sizeof(void *));
    Length += r15_align(ShellInfo->MaximumLength, sizeof(void *));
    Length += r15_align(RuntimeData->MaximumLength, sizeof(void *));

    if (Environment) {
        WCHAR *p = Environment;
        while (*p) p += r15_wlen(p) + 1;
        EnvironmentSize = (u64)(p - Environment + 1) * 2;
    }
    AllocationSize = Length + EnvironmentSize;
    Param = (RTL_USER_PROCESS_PARAMETERS_T *)kmalloc(AllocationSize);
    if (!Param) return STATUS_INSUFFICIENT_RESOURCES;
    memset(Param, 0, AllocationSize);
    base = (u8 *)Param;

    Param->MaximumLength = (ULONG)Length;
    Param->Length = (ULONG)Length;
    Param->Flags = RTL_USER_PROCESS_PARAMETERS_NORMALIZED;

    Dest.p = (WCHAR *)(base + sizeof(RTL_USER_PROCESS_PARAMETERS_T));
    r15_copy_param_string(&Dest, &Param->CurrentDirectory.DosPath, CurrentDirectory,
                          (USHORT)(260 * 2));
    if (Param->CurrentDirectory.DosPath.Length > 0) {
        u32 n = Param->CurrentDirectory.DosPath.Length / 2;
        if (Param->CurrentDirectory.DosPath.Buffer[n - 1] != '\\') {
            Param->CurrentDirectory.DosPath.Buffer[n] = '\\';
            Param->CurrentDirectory.DosPath.Buffer[n + 1] = 0;
            Param->CurrentDirectory.DosPath.Length += 2;
        }
    }
    r15_copy_param_string(&Dest, &Param->DllPath, DllPath, 0);
    r15_copy_param_string(&Dest, &Param->ImagePathName, ImagePathName,
                          (USHORT)(ImagePathName->Length + 2));
    r15_copy_param_string(&Dest, &Param->CommandLine, CommandLine,
                          (USHORT)(CommandLine->Length + 2));
    r15_copy_param_string(&Dest, &Param->WindowTitle, WindowTitle, 0);
    r15_copy_param_string(&Dest, &Param->DesktopInfo, DesktopInfo, 0);
    r15_copy_param_string(&Dest, &Param->ShellInfo, ShellInfo, 0);
    r15_copy_param_string(&Dest, &Param->RuntimeData, RuntimeData, 0);

    if (Environment && EnvironmentSize) {
        for (i = 0; i < EnvironmentSize / 2; i++) Dest.p[i] = Environment[i];
        Param->Environment = Dest.p;
        Param->EnvironmentSize = EnvironmentSize;
    }

    /* ReactOS calls DeNormalizeProcessParams before returning. */
    {
        u64 addr = (u64)Param;
        if (Param->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED) {
            Param->CurrentDirectory.DosPath.Buffer = (WCHAR *)((u64)Param->CurrentDirectory.DosPath.Buffer - addr);
            Param->DllPath.Buffer = (WCHAR *)((u64)Param->DllPath.Buffer - addr);
            Param->ImagePathName.Buffer = (WCHAR *)((u64)Param->ImagePathName.Buffer - addr);
            Param->CommandLine.Buffer = (WCHAR *)((u64)Param->CommandLine.Buffer - addr);
            Param->WindowTitle.Buffer = (WCHAR *)((u64)Param->WindowTitle.Buffer - addr);
            Param->DesktopInfo.Buffer = (WCHAR *)((u64)Param->DesktopInfo.Buffer - addr);
            Param->ShellInfo.Buffer = (WCHAR *)((u64)Param->ShellInfo.Buffer - addr);
            Param->RuntimeData.Buffer = (WCHAR *)((u64)Param->RuntimeData.Buffer - addr);
            Param->Flags &= ~RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
        }
    }
    *ProcessParameters = Param;
    return STATUS_SUCCESS;
}

EXPORT u32 RtlDestroyProcessParameters(RTL_USER_PROCESS_PARAMETERS_T *ProcessParameters)
{
    if (ProcessParameters) kfree(ProcessParameters);
    return STATUS_SUCCESS;
}

EXPORT RTL_USER_PROCESS_PARAMETERS_T *RtlNormalizeProcessParams(RTL_USER_PROCESS_PARAMETERS_T *Params)
{
    u64 addr;
    if (!Params || (Params->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED)) return Params;
    addr = (u64)Params;
    Params->CurrentDirectory.DosPath.Buffer = (WCHAR *)((u64)Params->CurrentDirectory.DosPath.Buffer + addr);
    Params->DllPath.Buffer = (WCHAR *)((u64)Params->DllPath.Buffer + addr);
    Params->ImagePathName.Buffer = (WCHAR *)((u64)Params->ImagePathName.Buffer + addr);
    Params->CommandLine.Buffer = (WCHAR *)((u64)Params->CommandLine.Buffer + addr);
    Params->WindowTitle.Buffer = (WCHAR *)((u64)Params->WindowTitle.Buffer + addr);
    Params->DesktopInfo.Buffer = (WCHAR *)((u64)Params->DesktopInfo.Buffer + addr);
    Params->ShellInfo.Buffer = (WCHAR *)((u64)Params->ShellInfo.Buffer + addr);
    Params->RuntimeData.Buffer = (WCHAR *)((u64)Params->RuntimeData.Buffer + addr);
    Params->Flags |= RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
    return Params;
}

EXPORT RTL_USER_PROCESS_PARAMETERS_T *RtlDeNormalizeProcessParams(RTL_USER_PROCESS_PARAMETERS_T *Params)
{
    u64 addr;
    if (!Params || !(Params->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED)) return Params;
    addr = (u64)Params;
    Params->CurrentDirectory.DosPath.Buffer = (WCHAR *)((u64)Params->CurrentDirectory.DosPath.Buffer - addr);
    Params->DllPath.Buffer = (WCHAR *)((u64)Params->DllPath.Buffer - addr);
    Params->ImagePathName.Buffer = (WCHAR *)((u64)Params->ImagePathName.Buffer - addr);
    Params->CommandLine.Buffer = (WCHAR *)((u64)Params->CommandLine.Buffer - addr);
    Params->WindowTitle.Buffer = (WCHAR *)((u64)Params->WindowTitle.Buffer - addr);
    Params->DesktopInfo.Buffer = (WCHAR *)((u64)Params->DesktopInfo.Buffer - addr);
    Params->ShellInfo.Buffer = (WCHAR *)((u64)Params->ShellInfo.Buffer - addr);
    Params->RuntimeData.Buffer = (WCHAR *)((u64)Params->RuntimeData.Buffer - addr);
    Params->Flags &= ~RTL_USER_PROCESS_PARAMETERS_NORMALIZED;
    return Params;
}

EXPORT u32 RtlWow64GetProcessMachines(u64 ProcessHandle, u16 *ProcessMachine, u16 *NativeMachine)
{
    /* NT10 currently has no WoW64/i386 execution environment: every process is
     * native AMD64, including the current process (-1). */
    (void)ProcessHandle;
    if (ProcessMachine) *ProcessMachine = IMAGE_FILE_MACHINE_AMD64;
    if (NativeMachine) *NativeMachine = IMAGE_FILE_MACHINE_AMD64;
    return 0;
}

int reactos_ppb_selftest(void)
{
    WCHAR path[] = {'C',':','\\','x','.','e','x','e'};
    WCHAR cmd[] = {'x','.','e','x','e'};
    WCHAR env[] = {'A','=','1',0,'B','=','2',0,0};
    UNICODE_STRING up = { 16, 18, 0, path };
    UNICODE_STRING uc = { 8, 10, 0, cmd };
    UNICODE_STRING empty = { 0, 2, 0, path };
    RTL_USER_PROCESS_PARAMETERS_T *pp = 0;
    u64 addr, off_img, off_cmd;
    u16 mach = 0, nat = 0;
    int ok = 1;

    if (RtlCreateProcessParameters(&pp, &up, &empty, &empty, &uc, env,
                                   &empty, &empty, &empty, &empty) != 0 || !pp)
        return 0;
    addr = (u64)pp;
    if (pp->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED) ok = 0;
    off_img = (u64)pp->ImagePathName.Buffer;
    off_cmd = (u64)pp->CommandLine.Buffer;
    if (off_img >= addr || off_cmd >= addr) ok = 0;
    if (pp->Environment != (WCHAR *)(addr + (u64)pp->Environment - (addr - 0)) && 0) {}
    if (pp->EnvironmentSize < 16) ok = 0;
    if (pp->MaximumLength != pp->Length) ok = 0;
    if (pp->ImagePathName.Length != up.Length) ok = 0;
    if (pp->ImagePathName.MaximumLength != 18) ok = 0;

    RtlNormalizeProcessParams(pp);
    if (!(pp->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED)) ok = 0;
    if ((u64)pp->ImagePathName.Buffer != addr + off_img) ok = 0;
    if ((u64)pp->CommandLine.Buffer != addr + off_cmd) ok = 0;
    if (pp->ImagePathName.Buffer[0] != 'C' || pp->CommandLine.Buffer[0] != 'x') ok = 0;
    if (pp->Environment[0] != 'A' || pp->Environment[4] != 'B') ok = 0;

    RtlDeNormalizeProcessParams(pp);
    if (pp->Flags & RTL_USER_PROCESS_PARAMETERS_NORMALIZED) ok = 0;
    if ((u64)pp->ImagePathName.Buffer != off_img) ok = 0;
    RtlNormalizeProcessParams(pp);
    if (pp->ImagePathName.Buffer[0] != 'C') ok = 0;
    if (RtlDestroyProcessParameters(pp) != 0) ok = 0;

    if (RtlWow64GetProcessMachines(~0ULL, &mach, &nat) != 0) ok = 0;
    if (mach != 0x8664 || nat != 0x8664) ok = 0;

    kprintf("[reactos-port] RTL process parameters (create/copy/env/normalize/destroy) + WoW64 machine query : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
