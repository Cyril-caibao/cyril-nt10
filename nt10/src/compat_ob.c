/* compat_ob.c — NT10 object manager (Ob*) compatibility exports in PAGEHDLS. */
#include "nt10.h"
#include "compat_abi.h"

#define EXPORT __declspec(dllexport)

#pragma code_seg("PAGEHDLS")

u64 ObReferenceObject(void *obj) { return (u64)obj; }
EXPORT void ObDereferenceObject(void *obj) { (void)obj; }
EXPORT u64 ObfReferenceObject(void *obj) { return (u64)obj; }
EXPORT void ObfDereferenceObject(void *obj) { (void)obj; }
EXPORT u64 ObfReferenceObjectWithTag(void *obj, u32 tag) { (void)tag; return (u64)obj; }
EXPORT void ObfDereferenceObjectWithTag(void *obj, u32 tag) { (void)obj; (void)tag; }
EXPORT void ObDereferenceObjectDeferDelete(void *obj) { (void)obj; }
EXPORT void ObDereferenceObjectDeferDeleteWithTag(void *obj, u32 tag) { (void)obj; (void)tag; }
EXPORT u64 ObReferenceObjectSafe(void *obj) { return (u64)obj; }
EXPORT u64 ObReferenceObjectSafeWithTag(void *obj, u32 tag) { (void)tag; return (u64)obj; }
EXPORT u32 ObReferenceObjectByHandle(void *handle, u32 access, void *type, u8 mode, void **obj, void *info)
{
    (void)handle; (void)access; (void)type; (void)mode; (void)info;
    if (obj) *obj = 0;
    return STATUS_INVALID_HANDLE;
}
EXPORT u32 ObReferenceObjectByHandleWithTag(void *handle, u32 access, void *type, u8 mode, u32 tag, void **obj, void *info)
{
    (void)tag;
    return ObReferenceObjectByHandle(handle, access, type, mode, obj, info);
}
EXPORT u32 ObReferenceObjectByPointer(void *obj, u32 access, void *type, u8 mode)
{
    (void)access; (void)type; (void)mode;
    return obj ? 0 : STATUS_INVALID_PARAMETER;
}
EXPORT u32 ObReferenceObjectByPointerWithTag(void *obj, u32 access, void *type, u8 mode, u32 tag)
{
    (void)tag;
    return ObReferenceObjectByPointer(obj, access, type, mode);
}
EXPORT u32 ObCloseHandle(void *handle, u8 mode)
{
    (void)handle; (void)mode;
    return STATUS_INVALID_HANDLE;
}
EXPORT u32 ObOpenObjectByPointer(void *obj, u32 attrs, void *access, u32 access_mask, void *type, u8 mode, void **out)
{
    (void)attrs; (void)access; (void)access_mask; (void)type; (void)mode;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = obj;
    return obj ? 0 : STATUS_INVALID_PARAMETER;
}
EXPORT u32 ObOpenObjectByName(void *attrib, void *type, void *access, u32 access_mask, void *access_state, void *opt, void **out)
{
    (void)attrib; (void)type; (void)access; (void)access_mask; (void)access_state; (void)opt;
    if (out) *out = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 ObOpenObjectByNameEx(void *attrib, void *type, void *access, u32 access_mask, void *access_state, void *opt, u32 flags, void **out)
{
    (void)flags;
    return ObOpenObjectByName(attrib, type, access, access_mask, access_state, opt, out);
}
EXPORT u32 ObQueryNameString(void *obj, void *name, u32 len, u32 *ret)
{
    (void)obj; (void)name; (void)len;
    if (ret) *ret = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u32 ObQueryNameInfo(void *obj, void *info)
{
    (void)obj;
    if (info) memset(info, 0, 8);
    return 0;
}
EXPORT u64 ObGetObjectType(void *obj) { (void)obj; return 0; }
EXPORT u32 ObCreateObject(u8 mode, void *type, void *attrib, u32 access, u64 size, u64 a6, void **out)
{
    (void)mode; (void)type; (void)attrib; (void)access; (void)size; (void)a6;
    if (out) *out = 0;
    return STATUS_NOT_IMPLEMENTED;
}
EXPORT u8 ObIsKernelHandle(void *handle, u8 mode)
{
    (void)mode;
    /* NT10 does not have user handles; kernel handles are represented above 0x10000 */
    return (u64)handle >= 0x10000;
}
EXPORT u32 ObGetFilterVersion(void) { return 1; }
EXPORT u8 ObFindHandleForObject(void *proc, void *obj, void *type, void *info, void **out)
{
    (void)proc; (void)obj; (void)type; (void)info;
    if (out) *out = 0;
    return 0;
}
EXPORT u64 ObGetObjectSecurity(void *obj, void **sd, u64 *a3) { (void)obj; if (sd) *sd = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObReleaseObjectSecurity(void *sd, u64 a2) { (void)sd; (void)a2; return 0; }
EXPORT u64 ObReferenceSecurityDescriptor(void *sd, u32 tag) { (void)tag; return (u64)sd; }
EXPORT u64 ObDereferenceSecurityDescriptor(void *sd, u32 tag) { (void)sd; (void)tag; return 0; }
EXPORT u64 ObAssignSecurity(void *sd, void *obj, void *type) { (void)sd; (void)obj; (void)type; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObCheckObjectAccess(void *obj, void *ctx, u8 a3, u8 a4, void **a5) { (void)obj; (void)ctx; (void)a3; (void)a4; if (a5) *a5 = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObCheckCreateObjectAccess(void *obj, u32 a2, void *ctx, void *a4, u8 a5, void **a6) { (void)obj; (void)a2; (void)ctx; (void)a4; (void)a5; if (a6) *a6 = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObDeleteCapturedInsertInfo(void *info) { (void)info; return 0; }
EXPORT u64 ObMakeTemporaryObject(void *obj) { (void)obj; return 0; }
EXPORT u64 ObRegisterCallbacks(void *reg, void **handle) { (void)reg; if (handle) *handle = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT void ObUnRegisterCallbacks(void *handle) { (void)handle; }
EXPORT void ObSetHandleAttributes(void *handle, void *attrs, u8 mode) { (void)handle; (void)attrs; (void)mode; }
EXPORT u64 ObWaitForSingleObject(void *handle, u32 ms, u8 alertable, u8 mode) { (void)handle; (void)ms; (void)alertable; (void)mode; return STATUS_NOT_IMPLEMENTED; }
EXPORT u64 ObWaitForMultipleObjects(u32 count, void *handles, u32 ms, u8 alertable, u8 mode, void *state)
{
    (void)count; (void)handles; (void)ms; (void)alertable; (void)mode; (void)state;
    return STATUS_NOT_IMPLEMENTED;
}

#pragma code_seg()
