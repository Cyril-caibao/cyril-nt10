/* reactos_cmlib_adapter.c — NT10 allocation hooks + selftest for the full
 * ReactOS sdk/lib/cmlib port (src/reactos_cmlib_full/, copied verbatim from
 * reactos/reactos sdk/lib/cmlib; only include paths are supplied by
 * reactos_cmlib_port.h and <pshpack1.h>/<poppack.h> became equivalent
 * #pragma pack directives in the copied cmdata.h/hivedata.h).
 */
#include "reactos_cmlib_full/reactos_cmlib_port.h"
#include "reactos_cmlib_full/cmlib.h"

/* ReactOS's kernel exports this global; cmlib's CmCheckRegistry compares
 * against it to skip deep checks on the volatile root hive.  In NT10's
 * standalone library binding no hive is the volatile master hive. */
PCMHIVE CmiVolatileHive = NULL;

/* ReactOS ntoskrnl/config/cmdata.c globals referenced by cmlib self-heal. */
ULONG CmpBootType = 0;
BOOLEAN CmpSelfHeal = TRUE;

/* Forward declarations from cmlib that are referenced only in code paths
 * compiled out or optional in the kernel build. */
void CmpLazyFlush(void);
/* cmlib calls CmpLazyFlush when cells are dirtied; NT10 keeps the in-memory
 * hive live and has no deferred lazy-writer thread yet, so this hook is a
 * no-op (the dirty vector + HvSyncHive path remains fully functional). */
void CmpLazyFlush(void) { }

/* Memory-backed primary hive file callbacks for HvWriteHive/HvSyncHive tests. */
typedef struct _CMLIB_MEMFILE {
    u8 *buf;
    u64 cap;
    u64 size;
} CMLIB_MEMFILE;

static CMLIB_MEMFILE g_cmlib_mf;

static BOOLEAN cmlib_mem_set_size(PHHIVE Hive, ULONG FileType, ULONG FileSize, ULONG OldFileSize)
{
    (void)Hive; (void)FileType; (void)OldFileSize;
    if ((u64)FileSize > g_cmlib_mf.cap) return FALSE;
    if ((u64)FileSize > g_cmlib_mf.size) g_cmlib_mf.size = (u64)FileSize;
    return TRUE;
}

static BOOLEAN cmlib_mem_write(PHHIVE Hive, ULONG FileType, PULONG FileOffset,
                               PVOID Buffer, SIZE_T BufferLength)
{
    u64 off;
    (void)Hive; (void)FileType;
    if (!FileOffset || !Buffer) return FALSE;
    off = (u64)(*FileOffset);
    if (off + (u64)BufferLength > g_cmlib_mf.cap) return FALSE;
    RtlCopyMemory(g_cmlib_mf.buf + off, Buffer, (u64)BufferLength);
    if (off + (u64)BufferLength > g_cmlib_mf.size)
        g_cmlib_mf.size = off + (u64)BufferLength;
    return TRUE;
}

static BOOLEAN cmlib_mem_flush(PHHIVE Hive, ULONG FileType, PLARGE_INTEGER FileOffset, ULONG Length)
{
    (void)Hive; (void)FileType; (void)FileOffset; (void)Length;
    return TRUE;
}

PVOID CmpAllocate(SIZE_T Size, BOOLEAN Paged, ULONG Tag)
{
    void *p;
    (void)Paged;
    (void)Tag;
    if (Size == 0) Size = 1;
    p = kmalloc((u64)Size);
    if (p) memset(p, 0, (u64)Size);
    return p;
}

VOID CmpFree(PVOID Ptr, ULONG Quota)
{
    (void)Quota;
    if (Ptr) kfree(Ptr);
}

static int cmlib_full_check(int cond, const char *what, int *fail)
{
    if (!cond) {
        (*fail)++;
        kprintf("[cmlib-full] FAIL %s\n", what);
    }
    return cond;
}

int reactos_cmlib_full_selftest(void)
{
    int fail = 0;
    PHHIVE Hive;
    NTSTATUS st;
    WCHAR rootName[] = { 'N', 'T', '1', '0', 'R', 'o', 'o', 't', 0 };
    WCHAR childName[] = { 'S', 'o', 'f', 't', 'w', 'a', 'r', 'e', 0 };
    WCHAR valName[] = { 'T', 'e', 's', 't', 'V', 'a', 'l', 0 };
    WCHAR data[] = { 'H', 'e', 'l', 'l', 'o', 0 };
    UNICODE_STRING usChild, usVal;
    HCELL_INDEX rootCell, childCell, valCell, dataCell, foundVal;
    PCM_KEY_NODE rootNode, childNode;
    PCM_KEY_VALUE vk;
    ULONG childSize, valSize, dataLen, gotLen;
    PVOID gotBuf;
    BOOLEAN gotAllocated;
    HCELL_INDEX cellToRelease;
    CM_CHECK_REGISTRY_STATUS checkStatus;

    Hive = (PHHIVE)kmalloc(sizeof(HHIVE));
    if (!Hive) {
        kprintf("[cmlib-full] FAIL alloc HHIVE\n");
        return 1;
    }
    memset(Hive, 0, sizeof(HHIVE));

    g_cmlib_mf.cap = 1u << 20;
    g_cmlib_mf.size = 0;
    g_cmlib_mf.buf = (u8 *)kmalloc(g_cmlib_mf.cap);
    if (!g_cmlib_mf.buf) {
        kprintf("[cmlib-full] FAIL alloc memfile\n");
        kfree(Hive);
        return 1;
    }
    memset(g_cmlib_mf.buf, 0, g_cmlib_mf.cap);
    st = HvInitialize(Hive, HINIT_CREATE, 0, HFILE_TYPE_PRIMARY, NULL,
                      CmpAllocate, CmpFree, cmlib_mem_set_size, cmlib_mem_write,
                      NULL, cmlib_mem_flush, 0, NULL);
    if (!cmlib_full_check(NT_SUCCESS(st), "HvInitialize(HINIT_CREATE)", &fail)) {
        kfree(Hive);
        return fail;
    }

    if (!cmlib_full_check(CmCreateRootNode(Hive, rootName), "CmCreateRootNode", &fail)) {
        HvFree(Hive);
        kfree(Hive);
        return fail;
    }
    rootCell = Hive->BaseBlock->RootCell;
    cmlib_full_check(rootCell != HCELL_NIL, "root cell != HCELL_NIL", &fail);

    rootNode = (PCM_KEY_NODE)HvGetCell(Hive, rootCell);
    if (!cmlib_full_check(rootNode != NULL, "HvGetCell(root)", &fail)) {
        HvFree(Hive);
        kfree(Hive);
        return fail;
    }
    cmlib_full_check(rootNode->Signature == CM_KEY_NODE_SIGNATURE, "root signature nk", &fail);
    HvReleaseCell(Hive, rootCell);

    /* Add child key "Software" under root using cmlib's real index routines. */
    RtlInitUnicodeString(&usChild, childName);
    childSize = FIELD_OFFSET(CM_KEY_NODE, Name) + CmpNameSize(Hive, &usChild);
    childCell = HvAllocateCell(Hive, childSize, Stable, HCELL_NIL);
    if (!cmlib_full_check(childCell != HCELL_NIL, "HvAllocateCell(child)", &fail)) {
        HvFree(Hive);
        kfree(Hive);
        return fail;
    }
    childNode = (PCM_KEY_NODE)HvGetCell(Hive, childCell);
    memset(childNode, 0, childSize);
    childNode->Signature = CM_KEY_NODE_SIGNATURE;
    childNode->Flags = 0;
    childNode->LastWriteTime.QuadPart = 0;
    childNode->Parent = rootCell;
    childNode->SubKeyCounts[Stable] = 0;
    childNode->SubKeyCounts[Volatile] = 0;
    childNode->SubKeyLists[Stable] = HCELL_NIL;
    childNode->SubKeyLists[Volatile] = HCELL_NIL;
    childNode->ValueList.Count = 0;
    childNode->ValueList.List = HCELL_NIL;
    childNode->Security = HCELL_NIL;
    childNode->Class = HCELL_NIL;
    childNode->NameLength = CmpCopyName(Hive, childNode->Name, &usChild);
    if (childNode->NameLength < usChild.Length) childNode->Flags |= KEY_COMP_NAME;
    HvReleaseCell(Hive, childCell);

    cmlib_full_check(CmpAddSubKey(Hive, rootCell, childCell) != FALSE, "CmpAddSubKey(Software)", &fail);

    rootNode = (PCM_KEY_NODE)HvGetCell(Hive, rootCell);
    cmlib_full_check(CmpFindSubKeyByName(Hive, rootNode, &usChild) == childCell,
                     "CmpFindSubKeyByName(Software)", &fail);
    HvReleaseCell(Hive, rootCell);

    /* Add value "TestVal" = REG_SZ "Hello" to the child key. */
    RtlInitUnicodeString(&usVal, valName);
    valSize = FIELD_OFFSET(CM_KEY_VALUE, Name) + CmpNameSize(Hive, &usVal);
    valCell = HvAllocateCell(Hive, valSize, Stable, HCELL_NIL);
    if (!cmlib_full_check(valCell != HCELL_NIL, "HvAllocateCell(value)", &fail)) {
        HvFree(Hive);
        kfree(Hive);
        return fail;
    }
    vk = (PCM_KEY_VALUE)HvGetCell(Hive, valCell);
    memset(vk, 0, valSize);
    vk->Signature = CM_KEY_VALUE_SIGNATURE;
    vk->NameLength = CmpCopyName(Hive, vk->Name, &usVal);
    if (vk->NameLength < usVal.Length) vk->Flags |= VALUE_COMP_NAME;
    vk->DataLength = 0;
    vk->Data = HCELL_NIL;
    vk->Type = 1; /* REG_SZ */
    HvReleaseCell(Hive, valCell);

    dataLen = sizeof(data);
    dataCell = HCELL_NIL;
    st = CmpSetValueDataNew(Hive, data, dataLen, Stable, valCell, &dataCell);
    if (!cmlib_full_check(NT_SUCCESS(st) && dataCell != HCELL_NIL,
                          "CmpSetValueDataNew(Hello)", &fail)) {
        HvFree(Hive);
        kfree(Hive);
        return fail;
    }
    vk = (PCM_KEY_VALUE)HvGetCell(Hive, valCell);
    vk->DataLength = dataLen;
    vk->Data = dataCell;
    HvReleaseCell(Hive, valCell);

    childNode = (PCM_KEY_NODE)HvGetCell(Hive, childCell);
    st = CmpAddValueToList(Hive, valCell, 0, Stable, &childNode->ValueList);
    cmlib_full_check(NT_SUCCESS(st) && childNode->ValueList.Count == 1,
                     "CmpAddValueToList(TestVal)", &fail);
    HvReleaseCell(Hive, childCell);

    /* Read the value back through cmlib's lookup + data-extraction path. */
    childNode = (PCM_KEY_NODE)HvGetCell(Hive, childCell);
    foundVal = CmpFindValueByName(Hive, childNode, &usVal);
    if (foundVal != valCell) {
        PCM_KEY_VALUE dbgVk = (PCM_KEY_VALUE)HvGetCell(Hive, valCell);
        PCELL_DATA dbgList = (PCELL_DATA)HvGetCell(Hive, childNode->ValueList.List);
        kprintf("[cmlib-full] dbg found=0x%x val=0x%x count=%u list=0x%x first=0x%x flags=0x%x namelen=%u cmp=%d\n",
                (u64)foundVal, (u64)valCell, (u64)childNode->ValueList.Count,
                (u64)childNode->ValueList.List, (u64)dbgList->u.KeyList[0],
                (u64)dbgVk->Flags, (u64)dbgVk->NameLength,
                (u64)CmpCompareCompressedName(&usVal, dbgVk->Name, dbgVk->NameLength));
        HvReleaseCell(Hive, valCell);
        HvReleaseCell(Hive, childNode->ValueList.List);
    }
    cmlib_full_check(foundVal == valCell, "CmpFindValueByName(TestVal)", &fail);
    vk = (PCM_KEY_VALUE)HvGetCell(Hive, foundVal);
    gotBuf = NULL;
    gotLen = 0;
    gotAllocated = FALSE;
    cellToRelease = HCELL_NIL;
    cmlib_full_check(CmpGetValueData(Hive, vk, &gotLen, &gotBuf, &gotAllocated, &cellToRelease) != FALSE,
                     "CmpGetValueData(TestVal)", &fail);
    cmlib_full_check(gotLen == dataLen && gotBuf != NULL &&
                     memcmp(gotBuf, data, dataLen) == 0,
                     "TestVal roundtrip bytes", &fail);
    if (cellToRelease != HCELL_NIL) HvReleaseCell(Hive, cellToRelease);
    HvReleaseCell(Hive, foundVal);
    HvReleaseCell(Hive, childCell);

    /* Deep cmlib consistency check over the constructed hive. */
    checkStatus = CmCheckRegistry((PCMHIVE)Hive, CM_CHECK_REGISTRY_VALIDATE_HIVE);
    if (!cmlib_full_check(checkStatus == CM_CHECK_REGISTRY_GOOD,
                          "CmCheckRegistry(VALIDATE_HIVE)", &fail)) {
        kprintf("[cmlib-full] CmCheckRegistry status=%u\n", (u64)checkStatus);
    }

    /* Direct bin/hive validation entry too. */
    checkStatus = HvValidateHive(Hive);
    cmlib_full_check(checkStatus == CM_CHECK_REGISTRY_GOOD,
                     "HvValidateHive", &fail);

    /* Serialize the whole hive through HvWriteHive (regf base block + hbins)
     * using the memory-backed file callbacks, then reload it through
     * HvInitialize(HINIT_MEMORY) and re-run lookups on the reloaded hive. */
    if (cmlib_full_check(HvWriteHive(Hive) != FALSE, "HvWriteHive(memory)", &fail)) {
        u32 *hdr = (u32 *)g_cmlib_mf.buf;
        PHHIVE Hive2;
        PCM_KEY_NODE r2;

        cmlib_full_check(g_cmlib_mf.size >= 4096, "written hive size >= 4096", &fail);
        cmlib_full_check(hdr[0] == 0x66676572u, "written hive signature regf", &fail);

        Hive2 = (PHHIVE)kmalloc(sizeof(HHIVE));
        if (cmlib_full_check(Hive2 != NULL, "alloc reload HHIVE", &fail)) {
            memset(Hive2, 0, sizeof(HHIVE));
            st = HvInitialize(Hive2, HINIT_MEMORY, 0, HFILE_TYPE_PRIMARY,
                              g_cmlib_mf.buf, CmpAllocate, CmpFree,
                              NULL, NULL, NULL, NULL, 0, NULL);
            if (cmlib_full_check(NT_SUCCESS(st), "HvInitialize(HINIT_MEMORY)", &fail)) {
                cmlib_full_check(HvValidateHive(Hive2) == CM_CHECK_REGISTRY_GOOD,
                                 "reloaded HvValidateHive", &fail);
                r2 = (PCM_KEY_NODE)HvGetCell(Hive2, Hive2->BaseBlock->RootCell);
                if (cmlib_full_check(r2 != NULL, "reloaded root cell", &fail)) {
                    HCELL_INDEX c2 = CmpFindSubKeyByName(Hive2, r2, &usChild);
                    cmlib_full_check(c2 != HCELL_NIL, "reloaded find Software", &fail);
                    if (c2 != HCELL_NIL) {
                        PCM_KEY_NODE n2 = (PCM_KEY_NODE)HvGetCell(Hive2, c2);
                        HCELL_INDEX v2 = n2 ? CmpFindValueByName(Hive2, n2, &usVal) : HCELL_NIL;
                        cmlib_full_check(v2 != HCELL_NIL, "reloaded find TestVal", &fail);
                        if (v2 != HCELL_NIL) {
                            PCM_KEY_VALUE vk2 = (PCM_KEY_VALUE)HvGetCell(Hive2, v2);
                            PVOID b2 = NULL; ULONG l2 = 0; BOOLEAN a2 = FALSE; HCELL_INDEX rel2 = HCELL_NIL;
                            if (cmlib_full_check(vk2 != NULL &&
                                                 CmpGetValueData(Hive2, vk2, &l2, &b2, &a2, &rel2) != FALSE,
                                                 "reloaded CmpGetValueData", &fail)) {
                                cmlib_full_check(l2 == dataLen && b2 != NULL &&
                                                 memcmp(b2, data, dataLen) == 0,
                                                 "reloaded TestVal bytes", &fail);
                                if (rel2 != HCELL_NIL) HvReleaseCell(Hive2, rel2);
                            }
                            if (vk2) HvReleaseCell(Hive2, v2);
                        }
                        if (n2) HvReleaseCell(Hive2, c2);
                    }
                    HvReleaseCell(Hive2, Hive2->BaseBlock->RootCell);
                }
            }
            HvFree(Hive2);
            kfree(Hive2);
        }
    }

    kfree(g_cmlib_mf.buf);
    g_cmlib_mf.buf = NULL;
    g_cmlib_mf.cap = 0;
    g_cmlib_mf.size = 0;
    HvFree(Hive);
    kfree(Hive);

    if (fail == 0)
        kprintf("[cmlib-full] PASS full ReactOS sdk/lib/cmlib: init/root/addsubkey/find/value/check\n");
    else
        kprintf("[cmlib-full] FAILURES=%d\n", (u64)fail);
    return fail;
}
