/* reactos_com.h — NT10 kernel COM/WinRT activation core (selective port of
 * ReactOS ole32 compobj class registration/activation semantics). */
#ifndef NT10_REACTOS_COM_H
#define NT10_REACTOS_COM_H

#include "compat_abi.h"

#ifndef S_OK
#define S_OK ((int)0)
#endif
#define COM_E_NOINTERFACE          ((int)0x80004002u)
#define COM_CLASS_E_CLASSNOTAVAILABLE ((int)0x80040111u)
#define COM_E_INVALIDARG           ((int)0x80070057u)
#define COM_E_OUTOFMEMORY          ((int)0x8007000Eu)
#define COM_E_UNEXPECTED           ((int)0x8001FFFFu)

typedef int (*com_create_instance_fn)(const GUID *clsid, const GUID *iid,
                                      void **out, void *ctx);

int com_guid_from_string(const char *s, GUID *out);
int com_guid_to_string(const GUID *g, char *buf, unsigned int len);
int com_guid_equal(const GUID *a, const GUID *b);

int com_register_class(const GUID *clsid, const char *progid,
                       com_create_instance_fn create, void *ctx,
                       unsigned int *cookie_out);
int com_revoke_class(unsigned int cookie);
int com_clsid_from_progid(const char *progid, GUID *clsid);
int com_progid_from_clsid(const GUID *clsid, char *buf, unsigned int len);
int com_create_instance(const GUID *clsid, const GUID *iid, void **out);
int com_get_class_object(const GUID *clsid, const GUID *iid, void **out);
unsigned int com_class_count(void);

/* WinRT activation (RoInitialize/RoUninitialize/RoGetActivationFactory model) */
int com_winrt_initialize(void);
int com_winrt_uninitialize(void);
int com_winrt_is_initialized(void);
int com_register_activatable_class(const char *class_name,
                                   com_create_instance_fn create, void *ctx);
int com_get_activation_factory(const char *class_name, const GUID *iid, void **out);

int reactos_com_selftest(void);

#endif
