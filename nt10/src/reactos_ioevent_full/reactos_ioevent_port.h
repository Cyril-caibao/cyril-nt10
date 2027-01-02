/* reactos_ioevent_port.h — NT10 kernel-side compatibility shim for the
 * unmodified ReactOS sdk/lib/ioevent PnP event GUID library (Batch 5). */
#ifndef REACTOS_IOEVENT_PORT_H
#define REACTOS_IOEVENT_PORT_H

#include "nt10.h"

typedef unsigned int ULONG;
typedef int LONG;
typedef unsigned short USHORT;
typedef unsigned char UCHAR;
typedef unsigned char BYTE;
typedef int BOOL;
typedef unsigned long long ULONG_PTR, DWORD_PTR;
typedef unsigned long long LARGE_INTEGER;

typedef struct _GUID {
    ULONG Data1;
    USHORT Data2;
    USHORT Data3;
    BYTE Data4[8];
} GUID, *PGUID;

#ifndef DEFINE_GUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    const GUID name = { (ULONG)(l), (USHORT)(w1), (USHORT)(w2), \
                        { (BYTE)(b1), (BYTE)(b2), (BYTE)(b3), (BYTE)(b4), \
                          (BYTE)(b5), (BYTE)(b6), (BYTE)(b7), (BYTE)(b8) } }
#endif

#include "ioevent.h"

#endif
