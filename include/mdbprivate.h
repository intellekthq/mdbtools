/* MDB Tools - A library for reading MS Access database files
 * Copyright (C) 2000 Brian Bruns
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#ifndef MDBPRIVATE_H
#define MDBPRIVATE_H

#include "mdbtools.h"

/* Expand Access Unicode compression into UTF-16LE. Zero switches between one-byte and two-byte input.
 * If consumed is non-NULL, set *consumed to the number of input bytes read. */
static inline size_t
decompress_unicode(const char *src, size_t slen, char *dst, size_t dlen, size_t *consumed)
{
    size_t len = 0;
    size_t input_len = slen;
    int compressed = 1;

    while (slen && dlen - len >= 2) {
        if (*src == 0) {
            compressed = !compressed;
            src++;
            slen--;
        } else if (compressed) {
            dst[len++] = *src++;
            dst[len++] = 0;
            slen--;
        } else if (slen >= 2) {
            dst[len++] = *src++;
            dst[len++] = *src++;
            slen -= 2;
        } else {
            break;
        }
    }
    if (consumed)
        *consumed = input_len - slen;
    return len;
}

/*
 * This header is for stuff lacking a MDB_ or mdb_ something, or functions only
 * used within mdbtools so they won't be exported to calling programs.
 */

#ifdef __cplusplus
  extern "C" {
#endif

void mdbi_rc4(unsigned char *key, guint32 key_len, unsigned char *buf, guint32 buf_len);
MdbBackend *mdbi_register_backend2(MdbHandle *mdb, char *backend_name, guint32 capabilities,
        const MdbBackendType *backend_type,
        const MdbBackendType *type_shortdate,
        const MdbBackendType *type_autonum,
        const char *short_now, const char *long_now,
        const char *date_fmt, const char *shortdate_fmt,
        const char *charset_statement, const char *create_table_statement,
        const char *drop_statement, const char *constaint_not_empty_statement,
        const char *column_comment_statement, const char *per_column_comment_statement,
        const char *table_comment_statement, const char *per_table_comment_statement,
        gchar* (*quote_schema_name)(const gchar*, const gchar*),
        gchar* (*normalise_case)(const gchar*));

#ifdef __cplusplus
  }
#endif

#endif
