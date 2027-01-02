/* reactos_inflib_adapter.c — NT10 kernel-side I/O bridge + selftest for the
 * unmodified ReactOS sdk/lib/inflib INF parser library (Batch 3 migration). */
#include "reactos_inflib_full/reactos_inflib_port.h"
#include "reactos_inflib_full/inflib.h"
#include "reactos_inflib_full/infros.h"

/* NT10 I/O manager kernel-side primitives (reactos_io.h).  Declared with
 * opaque first arguments here to avoid pulling the full I/O type surface into
 * the inflib port header. */
extern int nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp,
                              u64 opts, u64 attrs, u64 *out_handle, u64 *out_info);
extern void *nt10_io_file_from_handle(u64 handle);
extern int nt10_io_read(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_write(void *fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
extern int nt10_io_query_info(void *fo, u32 cls, void *buf, u32 len, u32 *done);
extern int nt10_io_close_handle(u64 handle);

#define INF_FILE_OPEN          1
#define INF_FILE_OVERWRITE_IF  5
#define INF_FILE_ATTRIBUTE_NORMAL 0x80

static void inflib_oa_to_lower_ascii(const UNICODE_STRING *us, char *out, u32 cap)
{
    u32 i, n = 0;
    if (cap == 0) return;
    if (us && us->Buffer) {
        u32 chars = (u32)(us->Length / sizeof(WCHAR));
        for (i = 0; i < chars && n + 1 < cap; i++) {
            WCHAR c = us->Buffer[i];
            out[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)(c & 0x7F);
        }
    }
    out[n] = 0;
}

NTSTATUS nt10_inflib_InitializeObjectAttributes_dummy(void);
void nt10_inflib_InitializeObjectAttributes(POBJECT_ATTRIBUTES oa, UNICODE_STRING *name,
                                            ULONG attrs, void *root, void *sd)
{
    if (!oa) return;
    oa->Length = sizeof(OBJECT_ATTRIBUTES);
    oa->RootDirectory = root;
    oa->ObjectName = name;
    oa->Attributes = attrs;
    oa->SecurityDescriptor = sd;
    oa->SecurityQualityOfService = NULL;
}

NTSTATUS nt10_inflib_NtOpenFile(PHANDLE FileHandle, ULONG DesiredAccess, POBJECT_ATTRIBUTES ObjectAttributes,
                                PIO_STATUS_BLOCK IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions)
{
    char low[260];
    u64 h = 0, info = 0;
    NTSTATUS st;
    u64 disp;
    if (!FileHandle) return STATUS_INVALID_PARAMETER;
    *FileHandle = NULL;
    if (!ObjectAttributes || !ObjectAttributes->ObjectName) return STATUS_INVALID_PARAMETER;
    inflib_oa_to_lower_ascii(ObjectAttributes->ObjectName, low, sizeof(low));
    if (!low[0]) return STATUS_INVALID_PARAMETER;
    disp = (DesiredAccess & GENERIC_WRITE) ? INF_FILE_OVERWRITE_IF : INF_FILE_OPEN;
    st = (NTSTATUS)nt10_io_sys_create(low, (u64)DesiredAccess, (u64)ShareAccess, disp,
                                       (u64)OpenOptions, INF_FILE_ATTRIBUTE_NORMAL, &h, &info);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? info : 0;
    }
    if (NT_SUCCESS(st)) *FileHandle = (HANDLE)(ULONG_PTR)h;
    return st;
}

NTSTATUS nt10_inflib_NtQueryInformationFile(HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock,
                                            PVOID FileInformation, ULONG Length, ULONG FileInformationClass)
{
    void *fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    u32 done = 0;
    NTSTATUS st;
    if (!fo) return STATUS_INVALID_HANDLE;
    st = (NTSTATUS)nt10_io_query_info(fo, FileInformationClass, FileInformation, Length, &done);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = done;
    }
    return st;
}

NTSTATUS nt10_inflib_NtReadFile(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
                                PLARGE_INTEGER ByteOffset, PVOID Key)
{
    void *fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    i64 off = 0; i64 *offp = NULL;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
    if (!fo) return STATUS_INVALID_HANDLE;
    if (ByteOffset) { off = ByteOffset->QuadPart; offp = &off; }
    st = (NTSTATUS)nt10_io_read(fo, offp, Buffer, Length, &done);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? done : 0;
    }
    return st;
}

NTSTATUS nt10_inflib_NtWriteFile(HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
                                 PIO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
                                 PLARGE_INTEGER ByteOffset, PVOID Key)
{
    void *fo = nt10_io_file_from_handle((u64)(ULONG_PTR)FileHandle);
    i64 off = 0; i64 *offp = NULL;
    u32 done = 0;
    NTSTATUS st;
    (void)Event; (void)ApcRoutine; (void)ApcContext; (void)Key;
    if (!fo) return STATUS_INVALID_HANDLE;
    if (ByteOffset) { off = ByteOffset->QuadPart; offp = &off; }
    st = (NTSTATUS)nt10_io_write(fo, offp, Buffer, Length, &done);
    if (IoStatusBlock) {
        IoStatusBlock->Status = st;
        IoStatusBlock->Information = NT_SUCCESS(st) ? done : 0;
    }
    return st;
}

NTSTATUS nt10_inflib_NtClose(HANDLE Handle)
{
    return (NTSTATUS)nt10_io_close_handle((u64)(ULONG_PTR)Handle);
}

/* Upstream ReactOS infrosput.c exports these two helpers under the
 * InfHost* names while infros.h declares InfAddLine/InfAddField; bridge the
 * declarations so kernel callers link without editing the copied source. */
extern BOOLEAN InfHostAddLine(PINFCONTEXT Context, PCWSTR Key);
extern BOOLEAN InfHostAddField(PINFCONTEXT Context, PCWSTR Data);
BOOLEAN InfAddLine(PINFCONTEXT Context, PCWSTR Key) { return InfHostAddLine(Context, Key); }
BOOLEAN InfAddField(PINFCONTEXT Context, PCWSTR Data) { return InfHostAddField(Context, Data); }

/* ---------------- selftest ---------------- */
static int inflib_fail(const char *what, int line)
{
    kprintf("[inflib-full] FAIL %s at line %d\n", what, line);
    return 1;
}
#define INF_CHK(cond, what) do { if (!(cond)) return inflib_fail(what, __LINE__); } while (0)

int reactos_inflib_full_selftest(void)
{
    static const char inf_text[] =
        "[Version]\r\n"
        "Signature=\"NT10INF\"\r\n"
        "MajorVersion=10\r\n"
        "\r\n"
        "[NT10.DriverInstall]\r\n"
        "CopyFiles=Files.Driver\r\n"
        "AddReg=Reg.Driver\r\n"
        "\r\n"
        "[Files.Driver]\r\n"
        "nt10probe.sys\r\n"
        "\r\n"
        "[Reg.Driver]\r\n"
        "HKR,,DriverVersion,0x00000000,\"1.2.3\"\r\n"
        "\r\n"
        "[Strings]\r\n"
        "Provider=\"NT10\"\r\n";
    HINF h = NULL, h2 = NULL;
    PINFCONTEXT ctx = NULL;
    ULONG errline = 0, req = 0;
    WCHAR sbuf[128];
    INT iv = 0;
    LONG lc = 0;
    NTSTATUS st;
    UNICODE_STRING path, comment;
    static const WCHAR w_path[] = { '\\','?','?','\\','c',':','\\','t','e','m','p','\\','i','n','f','l','i','b','_','f','u','l','l','.','i','n','f', 0 };
    static const WCHAR w_comment[] = { 'n','t','1','0',' ','i','n','f','l','i','b',' ','t','e','s','t', 0 };
    static const WCHAR w_sig[] = { 'S','i','g','n','a','t','u','r','e', 0 };
    static const WCHAR w_maj[] = { 'M','a','j','o','r','V','e','r','s','i','o','n', 0 };
    static const WCHAR w_ver[] = { 'V','e','r','s','i','o','n', 0 };
    static const WCHAR w_drv[] = { 'N','T','1','0','.','D','r','i','v','e','r','I','n','s','t','a','l','l', 0 };
    static const WCHAR w_copy[] = { 'C','o','p','y','F','i','l','e','s', 0 };
    static const WCHAR w_nt10inf[] = { 'N','T','1','0','I','N','F', 0 };
    static const WCHAR w_filesval[] = { 'F','i','l','e','s','.','D','r','i','v','e','r', 0 };
    static const WCHAR w_newsec[] = { 'N','T','1','0','N','e','w', 0 };
    static const WCHAR w_key[] = { 'K','e','y', 0 };
    static const WCHAR w_value[] = { 'V','a','l','u','e', 0 };
    WCHAR reqdata[260];
    ULONG reqdata_len = 0;

    /* 1. In-memory buffered open + section/key/field queries */
    st = InfOpenBufferedFile(&h, (PVOID)inf_text, sizeof(inf_text) - 1, 0x0409, &errline);
    INF_CHK(INF_SUCCESS(st) && h != NULL, "InfOpenBufferedFile");
    INF_CHK(InfFindFirstLine(h, w_ver, w_sig, &ctx), "FindFirstLine Signature");
    memset(sbuf, 0, sizeof(sbuf)); req = sizeof(sbuf);
    INF_CHK(InfGetStringField(ctx, 1, sbuf, sizeof(sbuf), &req), "GetStringField Signature");
    INF_CHK(sbuf[0] == 'N' && sbuf[1] == 'T' && sbuf[2] == '1' && sbuf[3] == '0' &&
            sbuf[4] == 'I' && sbuf[5] == 'N' && sbuf[6] == 'F' && sbuf[7] == 0, "Signature value");
    INF_CHK(InfFindFirstLine(h, w_ver, w_maj, &ctx), "FindFirstLine MajorVersion");
    iv = 0;
    INF_CHK(InfGetIntField(ctx, 1, &iv) && iv == 10, "GetIntField MajorVersion");
    lc = InfGetLineCount(h, w_ver);
    INF_CHK(lc >= 2, "GetLineCount Version");
    INF_CHK(InfFindFirstLine(h, w_drv, w_copy, &ctx), "FindFirstLine CopyFiles");
    memset(sbuf, 0, sizeof(sbuf)); req = sizeof(sbuf);
    INF_CHK(InfGetStringField(ctx, 1, sbuf, sizeof(sbuf), &req), "GetStringField CopyFiles");
    INF_CHK(sbuf[0] == 'F' && sbuf[1] == 'i' && sbuf[2] == 'l' && sbuf[3] == 'e' &&
            sbuf[4] == 's' && sbuf[5] == '.' && sbuf[11] == 'r' && sbuf[12] == 0, "CopyFiles value");

    /* 2. Add a section/line/field, then serialize back via InfWriteFile */
    ctx = NULL;
    INF_CHK(InfFindOrAddSection(h, w_newsec, &ctx), "FindOrAddSection");
    INF_CHK(InfAddLine(ctx, w_key), "AddLine");
    INF_CHK(InfAddField(ctx, w_value), "AddField");
    INF_CHK(InfFindFirstLine(h, w_newsec, w_key, &ctx), "Find added line");
    memset(sbuf, 0, sizeof(sbuf)); req = sizeof(sbuf);
    INF_CHK(InfGetStringField(ctx, 1, sbuf, sizeof(sbuf), &req), "Get added field");
    INF_CHK(sbuf[0] == 'V' && sbuf[1] == 'a' && sbuf[2] == 'l' && sbuf[3] == 'u' && sbuf[4] == 'e' && sbuf[5] == 0,
            "added field value");

    path.Length = (USHORT)((sizeof(w_path) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    path.MaximumLength = (USHORT)sizeof(w_path);
    path._pad = 0; path.Buffer = (WCHAR *)w_path;
    comment.Length = (USHORT)((sizeof(w_comment) / sizeof(WCHAR) - 1) * sizeof(WCHAR));
    comment.MaximumLength = (USHORT)sizeof(w_comment);
    comment._pad = 0; comment.Buffer = (WCHAR *)w_comment;
    st = InfWriteFile(h, &path, &comment);
    INF_CHK(INF_SUCCESS(st), "InfWriteFile");
    InfCloseFile(h);
    h = NULL;

    /* 3. Reopen through the kernel file-I/O bridge (NtOpenFile/NtQuery/NtRead) */
    errline = 0;
    st = InfOpenFile(&h2, &path, 0x0409, &errline);
    INF_CHK(INF_SUCCESS(st) && h2 != NULL, "InfOpenFile reopen");
    ctx = NULL;
    INF_CHK(InfFindFirstLine(h2, w_newsec, w_key, &ctx), "Find reopened added line");
    memset(sbuf, 0, sizeof(sbuf)); req = sizeof(sbuf);
    INF_CHK(InfGetStringField(ctx, 1, sbuf, sizeof(sbuf), &req), "Get reopened field");
    INF_CHK(sbuf[0] == 'V' && sbuf[1] == 'a' && sbuf[2] == 'l' && sbuf[3] == 'u' && sbuf[4] == 'e' && sbuf[5] == 0,
            "reopened field value");
    ctx = NULL;
    INF_CHK(InfFindFirstLine(h2, w_ver, w_sig, &ctx), "Find reopened Signature");
    memset(sbuf, 0, sizeof(sbuf)); req = sizeof(sbuf);
    INF_CHK(InfGetStringField(ctx, 1, sbuf, sizeof(sbuf), &req), "Get reopened Signature");
    /* round-trip: header comment + original text survived */
    INF_CHK(sbuf[0] == 'N' && sbuf[1] == 'T' && sbuf[2] == '1' && sbuf[3] == '0' &&
            sbuf[4] == 'I' && sbuf[5] == 'N' && sbuf[6] == 'F', "reopened signature value");
    (void)reqdata; (void)reqdata_len;
    InfCloseFile(h2);

    kprintf("[inflib-full] PASS full ReactOS sdk/lib/inflib: buffered parse/find/get, add section/line/field, InfWriteFile, InfOpenFile round-trip\n");
    return 0;
}
