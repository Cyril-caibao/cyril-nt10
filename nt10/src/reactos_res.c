/* reactos_res.c — PE resource directory access and RtlFindMessage.
 *
 * Ported/adapted from ReactOS sdk/lib/rtl/res.c (LGPL-2.1, Wine/ReactOS
 * resource lookup) and sdk/lib/rtl/message.c (GPL-2.0, Eric Kohl).
 * NT10 freestanding kernel version: no SEH probe wrapper, direct mapped-image
 * range access, same ID/name/language matching and enumeration semantics.
 */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER       0xC000000Du
#endif
#define STATUS_RESOURCE_DATA_NOT_FOUND 0xC0000089u
#define STATUS_RESOURCE_TYPE_NOT_FOUND 0xC000008Au
#define STATUS_RESOURCE_NAME_NOT_FOUND 0xC000008Bu
#define STATUS_INVALID_IMAGE_FORMAT    0xC000007Bu
#define STATUS_MESSAGE_NOT_FOUND       0xC0000109u
#define STATUS_INFO_LENGTH_MISMATCH    0xC0000004u

#define RESOURCE_TYPE_LEVEL 0u
#define RESOURCE_NAME_LEVEL 1u
#define RESOURCE_LANGUAGE_LEVEL 2u
#define RESOURCE_DATA_LEVEL 3u

typedef struct _IMAGE_RESOURCE_DIRECTORY {
    u32 Characteristics;
    u32 TimeDateStamp;
    u16 MajorVersion;
    u16 MinorVersion;
    u16 NumberOfNamedEntries;
    u16 NumberOfIdEntries;
} IMAGE_RESOURCE_DIRECTORY;

typedef struct _IMAGE_RESOURCE_DIRECTORY_ENTRY {
    u32 Name;
    u32 OffsetToData;
} IMAGE_RESOURCE_DIRECTORY_ENTRY;

typedef struct _IMAGE_RESOURCE_DIR_STRING_U {
    u16 Length;
    u16 NameString[1];
} IMAGE_RESOURCE_DIR_STRING_U;

typedef struct _IMAGE_RESOURCE_DATA_ENTRY {
    u32 OffsetToData;
    u32 Size;
    u32 CodePage;
    u32 Reserved;
} IMAGE_RESOURCE_DATA_ENTRY;

typedef struct _LDR_RESOURCE_INFO {
    u64 Type;
    u64 Name;
    u64 Language;
} LDR_RESOURCE_INFO;

typedef struct _LDR_ENUM_RESOURCE_INFO {
    u64 Type;
    u64 Name;
    u64 Language;
    void *Data;
    u32 Size;
    u32 Reserved;
} LDR_ENUM_RESOURCE_INFO;

typedef struct _MESSAGE_RESOURCE_BLOCK {
    u32 LowId;
    u32 HighId;
    u32 OffsetToEntries;
} MESSAGE_RESOURCE_BLOCK;

typedef struct _MESSAGE_RESOURCE_DATA {
    u32 NumberOfBlocks;
    MESSAGE_RESOURCE_BLOCK Blocks[1];
} MESSAGE_RESOURCE_DATA;

typedef struct _MESSAGE_RESOURCE_ENTRY {
    u16 Length;
    u16 Flags;
    u8 Text[1];
} MESSAGE_RESOURCE_ENTRY;

static u32 res_name_is_string(const IMAGE_RESOURCE_DIRECTORY_ENTRY *e) { return e->Name >> 31; }
static u32 res_name_offset(const IMAGE_RESOURCE_DIRECTORY_ENTRY *e) { return e->Name & 0x7FFFFFFFu; }
static u32 res_data_is_dir(const IMAGE_RESOURCE_DIRECTORY_ENTRY *e) { return e->OffsetToData >> 31; }
static u32 res_data_offset(const IMAGE_RESOURCE_DIRECTORY_ENTRY *e) { return e->OffsetToData & 0x7FFFFFFFu; }

static IMAGE_RESOURCE_DIRECTORY *res_first_entry(IMAGE_RESOURCE_DIRECTORY *dir, void *root, int want_dir)
{
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *entry = (const IMAGE_RESOURCE_DIRECTORY_ENTRY *)(dir + 1);
    u32 pos, n = (u32)dir->NumberOfNamedEntries + dir->NumberOfIdEntries;
    for (pos = 0; pos < n; pos++) {
        if (res_data_is_dir(&entry[pos]) == (u32)want_dir)
            return (IMAGE_RESOURCE_DIRECTORY *)((u8 *)root + res_data_offset(&entry[pos]));
    }
    return 0;
}

static IMAGE_RESOURCE_DIRECTORY *res_find_id(IMAGE_RESOURCE_DIRECTORY *dir, u16 id, void *root, int want_dir)
{
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *entry = (const IMAGE_RESOURCE_DIRECTORY_ENTRY *)(dir + 1);
    int min = dir->NumberOfNamedEntries;
    int max = min + dir->NumberOfIdEntries - 1;
    while (min <= max) {
        int pos = (min + max) / 2;
        u16 eid = (u16)(entry[pos].Name & 0xFFFFu);
        if (eid == id) {
            if (res_data_is_dir(&entry[pos]) == (u32)want_dir)
                return (IMAGE_RESOURCE_DIRECTORY *)((u8 *)root + res_data_offset(&entry[pos]));
            break;
        }
        if (eid > id) max = pos - 1;
        else min = pos + 1;
    }
    return 0;
}

static int res_compare_string(const u16 *search, const IMAGE_RESOURCE_DIR_STRING_U *rs)
{
    const u16 *p1 = search, *p2 = rs->NameString;
    u32 remaining = rs->Length;
    while (remaining--) {
        u16 c1 = *p1++, c2 = *p2++;
        if (c1 != c2) {
            if (c1 >= 'a' && c1 <= 'z') c1 -= ('a' - 'A');
            if (c2 >= 'a' && c2 <= 'z') c2 -= ('a' - 'A');
            if (c1 != c2) return (int)c1 - (int)c2;
        }
    }
    return *p1 ? 1 : 0;
}

static IMAGE_RESOURCE_DIRECTORY *res_find_name(IMAGE_RESOURCE_DIRECTORY *dir, u64 name, void *root, int want_dir)
{
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *entry;
    int min, max, res, pos;
    if (!(name & 0xFFFF0000ULL)) return res_find_id(dir, (u16)(name & 0xFFFFu), root, want_dir);
    entry = (const IMAGE_RESOURCE_DIRECTORY_ENTRY *)(dir + 1);
    min = 0;
    max = dir->NumberOfNamedEntries - 1;
    while (min <= max) {
        const IMAGE_RESOURCE_DIR_STRING_U *str;
        pos = (min + max) / 2;
        str = (const IMAGE_RESOURCE_DIR_STRING_U *)((u8 *)root + res_name_offset(&entry[pos]));
        res = res_compare_string((const u16 *)name, str);
        if (!res) {
            if (res_data_is_dir(&entry[pos]) == (u32)want_dir)
                return (IMAGE_RESOURCE_DIRECTORY *)((u8 *)root + res_data_offset(&entry[pos]));
            break;
        }
        if (res < 0) max = pos - 1;
        else min = pos + 1;
    }
    return 0;
}

/* Adapted from ReactOS find_entry(): level 1=type dir, 2=name dir,
 * 3=language data entry. Language mismatch falls back to the first language
 * (Windows resource language fallback behavior). */
static u32 res_find_entry(void *BaseAddress, LDR_RESOURCE_INFO *info, u32 level,
                          void **ret, int want_dir)
{
    u32 size = 0;
    u8 *root = (u8 *)RtlImageDirectoryEntryToData((u64)BaseAddress, 1, 2, &size);
    IMAGE_RESOURCE_DIRECTORY *dir, *sub;
    if (!root) return STATUS_RESOURCE_DATA_NOT_FOUND;
    if (!info || !ret || level > RESOURCE_DATA_LEVEL) return STATUS_INVALID_PARAMETER;
    dir = (IMAGE_RESOURCE_DIRECTORY *)root;

    if (level == 0) {
        if (want_dir) { *ret = dir; return 0; }
        return STATUS_RESOURCE_TYPE_NOT_FOUND;
    }

    /* Type */
    sub = (level > RESOURCE_TYPE_LEVEL) ? res_find_name(dir, info->Type, root, 1)
                                        : res_first_entry(dir, root, 1);
    if (!sub) return STATUS_RESOURCE_TYPE_NOT_FOUND;
    dir = sub;
    if (level == 1) {
        if (want_dir) { *ret = dir; return 0; }
        return STATUS_RESOURCE_NAME_NOT_FOUND;
    }

    /* Name */
    sub = (level > RESOURCE_NAME_LEVEL) ? res_find_name(dir, info->Name, root, 1)
                                        : res_first_entry(dir, root, 1);
    if (!sub) return STATUS_RESOURCE_NAME_NOT_FOUND;
    dir = sub;
    if (level == 2) {
        if (want_dir) { *ret = dir; return 0; }
        return STATUS_INVALID_PARAMETER;
    }

    /* Language -> data entry */
    sub = res_find_name(dir, info->Language, root, 0);
    if (!sub) sub = res_first_entry(dir, root, 0);
    if (!sub) return STATUS_RESOURCE_NAME_NOT_FOUND;
    if (want_dir) {
        /* No directory under language level */
        return STATUS_INVALID_PARAMETER;
    }
    *ret = sub;
    return 0;
}

EXPORT u32 LdrFindResource_U(void *BaseAddress, LDR_RESOURCE_INFO *ResourceInfo,
                             u32 Level, IMAGE_RESOURCE_DATA_ENTRY **ResourceDataEntry)
{
    void *res = 0;
    u32 st;
    if (!ResourceDataEntry) return STATUS_INVALID_PARAMETER;
    st = res_find_entry(BaseAddress, ResourceInfo, Level, &res, 0);
    if (!st) *ResourceDataEntry = (IMAGE_RESOURCE_DATA_ENTRY *)res;
    return st;
}

EXPORT u32 LdrFindResourceEx_U(u32 Flags, void *BaseAddress, LDR_RESOURCE_INFO *ResourceInfo,
                               u32 Level, IMAGE_RESOURCE_DATA_ENTRY **ResourceDataEntry)
{
    (void)Flags;
    return LdrFindResource_U(BaseAddress, ResourceInfo, Level, ResourceDataEntry);
}

EXPORT u32 LdrFindResourceDirectory_U(void *BaseAddress, LDR_RESOURCE_INFO *info,
                                      u32 level, IMAGE_RESOURCE_DIRECTORY **addr)
{
    void *res = 0;
    u32 st;
    if (!addr) return STATUS_INVALID_PARAMETER;
    st = res_find_entry(BaseAddress, info, level, &res, 1);
    if (!st) *addr = (IMAGE_RESOURCE_DIRECTORY *)res;
    return st;
}

EXPORT u32 LdrAccessResource(void *BaseAddress, IMAGE_RESOURCE_DATA_ENTRY *ResourceDataEntry,
                             void **Resource, u32 *Size)
{
    u32 dirsize = 0;
    void *root;
    if (!BaseAddress || !ResourceDataEntry) return STATUS_INVALID_PARAMETER;
    root = RtlImageDirectoryEntryToData((u64)BaseAddress, 1, 2, &dirsize);
    if (!root) return STATUS_RESOURCE_DATA_NOT_FOUND;
    if (Resource) *Resource = (u8 *)BaseAddress + ResourceDataEntry->OffsetToData;
    if (Size) *Size = ResourceDataEntry->Size;
    return 0;
}

#define NAME_FROM_RESOURCE_ENTRY(RootDirectory, Entry) \
    (res_name_is_string(Entry) ? (u64)(RootDirectory) + res_name_offset(Entry) : (u64)(Entry)->Name & 0xFFFFu)

static long res_compare_names(u8 *ResourceData, IMAGE_RESOURCE_DIRECTORY_ENTRY *Entry, u64 CompareName)
{
    IMAGE_RESOURCE_DIR_STRING_U *rs;
    u16 *s1, *s2;
    u16 n, c1, c2;
    if (CompareName <= 0xFFFFULL) return (long)(CompareName - (Entry->Name & 0xFFFFu));
    rs = (IMAGE_RESOURCE_DIR_STRING_U *)(ResourceData + res_name_offset(Entry));
    n = rs->Length;
    s1 = rs->NameString;
    s2 = (u16 *)CompareName;
    while (n--) {
        c1 = *s1++; c2 = *s2++;
        if ((c1 != c2) || (c2 == 0)) return (long)c2 - (long)c1;
    }
    return (*s2 == 0) ? 0 : 1;
}

EXPORT u32 LdrEnumResources(void *ImageBase, LDR_RESOURCE_INFO *ResourceInfo, u32 Level,
                            u32 *ResourceCount, LDR_ENUM_RESOURCE_INFO *Resources)
{
    u8 *ResourceData;
    u32 Size = 0, i, j, k, Count = 0, MaxResourceCount;
    IMAGE_RESOURCE_DIRECTORY *TypeDirectory, *NameDirectory, *LangDirectory;
    IMAGE_RESOURCE_DIRECTORY_ENTRY *TypeEntry, *NameEntry, *LangEntry;
    IMAGE_RESOURCE_DATA_ENTRY *DataEntry;
    u32 NumberOfTypeEntries, NumberOfNameEntries, NumberOfLangEntries;
    u32 Status = 0;
    long Result;

    if (!ResourceCount || !ResourceInfo) return STATUS_INVALID_PARAMETER;
    MaxResourceCount = Resources ? *ResourceCount : 0;
    *ResourceCount = 0;
    ResourceData = (u8 *)RtlImageDirectoryEntryToData((u64)ImageBase, 1, 2, &Size);
    if (!ResourceData) return STATUS_RESOURCE_DATA_NOT_FOUND;

    TypeDirectory = (IMAGE_RESOURCE_DIRECTORY *)ResourceData;
    TypeEntry = (IMAGE_RESOURCE_DIRECTORY_ENTRY *)(TypeDirectory + 1);
    NumberOfTypeEntries = TypeDirectory->NumberOfNamedEntries + TypeDirectory->NumberOfIdEntries;

    for (i = 0; i < NumberOfTypeEntries; ++i, ++TypeEntry) {
        if (Level > RESOURCE_TYPE_LEVEL) {
            Result = res_compare_names(ResourceData, TypeEntry, ResourceInfo->Type);
            if (Result != 0) continue;
        }
        if (!res_data_is_dir(TypeEntry)) return STATUS_INVALID_IMAGE_FORMAT;
        NameDirectory = (IMAGE_RESOURCE_DIRECTORY *)(ResourceData + res_data_offset(TypeEntry));
        NameEntry = (IMAGE_RESOURCE_DIRECTORY_ENTRY *)(NameDirectory + 1);
        NumberOfNameEntries = NameDirectory->NumberOfNamedEntries + NameDirectory->NumberOfIdEntries;
        for (j = 0; j < NumberOfNameEntries; ++j, ++NameEntry) {
            if (Level > RESOURCE_NAME_LEVEL) {
                Result = res_compare_names(ResourceData, NameEntry, ResourceInfo->Name);
                if (Result != 0) continue;
            }
            if (!res_data_is_dir(NameEntry)) return STATUS_INVALID_IMAGE_FORMAT;
            LangDirectory = (IMAGE_RESOURCE_DIRECTORY *)(ResourceData + res_data_offset(NameEntry));
            LangEntry = (IMAGE_RESOURCE_DIRECTORY_ENTRY *)(LangDirectory + 1);
            NumberOfLangEntries = LangDirectory->NumberOfNamedEntries + LangDirectory->NumberOfIdEntries;
            for (k = 0; k < NumberOfLangEntries; ++k, ++LangEntry) {
                if (Level > RESOURCE_LANGUAGE_LEVEL) {
                    Result = res_compare_names(ResourceData, LangEntry, ResourceInfo->Language);
                    if (Result != 0) continue;
                }
                if (res_data_is_dir(LangEntry)) return STATUS_INVALID_IMAGE_FORMAT;
                DataEntry = (IMAGE_RESOURCE_DATA_ENTRY *)(ResourceData + res_data_offset(LangEntry));
                if (Count < MaxResourceCount) {
                    Resources[Count].Type = NAME_FROM_RESOURCE_ENTRY(ResourceData, TypeEntry);
                    Resources[Count].Name = NAME_FROM_RESOURCE_ENTRY(ResourceData, NameEntry);
                    Resources[Count].Language = NAME_FROM_RESOURCE_ENTRY(ResourceData, LangEntry);
                    Resources[Count].Data = (u8 *)ImageBase + DataEntry->OffsetToData;
                    Resources[Count].Reserved = 0;
                    Resources[Count].Size = DataEntry->Size;
                } else {
                    Status = STATUS_INFO_LENGTH_MISMATCH;
                }
                ++Count;
            }
        }
    }
    *ResourceCount = Count;
    return Status;
}

EXPORT u32 RtlFindMessage(void *BaseAddress, u32 Type, u32 Language, u32 MessageId,
                          void **MessageResourceEntry)
{
    LDR_RESOURCE_INFO ResourceInfo;
    IMAGE_RESOURCE_DATA_ENTRY *ResourceDataEntry = 0;
    MESSAGE_RESOURCE_DATA *MessageTable = 0;
    MESSAGE_RESOURCE_ENTRY *MessageEntry;
    u32 Status, EntryOffset = 0, IdOffset = 0, i, size = 0;

    ResourceInfo.Type = Type;
    ResourceInfo.Name = 1;
    ResourceInfo.Language = Language;
    Status = LdrFindResource_U(BaseAddress, &ResourceInfo, RESOURCE_DATA_LEVEL, &ResourceDataEntry);
    if (Status) return Status;
    Status = LdrAccessResource(BaseAddress, ResourceDataEntry, (void **)&MessageTable, &size);
    if (Status) return Status;

    for (i = 0; i < MessageTable->NumberOfBlocks; i++) {
        if (MessageId >= MessageTable->Blocks[i].LowId && MessageId <= MessageTable->Blocks[i].HighId) {
            EntryOffset = MessageTable->Blocks[i].OffsetToEntries;
            IdOffset = MessageId - MessageTable->Blocks[i].LowId;
            break;
        }
        if (MessageId < MessageTable->Blocks[i].LowId) return STATUS_MESSAGE_NOT_FOUND;
    }
    if (MessageTable->NumberOfBlocks <= i) return STATUS_MESSAGE_NOT_FOUND;

    MessageEntry = (MESSAGE_RESOURCE_ENTRY *)((u8 *)MessageTable + EntryOffset);
    for (i = 0; i < IdOffset; i++)
        MessageEntry = (MESSAGE_RESOURCE_ENTRY *)((u8 *)MessageEntry + MessageEntry->Length);
    if (MessageResourceEntry) *MessageResourceEntry = MessageEntry;
    return 0;
}

int reactos_res_selftest(void)
{
    extern u64 g_nt10_image_base;
    void *base = (void *)g_nt10_image_base;
    IMAGE_RESOURCE_DATA_ENTRY *de = 0;
    LDR_RESOURCE_INFO info;
    LDR_ENUM_RESOURCE_INFO enum_res[8];
    u32 count = 8, st, size = 0;
    void *ptr = 0, *msg = 0;
    int ok = 1;

    if (!base) return 1;
    memset(&info, 0, sizeof(info));
    info.Type = 11; /* RT_MESSAGETABLE */
    info.Name = 1;
    info.Language = 0x409;
    st = LdrFindResource_U(base, &info, RESOURCE_DATA_LEVEL, &de);
    if (st != 0 || !de || de->Size == 0) ok = 0;
    st = LdrAccessResource(base, de, &ptr, &size);
    if (st != 0 || !ptr || size < 100) ok = 0;

    st = RtlFindMessage(base, 11, 0x409, 1, &msg);
    if (st != 0 || !msg) ok = 0;
    else {
        MESSAGE_RESOURCE_ENTRY *e = (MESSAGE_RESOURCE_ENTRY *)msg;
        if (e->Flags != 1 || e->Length < 20) ok = 0;
        if (((u16 *)(void *)e->Text)[0] != 'N' || ((u16 *)(void *)e->Text)[1] != 'T') ok = 0;
    }
    st = RtlFindMessage(base, 11, 0x409, 4, &msg);
    if (st != 0 || !msg) ok = 0;
    else if (((u16 *)(void *)((MESSAGE_RESOURCE_ENTRY *)msg)->Text)[13] != 'P') ok = 0; /* "NT10 kernel: PE10..." */

    /* unsupported language must fall back to the available language entry */
    st = RtlFindMessage(base, 11, 0xFFFF, 1, &msg);
    if (st != 0 || !msg) ok = 0;
    /* nonexistent message id -> STATUS_MESSAGE_NOT_FOUND */
    st = RtlFindMessage(base, 11, 0x409, 99, &msg);
    if (st != STATUS_MESSAGE_NOT_FOUND) ok = 0;

    /* enumerate all resources; then filter to RT_MESSAGETABLE */
    memset(&info, 0, sizeof(info));
    st = LdrEnumResources(base, &info, RESOURCE_TYPE_LEVEL, &count, enum_res);
    if (st != 0 && st != STATUS_INFO_LENGTH_MISMATCH) ok = 0;
    if (count < 3) ok = 0;
    count = 8;
    info.Type = 11;
    st = LdrEnumResources(base, &info, 1, &count, enum_res);
    if (st != 0 || count < 1) ok = 0;

    kprintf("[reactos-port] LDR PE resources + RtlFindMessage (type=%llu count=%u size=%u) : %s\n",
            (u64)info.Type, count, size, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
