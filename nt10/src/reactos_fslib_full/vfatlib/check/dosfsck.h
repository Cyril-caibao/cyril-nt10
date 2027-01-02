/* dosfsck.h  -  Interface with vfatlib.h */

/* Redefine off_t as a 'long long' */
// typedef __int64 off_t;
#define off_t __int64

#include "common.h"
#include "fsck.fat.h"
#include "io.h"
#include "boot.h"
#include "check.h"
#include "fat.h"
#include "file.h"
#include "lfn.h"
