/* reactos_io.h — NT10 I/O manager types adapted from ReactOS ntoskrnl/io
 * (Windows x64 ABI-compatible IRP / IO_STACK_LOCATION / DRIVER_OBJECT /
 * DEVICE_OBJECT / FILE_OBJECT layouts, selective port for the NT10 kernel).
 */
#ifndef NT10_REACTOS_IO_H
#define NT10_REACTOS_IO_H

#include "reactos_port.h"

#ifndef NT10_IO_API
#define NT10_IO_API __declspec(dllexport)
#endif

typedef int NTSTATUS;
typedef signed char i8;
typedef struct _IO_STATUS_BLOCK {
    union { NTSTATUS Status; void *Pointer; };
    u64 Information;
} IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

typedef struct _OBJECT_ATTRIBUTES {
    u32 Length;
    u32 _pad0;
    void *RootDirectory;
    UNICODE_STRING *ObjectName;
    u32 Attributes;
    u32 _pad1;
    void *SecurityDescriptor;
    void *SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

/* ---- status codes ---- */
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND     0xC0000034u
#endif
#define STATUS_OBJECT_NAME_COLLISION     0xC0000035u
#define STATUS_OBJECT_NAME_INVALID       0xC0000033u
#define STATUS_OBJECT_PATH_NOT_FOUND     0xC000003Au
#define STATUS_OBJECT_TYPE_MISMATCH      0xC0000024u
#define STATUS_NO_SUCH_FILE              0xC000000Fu
#define STATUS_END_OF_FILE               0xC0000011u
#define STATUS_NO_MORE_FILES             0x80000006u
#define STATUS_IO_DEVICE_ERROR           0xC0000185u
#define STATUS_INVALID_DEVICE_REQUEST    0xC0000010u
#define STATUS_INVALID_PARAMETER_MIX     0xC0000032u
#define STATUS_ACCESS_VIOLATION          0xC0000005u
#define STATUS_CANCELLED                 0xC0000120u
#define STATUS_MORE_PROCESSING_REQUIRED  0xC0000016u
#define STATUS_INVALID_DEVICE_STATE      0xC0000184u
#define STATUS_SHARING_VIOLATION         0xC0000043u
#define STATUS_FILE_IS_A_DIRECTORY       0xC00000BAu
#define STATUS_NOT_A_DIRECTORY           0xC0000103u
#define STATUS_DISK_FULL                 0xC000007Fu
#define STATUS_TOO_MANY_OPENED_FILES     0xC000011Fu
#define STATUS_BUFFER_OVERFLOW           0x80000005u
#define STATUS_RETRY                     0xC000022Du
#define STATUS_NOT_FOUND7                0xC0000225u
#ifndef STATUS_NOT_IMPLEMENTED
#define STATUS_NOT_IMPLEMENTED           0xC0000002u
#endif
#ifndef STATUS_INVALID_INFO_CLASS
#define STATUS_INVALID_INFO_CLASS        0xC0000003u
#endif
#ifndef STATUS_INFO_LENGTH_MISMATCH
#define STATUS_INFO_LENGTH_MISMATCH      0xC0000004u
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE            0xC0000008u
#endif
#ifndef STATUS_UNSUCCESSFUL
#define STATUS_UNSUCCESSFUL              0xC0000001u
#endif
#ifndef STATUS_DIRECTORY_NOT_EMPTY
#define STATUS_DIRECTORY_NOT_EMPTY       0xC0000101u
#endif
#ifndef STATUS_CANNOT_DELETE
#define STATUS_CANNOT_DELETE             0xC0000121u
#endif
#ifndef STATUS_FILE_CORRUPT_ERROR
#define STATUS_FILE_CORRUPT_ERROR        0xC0000102u
#endif
#ifndef STATUS_OBJECT_NAME_EXISTS
#define STATUS_OBJECT_NAME_EXISTS        0x40000000u
#endif
#ifndef STATUS_NO_SUCH_DEVICE
#define STATUS_NO_SUCH_DEVICE            0xC000000Eu
#endif
#ifndef STATUS_MOUNT_POINT_NOT_RESOLVED
#define STATUS_MOUNT_POINT_NOT_RESOLVED  0xC0000248u
#endif
#ifndef STATUS_INVALID_VOLUME_LABEL
#define STATUS_INVALID_VOLUME_LABEL      0x80000710u
#endif

/* ---- IRP major functions ---- */
#define IRP_MJ_CREATE                    0x00
#define IRP_MJ_CREATE_NAMED_PIPE         0x01
#define IRP_MJ_CLOSE                     0x02
#define IRP_MJ_READ                      0x03
#define IRP_MJ_WRITE                     0x04
#define IRP_MJ_QUERY_INFORMATION         0x05
#define IRP_MJ_SET_INFORMATION           0x06
#define IRP_MJ_QUERY_EA                  0x07
#define IRP_MJ_SET_EA                    0x08
#define IRP_MJ_FLUSH_BUFFERS             0x09
#define IRP_MJ_QUERY_VOLUME_INFORMATION  0x0A
#define IRP_MJ_SET_VOLUME_INFORMATION    0x0B
#define IRP_MJ_DIRECTORY_CONTROL         0x0C
#define IRP_MJ_FILE_SYSTEM_CONTROL       0x0D
#define IRP_MJ_DEVICE_CONTROL            0x0E
#define IRP_MJ_INTERNAL_DEVICE_CONTROL   0x0F
#define IRP_MJ_SHUTDOWN                  0x10
#define IRP_MJ_LOCK_CONTROL              0x11
#define IRP_MJ_CLEANUP                   0x12
#define IRP_MJ_CREATE_MAILSLOT           0x13
#define IRP_MJ_QUERY_SECURITY            0x14
#define IRP_MJ_SET_SECURITY              0x15
#define IRP_MJ_POWER                     0x16
#define IRP_MJ_SYSTEM_CONTROL            0x17
#define IRP_MJ_DEVICE_CHANGE             0x18
#define IRP_MJ_QUERY_QUOTA               0x19
#define IRP_MJ_SET_QUOTA                 0x1A
#define IRP_MJ_PNP                       0x1B
#define IRP_MJ_MAXIMUM_FUNCTION          0x1B

#define IRP_MN_QUERY_DIRECTORY           0x01

/* ---- IO_STACK_LOCATION flags/control ---- */
#define SL_PENDING_RETURNED   0x01
#define SL_ERROR_RETURNED     0x02
#define SL_INVOKE_ON_CANCEL   0x20
#define SL_INVOKE_ON_SUCCESS  0x40
#define SL_INVOKE_ON_ERROR    0x80

/* ---- IRP flags ---- */
#define IRP_NOCACHE                 0x00000001u
#define IRP_PAGING_IO               0x00000002u
#define IRP_MOUNT_COMPLETION        0x00000004u
#define IRP_SYNCHRONOUS_API         0x00000008u
#define IRP_ASSOCIATED_IRP          0x00000010u
#define IRP_BUFFERED_IO             0x00000020u
#define IRP_DEALLOCATE_BUFFER       0x00000040u
#define IRP_INPUT_OPERATION         0x00000080u
#define IRP_SYNCHRONOUS_PAGING_IO   0x00000100u
#define IRP_CREATE_OPERATION        0x00000200u
#define IRP_CLOSE_OPERATION         0x00000400u
/* NT10 private: IRP allocated by IoBuild*Request and owned by I/O manager. */
#define IRP10_BUILT_BY_IO           0x40000000u
#define IRP10_FREE_ON_COMPLETE      0x20000000u

/* ---- device / driver flags ---- */
#define DO_UNLOAD_PENDING           0x00000001u
#define DO_BUFFERED_IO              0x00000004u
#define DO_EXCLUSIVE                0x00000008u
#define DO_DIRECT_IO                0x00000010u
#define DO_DEVICE_INITIALIZING      0x00000080u
#define DO_SHUTDOWN_REGISTERED      0x00000800u

#define DEVICE_TYPE_FILE_SYSTEM     0x00000002u
#define FILE_DEVICE_DISK            0x00000007u
#define FILE_DEVICE_UNKNOWN         0x00000022u

#define FILE_AUTOGENERATED_DEVICE_NAME 0x00000080u

/* ---- create / access / disposition ---- */
#define FILE_READ_DATA       0x00000001u
#define FILE_WRITE_DATA      0x00000002u
#define FILE_APPEND_DATA     0x00000004u
#define FILE_READ_ATTRIBUTES 0x00000080u
#define FILE_WRITE_ATTRIBUTES 0x00000100u
#define DELETE               0x00010000u
#define SYNCHRONIZE          0x00100000u
#define FILE_ANY_ACCESS      0
#define FILE_SPECIAL_ACCESS 0
#define FILE_READ_ACCESS     1
#define FILE_WRITE_ACCESS    2
#define GENERIC_READ         0x80000000u
#define GENERIC_WRITE        0x40000000u
#define GENERIC_EXECUTE      0x20000000u
#define GENERIC_ALL          0x10000000u
#define MAXIMUM_ALLOWED      0x02000000u

#define FILE_SHARE_READ      0x00000001u
#define FILE_SHARE_WRITE     0x00000002u
#define FILE_SHARE_DELETE    0x00000004u

#define FILE_DIRECTORY_FILE              0x00000001u
#define FILE_WRITE_THROUGH               0x00000002u
#define FILE_SYNCHRONOUS_IO_ALERT        0x00000010u
#define FILE_SYNCHRONOUS_IO_NONALERT     0x00000020u
#define FILE_NON_DIRECTORY_FILE          0x00000040u
#define FILE_OPEN_REPARSE_POINT          0x00200000u

#define FILE_SUPERSEDE    0
#define FILE_OPEN         1
#define FILE_CREATE       2
#define FILE_OPEN_IF      3
#define FILE_OVERWRITE    4
#define FILE_OVERWRITE_IF 5

#define FILE_ATTRIBUTE_READONLY   0x00000001u
#define FILE_ATTRIBUTE_HIDDEN     0x00000002u
#define FILE_ATTRIBUTE_SYSTEM     0x00000004u
#define FILE_ATTRIBUTE_DIRECTORY  0x00000010u
#define FILE_ATTRIBUTE_ARCHIVE    0x00000020u
#define FILE_ATTRIBUTE_NORMAL     0x00000080u
#define FILE_ATTRIBUTE_TEMPORARY  0x00000100u

#define FILE_SUPERSEDED   0
#define FILE_OPENED       1
#define FILE_CREATED      2
#define FILE_OVERWRITTEN  3
#define FILE_EXISTS       4
#define FILE_DOES_NOT_EXIST 5

#define FO_SYNCHRONOUS_IO        0x00000001u
#define FO_WRITE_THROUGH         0x00000002u
#define FO_OPENED_CASE_SENSITIVE 0x00000004u

/* ---- file information classes ---- */
#define FileDirectoryInformation     1
#define FileFullDirectoryInformation 2
#define FileBothDirectoryInformation 3
#define FileBasicInformation         4
#define FileStandardInformation      5
#define FileInternalInformation      6
#define FileEaInformation            7
#define FileAccessInformation        8
#define FileNameInformation          9
#define FileRenameInformation        10
#define FileLinkInformation          11
#define FileNamesInformation         12
#define FileDispositionInformation   13
#define FilePositionInformation      14
#define FileModeInformation          16
#define FileAlignmentInformation     17
#define FileAllInformation           18
#define FileEndOfFileInformation     20
#define FileIdInformation            59

/* ---- FS information classes ---- */
#define FileFsVolumeInformation      1
#define FileFsSizeInformation        3
#define FileFsDeviceInformation      4
#define FileFsAttributeInformation   5

/* ---- IOCTL helpers ---- */
#define METHOD_BUFFERED   0
#define METHOD_IN_DIRECT  1
#define METHOD_OUT_DIRECT 2
#define METHOD_NEITHER    3
#define CTL_CODE(DeviceType, Function, Method, Access) \
    (((DeviceType) << 16) | ((Access) << 14) | ((Function) << 2) | (Method))
#define IO_METHOD_FROM_CTL_CODE(c) ((c) & 0x3)
#define IOCTL_RAMFS_QUERY_STATS CTL_CODE(0x8000, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_RAMFS_TRIM        CTL_CODE(0x8000, 0x801, METHOD_BUFFERED, FILE_WRITE_ACCESS)

/* ---- device queue ---- */
typedef struct _KDEVICE_QUEUE_ENTRY {
    LIST_ENTRY DeviceListEntry;
    u32 SortKey;
    u8 Inserted;
    u8 _pad[3];
    u64 Reserved;
} KDEVICE_QUEUE_ENTRY, *PKDEVICE_QUEUE_ENTRY;

typedef struct _KDEVICE_QUEUE {
    u16 Type;
    u16 Size;
    LIST_ENTRY DeviceListHead;
    u64 Lock;
    u8 Busy;
    u8 _pad[7];
} KDEVICE_QUEUE, *PKDEVICE_QUEUE;

typedef struct _KDPC7 { u8 raw[0x40]; } KDPC7;
typedef struct _KEVENT7 { u8 raw[0x18]; } KEVENT7;

typedef struct _REACTOS_IRP IRP, *PIRP;
typedef struct _REACTOS_DEVICE_OBJECT DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct _REACTOS_DRIVER_OBJECT DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct _REACTOS_FILE_OBJECT FILE_OBJECT, *PFILE_OBJECT;
typedef struct _NT10_DEVOBJ_EXTENSION NT10_DEVOBJ_EXTENSION;
typedef struct _DRIVER_EXTENSION7 DRIVER_EXTENSION7;

typedef NTSTATUS (*PDRIVER_DISPATCH)(DEVICE_OBJECT *DeviceObject, IRP *Irp);
typedef NTSTATUS (*PDRIVER_INITIALIZE)(DRIVER_OBJECT *DriverObject, UNICODE_STRING *RegistryPath);
typedef void (*PDRIVER_STARTIO)(DEVICE_OBJECT *DeviceObject, IRP *Irp);
typedef void (*PDRIVER_UNLOAD)(DRIVER_OBJECT *DriverObject);
typedef void (*PDRIVER_CANCEL)(DEVICE_OBJECT *DeviceObject, IRP *Irp);
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(DEVICE_OBJECT *DeviceObject, IRP *Irp, void *Context);
typedef void (*PWORK_ITEM_ROUTINE7)(void *WorkItem, void *Context);

/* ---- IO_STACK_LOCATION (x64 layout, size 0x48) ---- */
typedef struct _IO_STACK_LOCATION {
    u8 MajorFunction;
    u8 MinorFunction;
    u8 Flags;
    u8 Control;
    union {
        struct {
            void *SecurityContext;
            u32 Options;
            u16 FileAttributes;
            u16 ShareAccess;
            u32 EaLength;
            u32 DesiredAccess;
            u32 CreateDisposition;
        } Create;
        struct {
            u32 Length;
            u32 Key;
            i64 ByteOffset;
        } Read;
        struct {
            u32 Length;
            u32 Key;
            i64 ByteOffset;
        } Write;
        struct {
            u32 Length;
            u32 EaListLength;
            void *EaList;
            u32 EaIndex;
            u32 _pad;
        } QueryEa;
        struct { u32 Length; u32 _pad; } SetEa;
        struct {
            u32 Length;
            u32 _pad;
            void *FileName;
            u32 FileInformationClass;
            u32 FileIndex;
        } QueryDirectory;
        struct {
            u32 Length;
            u32 FileInformationClass;
        } QueryFile;
        struct {
            u32 Length;
            u32 FileInformationClass;
            void *FileObject;
            union { u8 ReplaceIfExists; u8 AdvanceOnly; u32 ClusterCount; void *DeleteHandle; };
            u32 _pad2;
        } SetFile;
        struct { u32 Length; u32 FsInformationClass; } QueryVolume;
        struct { u32 Length; u32 FsInformationClass; } SetVolume;
        struct {
            u32 OutputBufferLength;
            u32 InputBufferLength;
            u32 FsControlCode;
            u32 _pad;
            void *Type3InputBuffer;
        } FileSystemControl;
        struct {
            void *Length;
            u32 Key;
            u32 _pad;
            i64 ByteOffset;
        } LockControl;
        struct {
            u32 OutputBufferLength;
            u32 InputBufferLength;
            u32 IoControlCode;
            u32 _pad;
            void *Type3InputBuffer;
        } DeviceIoControl;
        struct { u32 SecurityInformation; u32 Length; } QuerySecurity;
        struct { u32 SecurityInformation; u32 _pad; void *SecurityDescriptor; } SetSecurity;
        struct { void *Vpb; DEVICE_OBJECT *DeviceObject; } MountVolume;
        struct { void *Vpb; DEVICE_OBJECT *DeviceObject; } VerifyVolume;
        struct { u32 Length; u32 _pad; DEVICE_OBJECT *DeviceObject; } QueryAttributes;
        struct { void *Argument1; void *Argument2; void *Argument3; void *Argument4; } Others;
    } Parameters;
    DEVICE_OBJECT *DeviceObject;
    FILE_OBJECT *FileObject;
    void *CompletionRoutine;
    void *Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

/* ---- IRP (Windows-like header, with NT10 bookkeeping appended) ---- */
struct _REACTOS_IRP {
    u16 Type;
    u16 Size;
    u32 _pad0;
    void *MdlAddress;
    u32 Flags;
    u32 _pad1;
    union {
        IRP *MasterIrp;
        i32 IrpCount;
        void *SystemBuffer;
    } AssociatedIrp;
    LIST_ENTRY ThreadListEntry;
    IO_STATUS_BLOCK IoStatus;
    u8 RequestorMode;
    u8 PendingReturned;
    i8 StackCount;
    i8 CurrentLocation;
    u8 Cancel;
    u8 CancelIrql;
    i8 ApcEnvironment;
    u8 AllocationFlags;
    PIO_STATUS_BLOCK UserIosb;
    void *UserEvent;
    union {
        struct { void *UserApcRoutine; void *UserApcContext; } AsynchronousParameters;
        i64 AllocationSize;
    } Overlay;
    void *CancelRoutine;
    void *UserBuffer;
    struct {
        u8 DeviceQueueEntry[0x20];
        void *Thread;
        void *AuxiliaryBuffer;
        LIST_ENTRY ListEntry;
        IO_STACK_LOCATION *CurrentStackLocation;
        FILE_OBJECT *OriginalFileObject;
        void *DriverContext0;      /* NT10: for IoStartPacket bookkeeping */
        u64 Aux;
    } Tail;
    u32 IoPriorityHint;
    u32 _pad9;
    void *ExtraCreateParameter;
};

/* ---- DRIVER_EXTENSION (x64 0x30) ---- */
struct _DRIVER_EXTENSION7 {
    u16 Type;
    u16 Size;
    u32 _pad;
    DRIVER_OBJECT *DriverObject;
    UNICODE_STRING ServiceKeyName;
    void *AddDevice;
};

/* ---- DRIVER_OBJECT (x64 0x150) ---- */
struct _REACTOS_DRIVER_OBJECT {
    u16 Type;
    u16 Size;
    u32 _pad0;
    PDEVICE_OBJECT DeviceObject;
    u32 Flags;
    u32 _pad1;
    void *DriverStart;
    u32 DriverSize;
    u32 _pad2;
    void *DriverSection;
    DRIVER_EXTENSION7 *DriverExtension;
    UNICODE_STRING DriverName;
    UNICODE_STRING *HardwareDatabase;
    void *FastIoDispatch;
    PDRIVER_INITIALIZE DriverInit;
    PDRIVER_STARTIO DriverStartIo;
    PDRIVER_UNLOAD DriverUnload;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
};

struct _NT10_DEVOBJ_EXTENSION {
    u16 Type;
    u16 Size;
    DEVICE_OBJECT *DeviceObject;   /* this device */
    DEVICE_OBJECT *AttachedTo;     /* lower device this filter is attached to */
    DEVICE_OBJECT *AttachedFrom;   /* top filter attached to this device */
    u32 StartIoFlags;
    u32 TimerActive;
    void *TimerRoutine;
    void *TimerContext;
    u64 TimerNextTick;
    u64 MountLock;
    void *DeviceNameBuffer;        /* owned UTF-16 name */
    u32 DeviceNameMaxChars;
    u32 Exclusive;
};

/* ---- DEVICE_OBJECT (Windows x64-like layout) ---- */
struct _REACTOS_DEVICE_OBJECT {
    u16 Type;
    u16 Size;
    u32 ReferenceCount;
    PDRIVER_OBJECT DriverObject;
    PDEVICE_OBJECT NextDevice;
    PDEVICE_OBJECT AttachedDevice;   /* top filter attached to this device */
    IRP *CurrentIrp;
    void *Timer;
    u32 Flags;
    u32 Characteristics;
    void *Vpb;
    void *DeviceExtension;
    u32 DeviceType;
    i8 StackSize;
    u8 _pad_dev[3];
    union {
        LIST_ENTRY ListEntry;
        KDEVICE_QUEUE DeviceQueue;
    } Queue;
    u32 AlignmentRequirement;
    u32 _pad_align;
    KDEVICE_QUEUE DeviceQueue;
    KDPC7 Dpc;
    u32 ActiveThreadCount;
    u32 _pad_active;
    void *SecurityDescriptor;
    KEVENT7 DeviceLock;
    u16 SectorSize;
    u16 Spare1;
    NT10_DEVOBJ_EXTENSION *DeviceObjectExtension;
    void *Reserved;
};

/* ---- FILE_OBJECT (Windows x64-like layout + NT10 private tail) ---- */
struct _REACTOS_FILE_OBJECT {
    u16 Type;
    u16 Size;
    u32 ReferenceCount;
    DEVICE_OBJECT *DeviceObject;
    void *Vpb;
    void *FsContext;
    void *FsContext2;
    void *SectionObjectPointer;
    void *PrivateCacheMap;
    i32 FinalStatus;
    FILE_OBJECT *RelatedFileObject;
    u8 LockOperation;
    u8 DeletePending;
    u8 ReadAccess;
    u8 WriteAccess;
    u8 DeleteAccess;
    u8 SharedRead;
    u8 SharedWrite;
    u8 SharedDelete;
    u32 Flags;
    UNICODE_STRING FileName;
    i64 CurrentByteOffset;
    u32 Waiters;
    u32 Busy;
    void *LastLock;
    KEVENT7 Lock;
    KEVENT7 Event;
    void *CompletionContext;
    u64 IrpListLock;
    LIST_ENTRY IrpList;
    void *FileObjectExtension;
    /* NT10 private fields */
    u64 Handle;
    u16 *NameBuffer;
    u32 NameMaxChars;
    u32 OpenOptions;
    u8 PrimaryOpenType;
    u8 _pad_priv[7];
};

typedef struct _IO_COMPLETION_CONTEXT7 { void *Port; void *Connection; } IO_COMPLETION_CONTEXT7;
typedef struct _NT10_SHARE_ACCESS { u32 OpenCount; u32 Access; u32 Share; u32 Pad; } NT10_SHARE_ACCESS7;

/* ---- device work item (compat_io.c) ---- */
typedef struct _NT10_WORK_ITEM {
    LIST_ENTRY ListEntry;
    void *DeviceObject;
    void *Routine;
    void *Context;
    u32 Queued;
    u32 pad;
} NT10_WORK_ITEM;

/* ---- core I/O manager exports (reactos_iomgr.c) ---- */
extern NT10_IO_API void nt10_io_init(void);
extern NT10_IO_API void nt10_io_shutdown(void);

NT10_IO_API PIRP IoAllocateIrp(u8 stack_count, u8 charge_quota);
NT10_IO_API PIRP IoAllocateIrpEx(PDEVICE_OBJECT dev, u8 stack_count, u8 charge_quota);
NT10_IO_API void IoFreeIrp(PIRP irp);
NT10_IO_API void IoInitializeIrp(PIRP irp, u16 size, u8 stack_count);
NT10_IO_API void IoInitializeIrpEx(PIRP irp, u64 size, u8 stack_count);
NT10_IO_API void IoReuseIrp(PIRP irp, u32 status);
NT10_IO_API PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP irp);
NT10_IO_API PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp);
NT10_IO_API void IoSetNextIrpStackLocation(PIRP irp);
NT10_IO_API void IoSkipCurrentIrpStackLocation(PIRP irp);
NT10_IO_API void IoCopyCurrentIrpStackLocationToNext(PIRP irp);
NT10_IO_API NTSTATUS IoCallDriver(PDEVICE_OBJECT dev, PIRP irp);
NT10_IO_API NTSTATUS IofCallDriver(PDEVICE_OBJECT dev, PIRP irp);
NT10_IO_API void IoCompleteRequest(PIRP irp, u8 boost);
NT10_IO_API void IofCompleteRequest(PIRP irp, u8 boost);
NT10_IO_API u32 IoSizeOfIrpEx(PDEVICE_OBJECT dev, u8 stack_count);
NT10_IO_API u16 IoSizeOfIrp7(u8 stack_count);
NT10_IO_API void IoMarkIrpPending(PIRP irp);
NT10_IO_API void IoSetCompletionRoutine(PIRP irp, PIO_COMPLETION_ROUTINE rtn, void *ctx, u8 on_success, u8 on_error, u8 on_cancel);
NT10_IO_API PIRP IoGetTopLevelIrp(void);
NT10_IO_API PIRP IoSetTopLevelIrp(PIRP irp);

NT10_IO_API PDEVICE_OBJECT IoGetAttachedDevice(PDEVICE_OBJECT dev);
NT10_IO_API PDEVICE_OBJECT IoGetAttachedDeviceReference(PDEVICE_OBJECT dev);
NT10_IO_API PDEVICE_OBJECT IoGetDeviceAttachmentBaseRef(PDEVICE_OBJECT dev);
NT10_IO_API NTSTATUS IoGetDeviceObjectPointer(UNICODE_STRING *name, u32 access, void **file, void **dev);
NT10_IO_API PDEVICE_OBJECT IoGetRelatedDeviceObject(PFILE_OBJECT file);
NT10_IO_API PDEVICE_OBJECT IoGetLowerDeviceObject(PDEVICE_OBJECT dev);
NT10_IO_API PDEVICE_OBJECT IoGetBaseFileSystemDeviceObject(PFILE_OBJECT file);
NT10_IO_API PDEVICE_OBJECT IoGetDiskDeviceObject(PDEVICE_OBJECT dev);

NT10_IO_API NTSTATUS IoCreateDevice(PDRIVER_OBJECT drv, u32 ext_size, UNICODE_STRING *name, u32 type, u32 chars, u8 exclusive, PDEVICE_OBJECT *out);
NT10_IO_API NTSTATUS IoCreateDeviceSecure(PDRIVER_OBJECT drv, u32 ext_size, UNICODE_STRING *name, u32 type, u32 chars, u8 exclusive, u32 sddl, u32 guid, PDEVICE_OBJECT *out);
NT10_IO_API void IoDeleteDevice(PDEVICE_OBJECT dev);
NT10_IO_API void IoDeleteDriver(PDRIVER_OBJECT drv);
NT10_IO_API NTSTATUS IoCreateDriver(UNICODE_STRING *name, void *init_routine);
NT10_IO_API NTSTATUS IoCreateSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target);
NT10_IO_API NTSTATUS IoCreateUnprotectedSymbolicLink(UNICODE_STRING *link, UNICODE_STRING *target);
NT10_IO_API NTSTATUS IoDeleteSymbolicLink(UNICODE_STRING *link);
NT10_IO_API NTSTATUS IoAttachDevice(PDEVICE_OBJECT src, PDEVICE_OBJECT target, PDEVICE_OBJECT *attached);
NT10_IO_API NTSTATUS IoAttachDeviceByPointer(PDEVICE_OBJECT src, PDEVICE_OBJECT target);
NT10_IO_API PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT src, PDEVICE_OBJECT target);
NT10_IO_API NTSTATUS IoAttachDeviceToDeviceStackSafe(PDEVICE_OBJECT src, PDEVICE_OBJECT target, PDEVICE_OBJECT *attached);
NT10_IO_API void IoDetachDevice(PDEVICE_OBJECT target);
NT10_IO_API NTSTATUS IoEnumerateDeviceObjectList(PDRIVER_OBJECT drv, void **list, u32 len, u32 *out);

NT10_IO_API NTSTATUS IoRegisterDriverReinitialization(PDRIVER_OBJECT drv, void *rtn, void *ctx);
NT10_IO_API NTSTATUS IoRegisterBootDriverReinitialization(PDRIVER_OBJECT drv, void *rtn, void *ctx);
NT10_IO_API NTSTATUS IoRegisterShutdownNotification(PDEVICE_OBJECT dev);
NT10_IO_API NTSTATUS IoRegisterLastChanceShutdownNotification(PDEVICE_OBJECT dev);
NT10_IO_API void IoUnregisterShutdownNotification(PDEVICE_OBJECT dev);
NT10_IO_API NTSTATUS IoRegisterFileSystem(PDEVICE_OBJECT dev);
NT10_IO_API void IoUnregisterFileSystem(PDEVICE_OBJECT dev);
NT10_IO_API NTSTATUS IoRegisterFsRegistrationChange(PDRIVER_OBJECT drv, void *rtn);
NT10_IO_API void IoUnregisterFsRegistrationChange(PDRIVER_OBJECT drv, void *rtn);
NT10_IO_API void *IoGetConfigurationInformation(void);
NT10_IO_API void *IoGetDriverObjectExtension(PDRIVER_OBJECT drv, u32 cookie);
NT10_IO_API NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT drv, u32 cookie, u32 size, void **out);
NT10_IO_API PVOID IoGetGenericIrpExtension(PIRP irp);
NT10_IO_API void IoSetGenericIrpExtension(PIRP irp, void *ext);
NT10_IO_API void *IoGetIrpExtraCreateParameter(PIRP irp);
NT10_IO_API void IoSetIrpExtraCreateParameter(PIRP irp, void *ecp);
NT10_IO_API void IoClearIrpExtraCreateParameter(PIRP irp);
NT10_IO_API NTSTATUS IoSetIoPriorityHint(PIRP irp, u32 hint);
NT10_IO_API u32 IoGetIoPriorityHint(PIRP irp);
NT10_IO_API void IoSetIoPriorityHintIntoThread(void *thread, u32 hint);
NT10_IO_API void IoSetIoPriorityHintIntoFileObject(PFILE_OBJECT file, u32 hint);

NT10_IO_API void IoAcquireCancelSpinLock(u8 *old_irql);
NT10_IO_API void IoReleaseCancelSpinLock(u8 new_irql);
NT10_IO_API void IoAcquireVpbSpinLock(u8 *old_irql);
NT10_IO_API void IoReleaseVpbSpinLock(u8 new_irql);

NT10_IO_API PIRP IoBuildSynchronousFsdRequest(u8 major, PDEVICE_OBJECT dev, void *buf, u32 len, i64 *off, void *event, PIO_STATUS_BLOCK iosb);
NT10_IO_API PIRP IoBuildAsynchronousFsdRequest(u8 major, PDEVICE_OBJECT dev, void *buf, u32 len, i64 *off, PIO_STATUS_BLOCK iosb);
NT10_IO_API PIRP IoBuildDeviceIoControlRequest(u32 code, PDEVICE_OBJECT dev, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u8 internal_ioctl, void *event, PIO_STATUS_BLOCK iosb);
NT10_IO_API PIRP IoMakeAssociatedIrp(PIRP irp, u8 stack);
NT10_IO_API PIRP IoMakeAssociatedIrpEx(PDEVICE_OBJECT dev, PIRP irp, u8 stack);
NT10_IO_API u8 IoCancelIrp(PIRP irp);
NT10_IO_API NTSTATUS IoForwardIrpSynchronously(PDEVICE_OBJECT dev, PIRP irp);
NT10_IO_API NTSTATUS IoForwardAndCatchIrp(PDEVICE_OBJECT dev, PIRP irp);
NT10_IO_API NTSTATUS IoSynchronousCallDriver(PDEVICE_OBJECT dev, PIRP irp);
NT10_IO_API u8 IoIsOperationSynchronous(PIRP irp);
NT10_IO_API u8 IoIsValidIrpStatus(u32 status);
NT10_IO_API void IoSetMasterIrpStatus(PIRP irp, u32 status);
NT10_IO_API void IoSetIoCompletion(PIRP irp, void *key, void *ctx, u32 status, u64 info, u8 boost);
NT10_IO_API void IoSetIoCompletionEx(PIRP irp, void *key, void *ctx, u32 status, u64 info, u8 boost, void *fn, void *ctx2);
NT10_IO_API void IoStartPacket(PDEVICE_OBJECT dev, PIRP irp, u32 *key, PDRIVER_CANCEL cancel);
NT10_IO_API void IoStartNextPacket(PDEVICE_OBJECT dev, u8 cancelable);
NT10_IO_API void IoStartNextPacketByKey(PDEVICE_OBJECT dev, u8 cancelable, u32 key);
NT10_IO_API NTSTATUS IoInitializeTimer(PDEVICE_OBJECT dev, void *rtn, void *ctx);
NT10_IO_API void IoStartTimer(PDEVICE_OBJECT dev);
NT10_IO_API void IoStopTimer(PDEVICE_OBJECT dev);
NT10_IO_API void IoCleanupIrp(PIRP irp);
NT10_IO_API void IoEnqueueIrp(PIRP irp);
NT10_IO_API void IoQueueThreadIrp(PIRP irp);

/* ---- file object / create-file (reactos_io_file.c) ---- */
NT10_IO_API NTSTATUS IoCreateFile(void **file_handle, u32 access, void *oa, void *iosb, i64 *alloc_size, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, u32 unk);
NT10_IO_API NTSTATUS IoCreateFileEx(void **file_handle, u32 access, void *oa, void *iosb, i64 *alloc_size, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, void *ctx, u32 unk);
NT10_IO_API NTSTATUS IoCreateFileSpecifyDeviceObjectHint(void **file_handle, u32 access, void *oa, void *iosb, i64 *alloc_size, u32 attrs, u32 share, u32 disp, u32 opts, void *ea, u32 ealen, void *dev, u32 unk);
NT10_IO_API PFILE_OBJECT IoCreateStreamFileObject(PDEVICE_OBJECT dev);
NT10_IO_API PFILE_OBJECT IoCreateStreamFileObjectEx(PDEVICE_OBJECT dev, void *nul);
NT10_IO_API PFILE_OBJECT IoCreateStreamFileObjectEx2(PDEVICE_OBJECT dev, void *a, void *b);
NT10_IO_API PFILE_OBJECT IoCreateStreamFileObjectLite(PDEVICE_OBJECT dev);
NT10_IO_API NTSTATUS IoCheckShareAccess(u32 desired, u32 share, PFILE_OBJECT file, u8 update);
NT10_IO_API NTSTATUS IoCheckShareAccessEx(u32 desired, u32 share, PFILE_OBJECT file, u8 update, void *ctx);
NT10_IO_API void IoUpdateShareAccess(PFILE_OBJECT file, u32 share);
NT10_IO_API void IoRemoveShareAccess(PFILE_OBJECT file, void *access);
NT10_IO_API NTSTATUS IoSetShareAccess(u32 access, u32 share, PFILE_OBJECT file, void *access_out);
NT10_IO_API NTSTATUS IoSetShareAccessEx(u32 access, u32 share, PFILE_OBJECT file, void *access_out, u8 ignored);
NT10_IO_API u32 IoCheckDesiredAccess(void *access_state, u32 desired);
NT10_IO_API u32 IoCheckFunctionAccess(void *state, u8 major, u8 minor, void *type3, void *info, u8 mflag);
NT10_IO_API u32 IoCheckQuerySetFileInformation(u32 cls, u32 len, u8 set);
NT10_IO_API u32 IoCheckQuerySetVolumeInformation(u32 cls, u32 len, u8 set);
NT10_IO_API PFILE_OBJECT nt10_io_file_from_handle(u64 handle);
NT10_IO_API u64 nt10_io_file_handle_alloc(PFILE_OBJECT fo);
NT10_IO_API NTSTATUS nt10_io_close_handle(u64 handle);
NT10_IO_API u64 nt10_io_file_handle_dup(u64 handle);
NT10_IO_API NTSTATUS nt10_io_sys_create(const char *low_path, u64 access, u64 share, u64 disp, u64 opts, u64 attrs, u64 *out_handle, u64 *out_info);
NT10_IO_API NTSTATUS nt10_io_sys_create_ea(const char *low_path, u64 access, u64 share, u64 disp, u64 opts, u64 attrs, const void *ea, u32 ealen, u64 *out_handle, u64 *out_info);
NT10_IO_API NTSTATUS nt10_io_sys_open(const char *low_path, u64 access, u64 share, u64 opts, u64 *out_handle, u64 *out_info);
NT10_IO_API NTSTATUS nt10_io_read(PFILE_OBJECT fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
NT10_IO_API NTSTATUS nt10_io_write(PFILE_OBJECT fo, i64 *offset_ptr, void *buf, u32 len, u32 *done);
NT10_IO_API NTSTATUS nt10_io_query_info(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, u32 *done);
NT10_IO_API NTSTATUS nt10_io_set_info(PFILE_OBJECT fo, u32 cls, void *buf, u32 len);
NT10_IO_API NTSTATUS nt10_io_query_volume(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, u32 *done);
NT10_IO_API NTSTATUS nt10_io_device_ioctl(PFILE_OBJECT fo, u32 code, void *inbuf, u32 inlen, void *outbuf, u32 outlen, u32 *done);
NT10_IO_API NTSTATUS nt10_io_query_directory(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, void *name, u32 namelen, u32 *done, u8 restart);
NT10_IO_API NTSTATUS nt10_io_query_directory_ex(PFILE_OBJECT fo, u32 cls, void *buf, u32 len, void *name, u32 namelen, u32 *done, u8 restart, u8 single);
NT10_IO_API NTSTATUS nt10_io_query_full_attributes(const char *low_path, void *info, u32 len);
NT10_IO_API NTSTATUS nt10_io_query_attributes(const char *low_path, void *info, u32 len);
NT10_IO_API PFILE_OBJECT nt10_io_open_kernel_path(PDEVICE_OBJECT dev, const char *rel_path, u32 access, u32 share, u32 disp, u32 opts, u32 attrs, NTSTATUS *out_status, u32 *out_info);
NT10_IO_API NTSTATUS nt10_io_path_to_device(const char *low_path, PDEVICE_OBJECT *out_dev, char *rel_path, u32 rel_cap);

/* ---- RAMFS driver (reactos_ramfs.c) ---- */
NT10_IO_API void nt10_ramfs_init(void);
NT10_IO_API void nt10_ramfs_set_payload(u64 zip, u64 zipsz, u64 pth, u64 pthsz);
NT10_IO_API void nt10_ramfs_refresh_rootfs(void);
NT10_IO_API void nt10_ramfs_set_tree(const u8 *tree, u64 treesz);

/* ---- tests (reactos_io_selftest.c) ---- */
NT10_IO_API int nt10_io_selftest(void);

/* kernel helpers */
extern void *kmalloc(u64 size);
extern void kfree(void *p);
extern void kprintf(const char *fmt, ...);

#endif
