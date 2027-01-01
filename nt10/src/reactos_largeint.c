/* reactos_largeint.c — ReactOS sdk/lib/rtl/largeint.c ported to NT10.
 * Original ReactOS RTL large integer operations (see COPYING in ReactOS).
 * Adapted for NT10 freestanding ABI types.
 */
#include "reactos_port.h"
#undef NTAPI
#define NTAPI __declspec(dllexport)
#define DPRINT(...) ((void)0)
typedef union _RLARGE_INTEGER { LONGLONG QuadPart; struct { ULONG LowPart; LONG HighPart; } u; } RLARGE_INTEGER;
typedef union _RULARGE_INTEGER { ULONGLONG QuadPart; struct { ULONG LowPart; ULONG HighPart; } u; } RULARGE_INTEGER;
#define LARGE_INTEGER RLARGE_INTEGER
#define ULARGE_INTEGER RULARGE_INTEGER
#define PLARGE_INTEGER RLARGE_INTEGER *
#define PULARGE_INTEGER RULARGE_INTEGER *
typedef signed char CCHAR;
#define FASTCALL
/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlConvertLongToLargeInteger (
   LONG SignedInteger
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = SignedInteger;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlConvertUlongToLargeInteger (
   ULONG UnsignedInteger
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = UnsignedInteger;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlEnlargedIntegerMultiply (
   LONG Multiplicand,
   LONG Multiplier
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = (LONGLONG) Multiplicand * Multiplier;

   return RC;
}

/*
 * @implemented
 */
ULONG
NTAPI
RtlEnlargedUnsignedDivide (
   ULARGE_INTEGER Dividend,
   ULONG  Divisor,
   PULONG  Remainder
)
{
   if (Remainder)
      *Remainder = (ULONG)(Dividend.QuadPart % Divisor);

   return (ULONG)(Dividend.QuadPart / Divisor);
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlEnlargedUnsignedMultiply (
   ULONG Multiplicand,
   ULONG Multiplier
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = (ULONGLONG) Multiplicand * Multiplier;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlExtendedIntegerMultiply (
   LARGE_INTEGER Multiplicand,
   LONG  Multiplier
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = Multiplicand.QuadPart * Multiplier;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlExtendedLargeIntegerDivide (
   LARGE_INTEGER Dividend,
   ULONG  Divisor,
   PULONG  Remainder
)
{
   LARGE_INTEGER RC;

   if (Remainder)
      *Remainder = (ULONG)(Dividend.QuadPart % Divisor);

   RC.QuadPart = Dividend.QuadPart / Divisor;

   return RC;
}


/******************************************************************************
 * RtlExtendedMagicDivide
 *
 * Allows replacing a division by a longlong constant with a multiplication by
 * the inverse constant.
 *
 * RETURNS
 *  (Dividend * MagicDivisor) >> (64 + ShiftCount)
 *
 * NOTES
 *  If the divisor of a division is constant, the constants MagicDivisor and
 *  shift must be chosen such that
 *  MagicDivisor = 2^(64 + ShiftCount) / Divisor.
 *
 *  Then we have RtlExtendedMagicDivide(Dividend,MagicDivisor,ShiftCount) ==
 *  Dividend * MagicDivisor / 2^(64 + ShiftCount) == Dividend / Divisor.
 *
 *  The Parameter MagicDivisor although defined as LONGLONG is used as
 *  ULONGLONG.
 */

#define LOWER_32(A) ((A) & 0xffffffff)
#define UPPER_32(A) ((A) >> 32)

/*
 * @implemented
 */
LARGE_INTEGER NTAPI
RtlExtendedMagicDivide (LARGE_INTEGER Dividend,
                        LARGE_INTEGER MagicDivisor,
                        CCHAR ShiftCount)
{
   ULONGLONG dividend_high;
   ULONGLONG dividend_low;
   ULONGLONG inverse_divisor_high;
   ULONGLONG inverse_divisor_low;
   ULONGLONG ah_bl;
   ULONGLONG al_bh;
   LARGE_INTEGER result;
   BOOLEAN positive;

   if (Dividend.QuadPart < 0)
   {
      dividend_high = UPPER_32((ULONGLONG) -Dividend.QuadPart);
      dividend_low =  LOWER_32((ULONGLONG) -Dividend.QuadPart);
      positive = FALSE;
   }
   else
   {
      dividend_high = UPPER_32((ULONGLONG) Dividend.QuadPart);
      dividend_low =  LOWER_32((ULONGLONG) Dividend.QuadPart);
      positive = TRUE;
   }
   inverse_divisor_high = UPPER_32((ULONGLONG) MagicDivisor.QuadPart);
   inverse_divisor_low =  LOWER_32((ULONGLONG) MagicDivisor.QuadPart);

   ah_bl = dividend_high * inverse_divisor_low;
   al_bh = dividend_low * inverse_divisor_high;

   result.QuadPart =
      (LONGLONG) ((dividend_high * inverse_divisor_high +
                   UPPER_32(ah_bl) +
                   UPPER_32(al_bh) +
                   UPPER_32(LOWER_32(ah_bl) + LOWER_32(al_bh) +
                            UPPER_32(dividend_low * inverse_divisor_low))) >> ShiftCount);
   if (!positive)
   {
      result.QuadPart = -result.QuadPart;
   }

   return result;
}


/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerAdd (
   LARGE_INTEGER Addend1,
   LARGE_INTEGER Addend2
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = Addend1.QuadPart + Addend2.QuadPart;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerArithmeticShift (
   LARGE_INTEGER LargeInteger,
   CCHAR  ShiftCount
)
{
   LARGE_INTEGER RC;
   CHAR Shift;

   Shift = ShiftCount % 64;

   if (Shift < 32)
   {
      RC.QuadPart = LargeInteger.QuadPart >> Shift;
   }
   else
   {
      /* copy the sign bit */
      RC.u.HighPart = (LargeInteger.u.HighPart & 0x80000000);
      RC.u.LowPart = LargeInteger.u.HighPart >> Shift;
   }

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerDivide (
   LARGE_INTEGER Dividend,
   LARGE_INTEGER Divisor,
   PLARGE_INTEGER Remainder
)
{
   LARGE_INTEGER RC;

   if (Remainder)
      Remainder->QuadPart = Dividend.QuadPart % Divisor.QuadPart;

   RC.QuadPart = Dividend.QuadPart / Divisor.QuadPart;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerNegate (
   LARGE_INTEGER Subtrahend
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = - Subtrahend.QuadPart;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerShiftLeft (
   LARGE_INTEGER LargeInteger,
   CCHAR  ShiftCount
)
{
   LARGE_INTEGER RC;
   CCHAR Shift;

   Shift = ShiftCount % 64;
   RC.QuadPart = LargeInteger.QuadPart << Shift;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerShiftRight (
   LARGE_INTEGER LargeInteger,
   CCHAR  ShiftCount
)
{
   LARGE_INTEGER RC;
   CCHAR Shift;

   Shift = ShiftCount % 64;
   RC.QuadPart = LargeInteger.QuadPart >> Shift;

   return RC;
}

/*
 * @implemented
 */
LARGE_INTEGER
NTAPI
RtlLargeIntegerSubtract (
   LARGE_INTEGER Minuend,
   LARGE_INTEGER Subtrahend
)
{
   LARGE_INTEGER RC;

   RC.QuadPart = Minuend.QuadPart - Subtrahend.QuadPart;

   return RC;
}

/* EOF */

int reactos_largeint_selftest(void)
{
    RLARGE_INTEGER li, r, rem;
    int ok = 1;
    ULONG urem = 0;
    LARGE_INTEGER a, b;

    li = RtlConvertLongToLargeInteger(-12345);
    if (li.QuadPart != -12345) ok = 0;
    li = RtlConvertUlongToLargeInteger(0x80000000u);
    if (li.QuadPart != 0x80000000LL) ok = 0;
    li = RtlEnlargedIntegerMultiply(-100000, 100000);
    if (li.QuadPart != -10000000000LL) ok = 0;
    li = RtlEnlargedUnsignedMultiply(0xFFFFFFFFu, 0xFFFFFFFFu);
    if (li.QuadPart != 0xFFFFFFFE00000001ULL) ok = 0;

    li.QuadPart = 0x123456789ULL;
    if (RtlEnlargedUnsignedDivide(*(RULARGE_INTEGER *)&li, 0x1000, &urem) != 0x123456u || urem != 0x789u) ok = 0;

    li = RtlExtendedIntegerMultiply(li, -3);
    if (li.QuadPart != -0x369D0369BLL) ok = 0; /* 0x123456789 * -3 */
    li.QuadPart = -100;
    li = RtlExtendedLargeIntegerDivide(li, 7, &urem);
    if (li.QuadPart != -14 || (long)urem != -2) ok = 0;

    li.QuadPart = 1000;
    rem.QuadPart = 0x8000000000000000ULL;
    r = RtlExtendedMagicDivide(li, rem, 0);
    if (r.QuadPart != 500) ok = 0;

    a = RtlConvertLongToLargeInteger(1LL << 30);
    b = RtlLargeIntegerAdd(a, a);
    if (b.QuadPart != (1LL << 31)) ok = 0;
    b = RtlLargeIntegerSubtract(b, a);
    if (b.QuadPart != (1LL << 30)) ok = 0;
    b = RtlLargeIntegerNegate(a);
    if (b.QuadPart != -(1LL << 30)) ok = 0;
    b = RtlLargeIntegerShiftLeft(a, 3);
    if (b.QuadPart != (1LL << 33)) ok = 0;
    b = RtlLargeIntegerShiftRight(b, 3);
    if (b.QuadPart != (1LL << 30)) ok = 0;
    li.QuadPart = -16;
    b = RtlLargeIntegerArithmeticShift(li, 2);
    if (b.QuadPart != -4) ok = 0;
    a.QuadPart = 1000; b.QuadPart = 7;
    r = RtlLargeIntegerDivide(a, b, &rem);
    if (r.QuadPart != 142 || rem.QuadPart != 6) ok = 0;

    kprintf("[reactos-port] RTL large integer arithmetic (add/sub/mul/div/shift/magic divide) : %s\n",
            ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
