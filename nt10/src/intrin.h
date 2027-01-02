#ifndef NT10_ROS_SHIM_INTRIN_H
#define NT10_ROS_SHIM_INTRIN_H
#ifdef __cplusplus
extern "C" {
#endif
void __debugbreak(void);
void __nop(void);
void __int2c(void);
unsigned __int64 __rdtsc(void);
short _InterlockedOr16(short volatile *value, short mask);
short _InterlockedAnd16(short volatile *value, short mask);
short _InterlockedIncrement16(short volatile *value);
short _InterlockedDecrement16(short volatile *value);
short _InterlockedExchange16(short volatile *target, short value);
short _InterlockedCompareExchange16(short volatile *dest, short exch, short comp);
long _InterlockedOr(long volatile *value, long mask);
long _InterlockedAnd(long volatile *value, long mask);
long _InterlockedIncrement(long volatile *value);
long _InterlockedDecrement(long volatile *value);
long _InterlockedExchange(long volatile *target, long value);
long _InterlockedCompareExchange(long volatile *dest, long exch, long comp);
long _InterlockedExchangeAdd(long volatile *addend, long value);
void *_InterlockedCompareExchangePointer(void *volatile *dest, void *exch, void *comp);
void *_InterlockedExchangePointer(void *volatile *target, void *value);
#ifdef __cplusplus
}
#endif
#endif
