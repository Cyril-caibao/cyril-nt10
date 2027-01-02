/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS DNS Shared Library
 * FILE:        lib/dnslib/precomp.h
 * PURPOSE:     DNSLIB Precompiled Header
 */

#define _CRT_SECURE_NO_DEPRECATE
#define _WIN32_WINNT 0x502
#define WIN32_NO_STATUS

/* NT10 kernel port: socket/DNS type surface comes from reactos_dnslib_port.h. */
#include "reactos_dnslib_port.h"
#include "dnslib.h"
#include "windnsp.h"
