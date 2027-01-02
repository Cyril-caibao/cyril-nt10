/* reactos_registry.h — NT10 kernel registry core (selective ReactOS config port). */
#ifndef NT10_REACTOS_REGISTRY_H
#define NT10_REACTOS_REGISTRY_H
#include "compat_abi.h"

typedef struct nt10_reg_key NT10_REG_KEY;

typedef struct {
    u32 subkeys;
    u32 values;
    u32 max_name_len;
    u32 max_class_len;
    u32 max_value_name_len;
    u32 max_value_data_len;
    u32 name_len;
    i64 last_write;
} NT10_REG_STATS;

void nt10_reg_init(void);
NT10_REG_KEY *nt10_reg_root(void);
NT10_REG_KEY *nt10_reg_lookup(NT10_REG_KEY *base, const WCHAR *path, u32 path_bytes, u8 case_insensitive);
NT10_REG_KEY *nt10_reg_create(NT10_REG_KEY *base, const WCHAR *path, u32 path_bytes, u8 case_insensitive, u32 *disposition);
u32 nt10_reg_delete_key(NT10_REG_KEY *key, u8 recursive);
u32 nt10_reg_delete_value(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes);
u32 nt10_reg_set_value(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                       u32 type, const void *data, u32 data_len);
u32 nt10_reg_value_info(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                        u32 *type, u32 *data_len);
u32 nt10_reg_query_value_raw(NT10_REG_KEY *key, const WCHAR *name, u32 name_bytes,
                             u32 *type, void *buf, u32 buf_len, u32 *out_len);
u32 nt10_reg_enum_key(NT10_REG_KEY *key, u32 index, WCHAR *name_buf, u32 name_chars,
                      u32 *name_bytes, i64 *last_write);
u32 nt10_reg_enum_value(NT10_REG_KEY *key, u32 index, WCHAR *name_buf, u32 name_chars,
                        u32 *name_bytes, u32 *type, const u8 **data, u32 *data_len);
u32 nt10_reg_key_stats(NT10_REG_KEY *key, NT10_REG_STATS *st);
u32 nt10_reg_key_full_path(NT10_REG_KEY *key, WCHAR *buf, u32 buf_bytes, u32 *out_bytes);
NT10_REG_KEY *nt10_reg_handle_key(u64 handle, u32 *access);
u32 nt10_reg_handle_open(NT10_REG_KEY *key, u32 access, u64 *out_handle);
u32 nt10_reg_handle_close(u64 handle);
u32 nt10_reg_hive_save(void *buf, u64 cap, u64 *out_size);
u32 nt10_reg_hive_load(const void *buf, u64 size);
u32 nt10_regf_load(const void *buf, u64 size);
u32 nt10_regf_export_system(void *buf, u64 cap, u64 *out_size);
int reactos_cmlib_export_selftest(void);
u32 nt10_reg_count_keys(void);
u32 nt10_reg_count_values(void);
#endif
