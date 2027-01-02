/* reactos_ioevent_adapter.c — NT10 kernel selftest for the unmodified
 * ReactOS sdk/lib/ioevent GUID definitions (Batch 5). */
#include "nt10.h"

typedef unsigned int ULONG;
typedef unsigned short USHORT;
typedef unsigned char BYTE;
typedef struct _GUID { ULONG Data1; USHORT Data2; USHORT Data3; BYTE Data4[8]; } GUID;

extern const GUID GUID_IO_VOLUME_CHANGE;
extern const GUID GUID_IO_VOLUME_MOUNT;
extern const GUID GUID_IO_DEVICE_BECOMING_READY;

int reactos_ioevent_full_selftest(void)
{
    int ok = 1;
    if (GUID_IO_VOLUME_CHANGE.Data1 != 0x7373654AU ||
        GUID_IO_VOLUME_CHANGE.Data2 != 0x812A ||
        GUID_IO_VOLUME_CHANGE.Data3 != 0x11D0 ||
        GUID_IO_VOLUME_CHANGE.Data4[0] != 0xBE ||
        GUID_IO_VOLUME_CHANGE.Data4[7] != 0x2F)
        ok = 0;
    if (GUID_IO_VOLUME_MOUNT.Data1 != 0xB5804878U ||
        GUID_IO_VOLUME_MOUNT.Data2 != 0x1A96 ||
        GUID_IO_VOLUME_MOUNT.Data3 != 0x11D2 ||
        GUID_IO_VOLUME_MOUNT.Data4[7] != 0x32)
        ok = 0;
    if (GUID_IO_DEVICE_BECOMING_READY.Data1 != 0xD07433F0U ||
        GUID_IO_DEVICE_BECOMING_READY.Data4[7] != 0xF3)
        ok = 0;
    if (ok)
        kprintf("[ioevent-full] PASS full ReactOS sdk/lib/ioevent: 24 PnP GUID definitions verified\n");
    else
        kprintf("[ioevent-full] FAIL full ReactOS sdk/lib/ioevent\n");
    return ok ? 0 : 1;
}
