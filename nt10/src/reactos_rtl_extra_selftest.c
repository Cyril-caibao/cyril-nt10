/* reactos_rtl_extra_selftest.c — M1 selftests for ReactOS RTL extra ports */
#include "nt10.h"
#include "compat_abi.h"

#define NULL ((void *)0)
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

typedef struct { USHORT Length; USHORT MaximumLength; ULONG _pad; WCHAR *Buffer; } T_US;
typedef struct { union { ULONG Flags; struct HND *NextFree; }; } T_HND;
typedef struct { ULONG MaximumNumberOfHandles; ULONG SizeOfHandleTableEntry; ULONG Reserved[2];
                 T_HND *FreeHandles; T_HND *CommittedHandles; T_HND *UnCommittedHandles; T_HND *MaxReservedHandles; } T_HT;
typedef struct { void *Vtbl; LONG RefCount; ULONG Unk1; void *Current; void *Start; void *End;
                 void (*FinalRelease)(void *); void *ProcessHandle; } T_MS;
typedef struct { void *Ptr; } T_CV;
typedef struct { u32 Data1; u16 Data2; u16 Data3; u8 Data4[8]; } T_GUID;

extern u8 RtlEqualUnicodeString(const T_US *a, const T_US *b, u8 ci);
extern void RtlFreeUnicodeString(T_US *s);
extern void RtlInitUnicodeString(T_US *s, const WCHAR *src);
extern void kmemset_local(void *d, int c, u64 n);

/* local byte helpers (avoid clang builtin lowering surprises) */
static void zset(void *d, int c, u64 n) { u8 *p = (u8 *)d; while (n--) *p++ = (u8)c; }
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static int wseq(const WCHAR *a, const WCHAR *b)
{
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}

extern u32 RtlDetermineDosPathNameType_U(const WCHAR *Path);
extern ULONG RtlIsDosDeviceName_U(const WCHAR *Path);
extern ULONG RtlGetCurrentDirectory_U(ULONG BufferLength, WCHAR *Buffer);
extern u32 RtlSetCurrentDirectory_U(const T_US *Path);
extern ULONG RtlGetFullPathName_U(const WCHAR *FileName, ULONG Size, WCHAR *Buffer, WCHAR **ShortName);
extern u8 RtlDosPathNameToNtPathName_U(const WCHAR *DosName, T_US *NtName, const WCHAR **PartName, void *RelativeName);
extern u8 RtlDoesFileExists_U(const WCHAR *FileName);
extern u32 RtlGetLengthWithoutTrailingPathSeperators(ULONG Flags, const T_US *PathString, ULONG *Length);
extern u32 RtlGetLengthWithoutLastFullDosOrNtPathElement(ULONG Flags, const T_US *Path, ULONG *LengthOut);
extern u8 RtlDoesNameContainWildCards(const T_US *Name);
extern u8 RtlIsNameInExpression(const T_US *Expression, const T_US *Name, u8 IgnoreCase, WCHAR *UpcaseTable);
extern u32 RtlFindCharInUnicodeString(ULONG Flags, const T_US *SearchString, const T_US *MatchString, USHORT *Position);
extern void RtlEraseUnicodeString(T_US *String);
extern u8 RtlEqualComputerName(const T_US *a, const T_US *b);
extern u8 RtlEqualDomainName(const T_US *a, const T_US *b);
extern ULONG RtlUniform(ULONG *Seed);
extern void *RtlEncodePointer(void *Pointer);
extern void *RtlDecodePointer(void *Pointer);
extern void *RtlEncodeSystemPointer(void *Pointer);
extern void *RtlDecodeSystemPointer(void *Pointer);
extern u32 RtlGetLastNtStatus(void);
extern ULONG RtlGetLastWin32Error(void);
extern void RtlSetLastWin32Error(ULONG LastError);
extern void RtlSetLastWin32ErrorAndNtStatusFromNtStatus(u32 Status);
extern u8 RtlIsTextUnicode(const void *Buffer, int Size, int *Flags);
extern void *RtlImageRvaToSection(void *NtHeader, void *BaseAddress, ULONG Rva);
extern void *RtlImageRvaToVa(void *NtHeader, void *BaseAddress, ULONG Rva, void **SectionHeader);
extern void *RtlAddressInSectionTable(void *NtHeader, void *BaseAddress, ULONG Rva);
extern u32 RtlFlsAlloc(void *cb, ULONG *FlsIndex);
extern u32 RtlFlsFree(ULONG FlsIndex);
extern u32 RtlFlsGetValue(ULONG FlsIndex, void **FlsData);
extern u32 RtlFlsSetValue(ULONG FlsIndex, void *FlsData);
extern void RtlInitializeHandleTable(ULONG TableSize, ULONG HandleSize, T_HT *HandleTable);
extern void RtlDestroyHandleTable(T_HT *HandleTable);
extern T_HND *RtlAllocateHandle(T_HT *HandleTable, ULONG *Index);
extern u8 RtlFreeHandle(T_HT *HandleTable, T_HND *Handle);
extern u8 RtlIsValidHandle(T_HT *HandleTable, T_HND *Handle);
extern u8 RtlIsValidIndexHandle(T_HT *HandleTable, ULONG Index, T_HND **Handle);
extern void RtlInitMemoryStream(T_MS *Stream);
extern u32 RtlAddRefMemoryStream(void *This);
extern u32 RtlReleaseMemoryStream(void *This);
extern u32 RtlReadMemoryStream(void *This, void *Buffer, u32 Length, u32 *BytesRead);
extern u32 RtlSeekMemoryStream(void *This, long long RelativeOffset, u32 Origin, void *ResultOffset);
extern u32 RtlQueryInterfaceMemoryStream(void *This, const T_GUID *IID, void **Out);
extern u32 RtlStatMemoryStream(void *This, void *Stats, u32 Flags);
extern void RtlInitializeConditionVariable(T_CV *cv);
extern u32 RtlSleepConditionVariableCS(T_CV *cv, void *cs, long long *timeout);

static int g_rtlx_fls_cb_count = 0;
static void rtlx_fls_cb(void *p) { (void)p; g_rtlx_fls_cb_count++; }

int reactos_rtl_extra_selftest(void)
{
    int ok = 1;
    WCHAR buf[600];
    WCHAR cur[600];
    T_US us, us2, nt, match;
    WCHAR tmpw[128];

    /* path types */
    if (RtlDetermineDosPathNameType_U(L"C:\\Windows") != 2) ok = 0;
    if (RtlDetermineDosPathNameType_U(L"\\\\server\\share") != 1) ok = 0;
    if (RtlDetermineDosPathNameType_U(L"\\\\?\\C:\\x") != 7) ok = 0;
    if (RtlDetermineDosPathNameType_U(L"foo\\bar") != 5) ok = 0;
    if (!RtlIsDosDeviceName_U(L"CON")) ok = 0;
    if (!RtlIsDosDeviceName_U(L"com1")) ok = 0;
    if (RtlIsDosDeviceName_U(L"C:\\Temp\\x.txt")) ok = 0;

    kprintf("[rtlx] st1 ok=%d\n", ok);
    /* current directory + full path */
    zset(cur, 0, sizeof(cur));
    RtlGetCurrentDirectory_U(sizeof(cur), cur);
    if (!wseq(cur, L"C:\\Python312\\") && !wseq(cur, L"C:\\")) {
        /* accept PEB-provided dir too, but must be drive-absolute and end with backslash */
        if (!(cur[0] && cur[1] == L':' && cur[2] == L'\\')) ok = 0;
    }
    zset(buf, 0, sizeof(buf));
    if (RtlGetFullPathName_U(L"C:\\Python312\\..\\Windows\\x.dll", sizeof(buf), buf, NULL) == 0) ok = 0;
    if (!wseq(buf, L"C:\\Windows\\x.dll")) ok = 0;
    zset(buf, 0, sizeof(buf));
    if (RtlGetFullPathName_U(L"test.txt", sizeof(buf), buf, NULL) == 0) ok = 0;
    if (!wseq(buf, L"C:\\Python312\\test.txt") && !(buf[0] && buf[1] == L':' && buf[2] == L'\\')) ok = 0;

    kprintf("[rtlx] st2 ok=%d\n", ok);
    /* DOS -> NT path */
    zset(&nt, 0, sizeof(nt));
    if (!RtlDosPathNameToNtPathName_U(L"C:\\Windows\\System32\\ntdll.dll", &nt, NULL, NULL)) ok = 0;
    if (!wseq(nt.Buffer, L"\\??\\C:\\Windows\\System32\\ntdll.dll")) ok = 0;
    if (nt.Length != slen("\\??\\C:\\Windows\\System32\\ntdll.dll") * 2) ok = 0;
    RtlFreeUnicodeString(&nt);

    kprintf("[rtlx] st3 ok=%d\n", ok);
    /* file exists */
    { u8 a = RtlDoesFileExists_U(L"C:\\Python312");
      u8 b = RtlDoesFileExists_U(L"C:\\no_such_file_xyz_123");
      kprintf("[rtlx] exists python312=%u nosuch=%u\n", (u32)a, (u32)b);
      if (!a) ok = 0;
      if (b) ok = 0; }

    kprintf("[rtlx] st4 ok=%d\n", ok);
    /* length helpers */
    {
        ULONG len = 0;
        const WCHAR *p = L"C:\\foo\\\\";
        T_US s;
        s.Buffer = (WCHAR *)p; s.Length = 8 * 2; s.MaximumLength = 18; s._pad = 0;
        if (RtlGetLengthWithoutTrailingPathSeperators(0, &s, &len) != 0 || len != 6) ok = 0;
        p = L"C:\\foo\\bar.txt";
        s.Buffer = (WCHAR *)p; s.Length = 14 * 2; s.MaximumLength = 30; s._pad = 0;
        len = 0;
        if (RtlGetLengthWithoutLastFullDosOrNtPathElement(0, &s, &len) != 0 || len < 6 || len > 8) ok = 0;
    }

    kprintf("[rtlx] st5 ok=%d\n", ok);
    /* wildcard matching */
    RtlInitUnicodeString(&us, L"*.txt");
    RtlInitUnicodeString(&us2, L"report.TXT");
    if (!RtlIsNameInExpression(&us, &us2, TRUE, NULL)) ok = 0;
    RtlInitUnicodeString(&us2, L"report.bin");
    if (RtlIsNameInExpression(&us, &us2, TRUE, NULL)) ok = 0;
    RtlInitUnicodeString(&us, L"a?c");
    RtlInitUnicodeString(&us2, L"abc");
    if (!RtlIsNameInExpression(&us, &us2, TRUE, NULL)) ok = 0;
    if (!RtlDoesNameContainWildCards(&us)) ok = 0;

    kprintf("[rtlx] st6 ok=%d\n", ok);
    /* find/erase string */
    RtlInitUnicodeString(&us, L"C:\\foo\\bar");
    RtlInitUnicodeString(&match, L"\\");
    {
        USHORT pos = 0;
        if (RtlFindCharInUnicodeString(0, &us, &match, &pos) != 0 || pos != 6) ok = 0;
        RtlInitUnicodeString(&match, L"Z");
        if (RtlFindCharInUnicodeString(0, &us, &match, &pos) == 0) ok = 0;
    }
    {
        WCHAR tmp[16];
        tmp[0] = L'A'; tmp[1] = L'B'; tmp[2] = 0;
        us.Buffer = tmp; us.Length = 4; us.MaximumLength = 16; us._pad = 0;
        RtlEraseUnicodeString(&us);
        if (us.Length != 0 || tmp[0] != 0) ok = 0;
    }
    RtlInitUnicodeString(&us, L"Server01");
    RtlInitUnicodeString(&us2, L"sErVeR01");
    if (!RtlEqualComputerName(&us, &us2)) ok = 0;
    if (!RtlEqualDomainName(&us, &us2)) ok = 0;

    kprintf("[rtlx] st7 ok=%d\n", ok);
    /* random / pointer encode / last error */
    {
        ULONG seed = 1;
        ULONG r = RtlUniform(&seed);
        if (r != seed || r >= 0x7fffffffu || r == 0) ok = 0;
        if (RtlUniform(&seed) == r) ok = 0;
    }
    if (RtlDecodePointer(RtlEncodePointer((void *)0x123456789abcULL)) != (void *)0x123456789abcULL) ok = 0;
    if (RtlDecodeSystemPointer(RtlEncodeSystemPointer((void *)0xdeadbeef12345678ULL)) != (void *)0xdeadbeef12345678ULL) ok = 0;
    RtlSetLastWin32Error(1234);
    if (RtlGetLastWin32Error() != 1234) ok = 0;
    RtlSetLastWin32ErrorAndNtStatusFromNtStatus(0xC0000022u);
    if (RtlGetLastNtStatus() != 0xC0000022u) ok = 0;

    kprintf("[rtlx] st8 ok=%d\n", ok);
    /* text unicode heuristic */
    {
        static const char sample[] = "H\0e\0l\0l\0o\0";
        int flags = 0;
        if (!RtlIsTextUnicode(sample, sizeof(sample) - 1, &flags)) ok = 0;
        if (RtlIsTextUnicode("hello", 5, &flags)) ok = 0;
    }

    kprintf("[rtlx] st9 ok=%d\n", ok);
    /* PE image RVA helpers with a synthetic PE header block */
    {
        u8 fake[0x700];
        u8 *ntp = fake + 0x100;
        u8 *sec;
        zset(fake, 0, sizeof(fake));
        *(volatile u16 *)(ntp + 6) = 1;      /* NumberOfSections */
        *(volatile u16 *)(ntp + 20) = 0xF0;  /* SizeOfOptionalHeader */
        sec = ntp + 24 + 0xF0;
        *(volatile u32 *)(sec + 12) = 0x1000; /* VirtualAddress */
        *(volatile u32 *)(sec + 16) = 0x200;  /* SizeOfRawData */
        *(volatile u32 *)(sec + 20) = 0x400;  /* PointerToRawData */
        if (RtlImageRvaToSection(ntp, (void *)0x140000000ULL, 0x1100) != sec) ok = 0;
        if (RtlImageRvaToVa(ntp, (void *)0x140000000ULL, 0x1100, NULL) != (void *)0x140000500ULL) ok = 0;
        if (RtlAddressInSectionTable(ntp, (void *)0x140000000ULL, 0x1100) != (void *)0x140000500ULL) ok = 0;
        if (RtlImageRvaToSection(ntp, (void *)0x140000000ULL, 0x9000) != NULL) ok = 0;
    }

    kprintf("[rtlx] st10 ok=%d\n", ok);
    /* FLS */
    {
        ULONG idx = 999;
        void *v = NULL;
        g_rtlx_fls_cb_count = 0;
        if (RtlFlsAlloc(rtlx_fls_cb, &idx) != 0) ok = 0;
        if (RtlFlsSetValue(idx, (void *)0x1234) != 0) ok = 0;
        if (RtlFlsGetValue(idx, &v) != 0 || v != (void *)0x1234) ok = 0;
        if (RtlFlsFree(idx) != 0) ok = 0;
        if (g_rtlx_fls_cb_count != 1) ok = 0;
        if (RtlFlsGetValue(idx, &v) == 0) ok = 0;
    }

    kprintf("[rtlx] st11 ok=%d\n", ok);
    /* handle table */
    {
        T_HT ht;
        ULONG i0 = 99, i1 = 99, i2 = 99;
        T_HND *h0, *h1, *h2, *hv = NULL;
        zset(&ht, 0, sizeof(ht));
        RtlInitializeHandleTable(8, sizeof(T_HND) < 16 ? 16 : sizeof(T_HND), &ht);
        h0 = RtlAllocateHandle(&ht, &i0);
        h1 = RtlAllocateHandle(&ht, &i1);
        if (!h0 || !h1 || i0 != 0 || i1 != 1) ok = 0;
        if (!RtlIsValidHandle(&ht, h0)) ok = 0;
        if (!RtlIsValidIndexHandle(&ht, i1, &hv) || hv != h1) ok = 0;
        if (!RtlFreeHandle(&ht, h1)) ok = 0;
        if (RtlIsValidHandle(&ht, h1)) ok = 0;
        h2 = RtlAllocateHandle(&ht, &i2);
        if (!h2 || i2 != 1) ok = 0;
        if (!RtlIsValidHandle(&ht, h2)) ok = 0;
        RtlDestroyHandleTable(&ht);
    }

    kprintf("[rtlx] st12 ok=%d\n", ok);
    /* memory stream */
    {
        static u8 msbuf[8] = { 'a','b','c','d','e',0,0,0 };
        T_MS ms;
        u8 out[8];
        u32 got = 0;
        u64 off = 0;
        u8 st[80];
        T_GUID iid_stream = { 0x0000000c,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46} };
        void *qi = NULL;
        zset(&ms, 0, sizeof(ms));
        zset(st, 0, sizeof(st));
        RtlInitMemoryStream(&ms);
        ms.RefCount = 1;
        ms.Start = msbuf; ms.Current = msbuf; ms.End = msbuf + 5;
        if (RtlReadMemoryStream(&ms, out, 3, &got) != 0 || got != 3) ok = 0;
        if (out[0] != 'a' || out[1] != 'b' || out[2] != 'c') ok = 0;
        if (RtlSeekMemoryStream(&ms, 2, 0, &off) != 0 || off != 2) ok = 0;
        if (RtlReadMemoryStream(&ms, out, 8, &got) != 0 || got != 3) ok = 0;
        if (out[0] != 'c' || out[2] != 'e') ok = 0;
        if (RtlStatMemoryStream(&ms, st, 0) != 0) ok = 0;
        if (*(u32 *)(st + 8) != 2 || *(u64 *)(st + 16) != 5) ok = 0;
        if (RtlQueryInterfaceMemoryStream(&ms, &iid_stream, &qi) != 0 || qi != &ms || ms.RefCount != 2) ok = 0;
        if (RtlAddRefMemoryStream(&ms) != 3) ok = 0;
        if (RtlReleaseMemoryStream(&ms) != 2) ok = 0;
        if (RtlSeekMemoryStream(&ms, 99, 0, NULL) == 0) ok = 0;
        if (RtlSeekMemoryStream(&ms, 1, 2, &off) != 0 || off != 4) ok = 0;
    }

    kprintf("[rtlx] st13 ok=%d\n", ok);
    /* condition variable markers */
    {
        T_CV cv;
        long long tmo = -1;
        RtlInitializeConditionVariable(&cv);
        if (cv.Ptr != NULL) ok = 0;
        if (RtlSleepConditionVariableCS(&cv, NULL, NULL) != 0) ok = 0;
        if (RtlSleepConditionVariableCS(&cv, NULL, &tmo) != 0x00000102u) ok = 0;
    }

    kprintf("[rtlx] st14 ok=%d\n", ok);
    (void)tmpw;
    kprintf("[reactos-port] RTL extras: path/name/image/uniform/memstream/handle/FLS/condvar : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
