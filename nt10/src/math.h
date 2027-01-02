#ifndef NT10_ROS_SHIM_MATH_H
#define NT10_ROS_SHIM_MATH_H
#include <stddef.h>
typedef double double_t;
typedef float float_t;
#ifdef __cplusplus
extern "C" {
#endif
#define HUGE_VAL (__builtin_huge_val())
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
double fabs(double x);
double floor(double x);
double ceil(double x);
double sqrt(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double pow(double x, double y);
double exp(double x);
double log(double x);
double log10(double x);
double fmod(double x, double y);
float fabsf(float x);
float floorf(float x);
float ceilf(float x);
float sqrtf(float x);
float sinf(float x);
float cosf(float x);
#ifdef __cplusplus
}
#endif
#endif
