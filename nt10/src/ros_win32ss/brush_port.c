/*
 * C port of ReactOS win32ss/gdi/ntgdi/brush.cpp for the NT10 freestanding
 * kernel build (the shared build script compiles .c files only).
 * Logic is kept 1:1 with the upstream C++ implementation; only C++ class
 * syntax is lowered to explicit struct operations.
 */

#define _WIN32K_ 1
#define LANGPACK 1
#define __REACTOS__ 1
#define _AMD64_ 1
#define _WIN32_WINNT 0x0502
#define DXGKDDI_INTERFACE_VERSION 0x1052
#define _NTOSKRNL_ 1
#define _NTSYSTEM_ 1
#define _NTHALDLL_ 1
#pragma clang attribute push(__attribute__((minsize)), apply_to=function)
#include <win32k.h>
#include "../reactos_win32ss_full/gdi/ntgdi/brush.h"

extern PGDI_POOL GetBrushAttrPool(VOID);

static VOID
BrushInitialize(
    _In_ PBRUSH pbr,
    _In_ GDILOOBJTYPE loobjtype)
{
    pbr->BaseObject.hHmgr = (HGDIOBJ)(ULONG_PTR)loobjtype;
    pbr->BaseObject.cExclusiveLock = 0;
    pbr->BaseObject.ulShareCount = 1;
    pbr->BaseObject.BaseFlags = 0;
    DBG_INITLOG(&pbr->BaseObject.slhLog);
    DBG_LOGEVENT(&pbr->BaseObject.slhLog, EVENT_ALLOCATE, 0);
}

static PBRUSH
BrushConstructor(
    _In_ FLONG flAttrs,
    _In_ COLORREF crColor,
    _In_ ULONG iHatch,
    _In_opt_ HBITMAP hbmPattern,
    _In_opt_ PVOID pvClient,
    _In_ GDILOOBJTYPE loobjtype)
{
    static ULONG ulGlobalBrushUnique = 0;
    PBRUSH pbr;

    pbr = (PBRUSH)ExAllocatePoolWithTag(PagedPool,
                                        sizeof(BRUSH),
                                        GDITAG_HMGR_BRUSH_TYPE);
    if (pbr == NULL)
        return NULL;

    RtlZeroMemory(pbr, sizeof(BRUSH));
    BrushInitialize(pbr, loobjtype);

    pbr->ulBrushUnique = InterlockedIncrementUL(&ulGlobalBrushUnique);
    pbr->pBrushAttr = &pbr->BrushAttr;
    pbr->flAttrs = flAttrs;
    pbr->iHatch = iHatch;
    pbr->hbmPattern = hbmPattern;
    pbr->hbmClient = (HBITMAP)pvClient;
    pbr->pBrushAttr->lbColor = crColor;

    pbr->ptOrigin.x = 0;
    pbr->ptOrigin.y = 0;
    pbr->bCacheGrabbed = FALSE;
    pbr->crBack = 0;
    pbr->crFore = 0;
    pbr->ulPalTime = 0;
    pbr->ulSurfTime = 0;
    pbr->pvRBrush = NULL;
    pbr->hdev = NULL;
    pbr->dwStyleCount = 0;
    pbr->pStyle = NULL;

    return pbr;
}

static VOID
BrushDestructor(
    _In_ PBRUSH pbr)
{
    if (pbr->pBrushAttr != &pbr->BrushAttr)
    {
        GdiPoolFree(GetBrushAttrPool(), pbr->pBrushAttr);
    }

    if (pbr->hbmPattern != NULL && GreIsHandleValid(pbr->hbmPattern))
    {
        GreSetBitmapOwner(pbr->hbmPattern, GDI_OBJ_HMGR_POWNED);
        GreDeleteObject(pbr->hbmPattern);
    }

    if ((pbr->pStyle != NULL) && !(pbr->flAttrs & BR_IS_DEFAULTSTYLE))
    {
        ExFreePoolWithTag(pbr->pStyle, GDITAG_PENSTYLE);
    }
}

static VOID
BrushDelete(
    _In_ PBRUSH pbr)
{
    BrushDestructor(pbr);
    ExFreePool(pbr);
}

static VOID
BrushReleaseAttribute(
    _In_ PBRUSH pbr)
{
    if (pbr->pBrushAttr != &pbr->BrushAttr)
    {
        pbr->BrushAttr = *pbr->pBrushAttr;
        GdiPoolFree(GetBrushAttrPool(), pbr->pBrushAttr);
        pbr->pBrushAttr = &pbr->BrushAttr;
    }
}

static BOOL
BrushAllocateAttr(
    _In_ PBRUSH pbr)
{
    PBRUSH_ATTR pBrushAttr;

    NT_ASSERT(pbr->pBrushAttr == &pbr->BrushAttr);

    pBrushAttr = (PBRUSH_ATTR)GdiPoolAllocate(GetBrushAttrPool());
    if (pBrushAttr == NULL)
    {
        ERR("Could not allocate brush attr\n");
        return FALSE;
    }

    pbr->pBrushAttr = pBrushAttr;
    *pbr->pBrushAttr = pbr->BrushAttr;
    GDIOBJ_vSetObjectAttr((POBJ)pbr, pbr->pBrushAttr);

    return TRUE;
}

static VOID
BrushSetSolidColor(
    _In_ PBRUSH pbr,
    _In_ COLORREF crColor)
{
    NT_ASSERT(pbr->flAttrs & BR_IS_SOLID);

    pbr->pBrushAttr->lbColor = crColor & 0xFFFFFF;
    pbr->ulPalTime = (ULONG)-1;
    pbr->ulSurfTime = (ULONG)-1;
}

static HBITMAP
BrushGetBitmapHandle(
    _In_ PBRUSH pbr,
    _Out_ PUINT puUsage)
{
    *puUsage = (pbr->flAttrs & BR_IS_DIBPALCOLORS) ? DIB_PAL_COLORS :
               (pbr->flAttrs & BR_IS_DIBPALINDICES) ? DIB_PAL_INDICES :
               DIB_RGB_COLORS;

    return pbr->hbmPattern;
}

static UINT
BrushGetObject(
    _In_ PBRUSH pbr,
    _In_ UINT cjSize,
    _Out_bytecap_(cjSize) PLOGBRUSH plb)
{
    if (plb == NULL)
        return sizeof(LOGBRUSH);

    if (cjSize == 0)
        return 0;

    plb->lbColor = pbr->BrushAttr.lbColor;

    if (pbr->flAttrs & BR_IS_SOLID)
    {
        plb->lbStyle = BS_SOLID;
        plb->lbHatch = 0;
    }
    else if (pbr->flAttrs & BR_IS_HATCH)
    {
        plb->lbStyle = BS_HATCHED;
        plb->lbHatch = pbr->iHatch;
    }
    else if (pbr->flAttrs & BR_IS_DIB)
    {
        plb->lbStyle = BS_DIBPATTERN;
        plb->lbHatch = (ULONG_PTR)pbr->hbmClient;
    }
    else if (pbr->flAttrs & BR_IS_BITMAP)
    {
        plb->lbStyle = BS_PATTERN;
        plb->lbHatch = (ULONG_PTR)pbr->hbmClient;
    }
    else if (pbr->flAttrs & BR_IS_NULL)
    {
        plb->lbStyle = BS_NULL;
        plb->lbHatch = 0;
    }
    else
    {
        NT_ASSERT(FALSE);
    }

    return sizeof(LOGBRUSH);
}

static VOID
BrushUnlock(
    _In_ PBRUSH pbr)
{
    if (pbr->BaseObject.cExclusiveLock > 0)
        GDIOBJ_vUnlockObject((POBJ)pbr);
    else
        GDIOBJ_vDereferenceObject((POBJ)pbr);
}

static PBRUSH
BrushLockAny(
    _In_ HBRUSH hbr)
{
    return (PBRUSH)GDIOBJ_ShareLockObj((HGDIOBJ)hbr, GDILoObjType_LO_BRUSH_TYPE);
}

static HBRUSH
CreateBrushInternal(
    _In_ ULONG flAttrs,
    _In_ COLORREF crColor,
    _In_ ULONG iHatch,
    _In_opt_ HBITMAP hbmPattern,
    _In_opt_ PVOID pvClient)
{
    ULONG owner;
    PBRUSH pbr;
    HBRUSH hbr;

    NT_ASSERT(((flAttrs & BR_IS_BITMAP) == 0) || (hbmPattern != NULL));

    pbr = BrushConstructor(flAttrs, crColor, iHatch, hbmPattern, pvClient,
                           GDILoObjType_LO_BRUSH_TYPE);
    if (pbr == NULL)
    {
        ERR("Failed to allocate a brush\n");
        GreSetBitmapOwner(hbmPattern, GDI_OBJ_HMGR_POWNED);
        GreDeleteObject(hbmPattern);
        return NULL;
    }

    if (!(flAttrs & BR_IS_GLOBAL))
    {
        if (!BrushAllocateAttr(pbr))
        {
            ERR("Failed to allocate brush attribute\n");
            BrushDelete(pbr);
            return NULL;
        }
    }

    owner = (flAttrs & BR_IS_GLOBAL) ? GDI_OBJ_HMGR_PUBLIC :
                                       GDI_OBJ_HMGR_POWNED;

    hbr = (HBRUSH)GDIOBJ_hInsertObject((POBJ)pbr, owner);
    if (hbr == NULL)
    {
        ERR("Failed to insert brush\n");
        BrushDelete(pbr);
        return NULL;
    }

    BrushUnlock(pbr);
    return hbr;
}

VOID
NTAPI
BRUSH_vDeleteObject(
    PVOID pvObject)
{
    PBRUSH pbr = (PBRUSH)pvObject;
    NT_ASSERT((GDI_HANDLE_GET_TYPE(pbr->BaseObject.hHmgr) == GDILoObjType_LO_BRUSH_TYPE) ||
              (GDI_HANDLE_GET_TYPE(pbr->BaseObject.hHmgr) == GDILoObjType_LO_PEN_TYPE) ||
              (GDI_HANDLE_GET_TYPE(pbr->BaseObject.hHmgr) == GDILoObjType_LO_EXTPEN_TYPE));
    BrushDelete(pbr);
}

INT
FASTCALL
BRUSH_GetObject(
    PBRUSH pbr,
    INT cjBuffer,
    LPLOGBRUSH plbBuffer)
{
    return (INT)BrushGetObject(pbr, (UINT)cjBuffer, plbBuffer);
}

HBRUSH
NTAPI
IntGdiCreateNullBrush(
    VOID)
{
    return CreateBrushInternal(BR_IS_NULL | BR_IS_GLOBAL, 0, 0, NULL, NULL);
}

HBRUSH
APIENTRY
IntGdiCreateSolidBrush(
    COLORREF crColor)
{
    return CreateBrushInternal(BR_IS_SOLID | BR_IS_GLOBAL,
                               crColor,
                               0,
                               NULL,
                               NULL);
}

HBRUSH
NTAPI
IntGdiCreatePatternBrush(
    HBITMAP hbmPattern)
{
    NT_ASSERT(hbmPattern != NULL);
    GreSetBitmapOwner(hbmPattern, GDI_OBJ_HMGR_PUBLIC);
    return CreateBrushInternal(BR_IS_BITMAP | BR_IS_GLOBAL,
                               0,
                               0,
                               hbmPattern,
                               NULL);
}

VOID
NTAPI
IntGdiSetSolidBrushColor(
    _In_ HBRUSH hbr,
    _In_ COLORREF crColor)
{
    PBRUSH pbr;

    pbr = BrushLockAny(hbr);
    if (pbr == NULL)
    {
        ERR("Failed to lock brush %p\n", hbr);
        return;
    }

    BrushSetSolidColor(pbr, crColor);
    BrushUnlock(pbr);
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiCreateSolidBrush(
    _In_ COLORREF crColor,
    _In_opt_ HBRUSH hbr)
{
    if (hbr != NULL)
    {
        WARN("hbr is not supported, ignoring\n");
    }

    return CreateBrushInternal(BR_IS_SOLID, crColor, 0, NULL, NULL);
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiCreateHatchBrushInternal(
    _In_ ULONG iHatch,
    _In_ COLORREF crColor,
    _In_ BOOL bPen)
{
    FLONG flAttr;

    if (bPen)
    {
        WARN("bPen is not supported, ignoring\n");
    }

    if (iHatch < HS_DDI_MAX)
    {
        flAttr = BR_IS_HATCH;
    }
    else if (iHatch < HS_API_MAX)
    {
        flAttr = BR_IS_SOLID;
    }
    else
    {
        ERR("Invalid iHatch: %lu\n", iHatch);
        return NULL;
    }

    return CreateBrushInternal(flAttr, crColor, iHatch, NULL, NULL);
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiCreatePatternBrushInternal(
    _In_ HBITMAP hbmClient,
    _In_ BOOL bPen,
    _In_ BOOL b8X8)
{
    HBITMAP hbmPattern;

    if (b8X8)
        WARN("b8X8 is not supported, ignoring\n");
    if (bPen)
        WARN("bPen is not supported, ignoring\n");

    hbmPattern = BITMAP_CopyBitmap(hbmClient);
    if (hbmPattern == NULL)
    {
        ERR("Failed to copy the bitmap %p\n", hbmPattern);
        return NULL;
    }

    return CreateBrushInternal(BR_IS_BITMAP, 0, 0, hbmPattern, hbmClient);
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiCreateDIBBrush(
    _In_reads_bytes_(cj) PVOID pv,
    _In_ FLONG uUsage,
    _In_ UINT cj,
    _In_ BOOL b8X8,
    _In_ BOOL bPen,
    _In_ PVOID pvClient)
{
    PVOID pvPackedDIB;
    FLONG flAttrs;
    HBITMAP hbm;
    HBRUSH hbr = NULL;

    if (b8X8)
        WARN("b8X8 is not supported, ignoring\n");
    if (bPen)
        WARN("bPen is not supported, ignoring\n");

    if (uUsage > DIB_PAL_INDICES)
    {
        ERR("Invalid uUsage value: %lu\n", uUsage);
        EngSetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    pvPackedDIB = ExAllocatePoolWithTag(PagedPool, cj, GDITAG_TEMP);
    if (pvPackedDIB == NULL)
    {
        ERR("Failed to allocate temp buffer of %u bytes\n", cj);
        return NULL;
    }

    _SEH2_TRY
    {
        ProbeForRead(pv, cj, 1);
        RtlCopyMemory(pvPackedDIB, pv, cj);
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ERR("Got exception, pv = %p, cj = %lu\n", pv, cj);
        goto cleanup;
    }
    _SEH2_END;

    flAttrs = BR_IS_BITMAP | BR_IS_DIB;

    if (uUsage == DIB_PAL_COLORS)
    {
        flAttrs |= BR_IS_DIBPALCOLORS;
        uUsage = DIB_PAL_BRUSHHACK;
    }
    else if (uUsage == DIB_PAL_INDICES)
    {
        flAttrs |= BR_IS_DIBPALINDICES;
        flAttrs |= BR_IS_NULL;
    }

    hbm = GreCreateDIBitmapFromPackedDIB(pvPackedDIB, cj, uUsage);
    if (hbm == NULL)
    {
        ERR("Failed to create bitmap from DIB\n");
        goto cleanup;
    }

    hbr = CreateBrushInternal(flAttrs, 0, 0, hbm, pvClient);

cleanup:
    ExFreePoolWithTag(pvPackedDIB, GDITAG_TEMP);
    return hbr;
}

__kernel_entry
HBITMAP
APIENTRY
NtGdiGetObjectBitmapHandle(
    _In_ HBRUSH hbr,
    _Out_ UINT *piUsage)
{
    PBRUSH pbr;
    HBITMAP hbm;
    UINT uUsage;

    pbr = (PBRUSH)GDIOBJ_ShareLockObj((HGDIOBJ)hbr, GDILoObjType_LO_BRUSH_TYPE);
    if (pbr == NULL)
    {
        ERR("Failed to lock brush %p\n", hbr);
        return NULL;
    }

    hbm = BrushGetBitmapHandle(pbr, &uUsage);
    BrushUnlock(pbr);

    _SEH2_TRY
    {
        ProbeForWrite(piUsage, sizeof(*piUsage), 1);
        *piUsage = uUsage;
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        ERR("Got exception! piUsage = %p\n", piUsage);
        hbm = NULL;
    }
    _SEH2_END;

    return hbm;
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiSetBrushAttributes(
    _In_ HBRUSH hbr,
    _In_ DWORD dwFlags)
{
    PBRUSH pbr;
    if (dwFlags & SC_BB_STOCKOBJ)
    {
        if (GDIOBJ_ConvertToStockObj((HGDIOBJ*)&hbr))
        {
            pbr = BrushLockAny(hbr);
            if (pbr == NULL)
            {
                ERR("Failed to lock brush %p\n", hbr);
                return NULL;
            }
            BrushReleaseAttribute(pbr);
            BrushUnlock(pbr);
            return hbr;
        }
    }
    return NULL;
}

__kernel_entry
HBRUSH
APIENTRY
NtGdiClearBrushAttributes(
    _In_ HBRUSH hbr,
    _In_ DWORD dwFlags)
{
    PBRUSH pbr;
    if (dwFlags & SC_BB_STOCKOBJ)
    {
        if (GDIOBJ_ConvertFromStockObj((HGDIOBJ*)&hbr))
        {
            pbr = BrushLockAny(hbr);
            if (pbr == NULL)
            {
                ERR("Failed to lock brush %p\n", hbr);
                return NULL;
            }
            if (!BrushAllocateAttr(pbr))
            {
                ERR("Failed to allocate brush attribute\n");
            }
            BrushUnlock(pbr);
            return hbr;
        }
    }
    return NULL;
}

#pragma clang attribute pop
