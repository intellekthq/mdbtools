/* MDB Tools - A library for reading MS Access database file
 * Copyright (C) 2000-2011 Brian Bruns and others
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

#include "mdbtools.h"
#include <math.h>

static void free_names(GPtrArray *names);

static void property_error(MdbHandle *mdb, const char *message)
{
	mdb_set_read_error(mdb, MDB_READ_FORMAT_ERROR, mdb->cur_pg, message);
}

static GPtrArray *
mdb_read_props_list(MdbHandle *mdb, gchar *kkd, int len)
{
	guint32 record_len;
	int pos = 0;
	gchar *name;
	GPtrArray *names = NULL;
	int i=0;

	names = g_ptr_array_new();
#if MDB_DEBUG
	mdb_buffer_dump(kkd, 0, len);
#endif
	pos = 0;
	while (pos < len) {
		if (len - pos < 2) {
			property_error(mdb, "Incomplete property name length");
			goto fail;
		}
		record_len = mdb_get_int16(kkd, pos);
		pos += 2;
		if (!record_len || record_len > (guint32)(len - pos)) {
			property_error(mdb, "Invalid property name length");
			goto fail;
		}
		if (mdb_get_option(MDB_DEBUG_PROPS)) {
			fprintf(stderr, "%02d ",i++);
			mdb_buffer_dump(kkd, pos - 2, record_len + 2);
		}
		name = g_malloc(3*record_len + 1); /* worst case scenario is 3 bytes out per byte in */
		int length = mdb_unicode2ascii(mdb, &kkd[pos], record_len, name, 3*record_len + 1);
		if (!length || strlen(name) != (size_t)length)
			property_error(mdb, "Invalid property name");
		if (mdb->read_error != MDB_READ_OK) {
			g_free(name);
			goto fail;
		}

		pos += record_len;
		g_ptr_array_add(names, name);
#if MDB_DEBUG
		printf("new len = %d\n", names->len);
#endif
	}
	return names;
fail:
	free_names(names);
	return NULL;
}
static void
free_hash_entry(gpointer key, gpointer value, gpointer user_data)
{
	g_free(key);
	g_free(value);
}
void
mdb_free_props(MdbProperties *props)
{
	if (!props) return;

	if (props->name) g_free(props->name);
	if (props->hash) {
		g_hash_table_foreach(props->hash, free_hash_entry, 0);
		g_hash_table_destroy(props->hash);
	}
	g_free(props);
}

static void
do_g_free(gpointer ptr, gpointer user_data) {
	g_free(ptr);
}

static void
free_names(GPtrArray *names) {
	g_ptr_array_foreach(names, do_g_free, NULL);
	g_ptr_array_free(names, TRUE);
}
MdbProperties *
mdb_alloc_props(void)
{
	MdbProperties *props;

	props = g_malloc0(sizeof(MdbProperties));

	return props;
}
static MdbProperties *
mdb_read_props(MdbHandle *mdb, GPtrArray *names, gchar *kkd, int len)
{
	guint32 record_len, name_len;
	int pos = 0;
	guint elem;
	int dtype, dsize;
	gchar *name, *value;
	MdbProperties *props;
	int i=0;

#if MDB_DEBUG
	mdb_buffer_dump(kkd, 0, len);
#endif
	pos = 0;

	props = mdb_alloc_props();
	props->hash = g_hash_table_new(g_str_hash, g_str_equal);
	if (!len)
		return props;
	if (len < 4) {
		property_error(mdb, "Incomplete property block header");
		goto fail;
	}
	record_len = mdb_get_int32(kkd, pos);
	if (record_len < 4 || record_len == 5 || record_len > (guint32)len) {
		property_error(mdb, "Invalid property block length");
		goto fail;
	}
	pos += 4;
	name_len = 0;
	if (record_len >= 6) {
		name_len = mdb_get_int16(kkd, pos);
		pos += 2;
	}
	if (name_len > record_len - pos) {
		property_error(mdb, "Invalid property block name length");
		goto fail;
	}
	if (name_len) {
		props->name = g_malloc(3*name_len + 1);
		int length = mdb_unicode2ascii(mdb, kkd+pos, name_len, props->name, 3*name_len + 1);
		if (!length || strlen(props->name) != (size_t)length)
			property_error(mdb, "Invalid property block name");
		if (mdb->read_error != MDB_READ_OK)
			goto fail;
		mdb_debug(MDB_DEBUG_PROPS,"prop block named: %s", props->name);
	}
	pos = record_len;

	while (pos < len) {
		if (len - pos < 8) {
			property_error(mdb, "Incomplete property value header");
			goto fail;
		}
		record_len = mdb_get_int16(kkd, pos);
		dtype = (unsigned char)kkd[pos + 3];
		elem = mdb_get_int16(kkd, pos + 4);
		if (elem >= names->len) {
			property_error(mdb, "Invalid property name index");
			goto fail;
		}
		dsize = mdb_get_int16(kkd, pos + 6);
		/* each record is an 8 byte header followed by the value */
		if (record_len < 8 || record_len > (guint32)(len - pos) ||
				(guint32)dsize > record_len - 8) {
			property_error(mdb, "Invalid property value length");
			goto fail;
		}
		name = g_ptr_array_index(names,elem);
		if (mdb_get_option(MDB_DEBUG_PROPS)) {
			fprintf(stderr, "%02d ",i++);
			mdb_debug(MDB_DEBUG_PROPS,"elem %d (%s) dsize %d dtype %d", elem, name, dsize, dtype);
			mdb_buffer_dump(kkd, pos + 8, dsize);
		}
		if (dtype == MDB_MEMO) {
			dtype = MDB_TEXT;
		} else if (dtype == MDB_BINARY && dsize == 16 && strcmp(name, "GUID") == 0) {
			dtype = MDB_REPID;
		}
		int fixed_size = 0;
		switch (dtype) {
		case MDB_BOOL:
		case MDB_BYTE: fixed_size = 1; break;
		case MDB_INT: fixed_size = 2; break;
		case MDB_LONGINT:
		case MDB_FLOAT: fixed_size = 4; break;
		case MDB_DOUBLE:
		case MDB_DATETIME:
		case MDB_MONEY: fixed_size = 8; break;
		case MDB_REPID: fixed_size = 16; break;
		case MDB_BINARY:
		case MDB_OLE:
		case MDB_TEXT: break;
		default:
			property_error(mdb, "Unsupported property value type");
			goto fail;
		}
		/* Access pads some numeric properties to four bytes. */
		if (fixed_size && dsize < fixed_size) {
			char message[256];
			snprintf(message, sizeof(message),
			         "Invalid fixed-width property value length: %s, type %d, size %d, minimum %d",
			         name, dtype, dsize, fixed_size);
			property_error(mdb, message);
			goto fail;
		}
		if (dtype == MDB_DATETIME) {
			double date = mdb_get_double(kkd, pos + 8);
			if (!isfinite(date) || date <= -657435.0 || date >= 2958466.0) {
				property_error(mdb, "Property date is outside the Access calendar range");
				goto fail;
			}
		}
		if (g_hash_table_lookup(props->hash, name)) {
			property_error(mdb, "Duplicate property name");
			goto fail;
		}
		if (dtype == MDB_BOOL) {
			value = g_strdup(kkd[pos + 8] ? "yes" : "no");
		} else if (dtype == MDB_BINARY || dtype == MDB_OLE) {
			value = g_strdup_printf("(binary data of length %d)", dsize);
		} else if (dtype == MDB_TEXT) {
			value = g_malloc(4 * dsize + 1);
			mdb_unicode2ascii(mdb, kkd + pos + 8, dsize, value, 4 * dsize + 1);
		} else if (dtype == MDB_MONEY) {
			uint64_t raw = (uint32_t)mdb_get_int32(kkd, pos + 8) |
			               ((uint64_t)(uint32_t)mdb_get_int32(kkd, pos + 12) << 32);
			int negative = (raw >> 63) != 0;
			uint64_t magnitude = negative ? -raw : raw;
			value = g_strdup_printf("%s%llu.%04llu", negative ? "-" : "",
			    (unsigned long long)(magnitude / 10000),
			    (unsigned long long)(magnitude % 10000));
		} else {
			value = mdb_col_to_string(mdb, kkd, pos + 8, dtype, dsize);
		}
		if (mdb->read_error != MDB_READ_OK) {
			g_free(value);
			goto fail;
		}
		g_hash_table_insert(props->hash, g_strdup(name), value);
		pos += record_len;
	}
	return props;
fail:
	mdb_free_props(props);
	return NULL;
}

static void
print_keyvalue(gpointer key, gpointer value, gpointer outfile)
{
		fprintf((FILE*)outfile,"\t%s: %s\n", (gchar *)key, (gchar *)value);
}
void
mdb_dump_props(MdbProperties *props, FILE *outfile, int show_name) {
	if (show_name)
		fprintf(outfile,"name: %s\n", props->name ? props->name : "(none)");
	g_hash_table_foreach(props->hash, print_keyvalue, outfile);
	if (show_name)
		fputc('\n', outfile);
}

/*
 * That function takes a raw KKD/MR2 binary buffer,
 * typically read from LvProp in table MSysbjects
 * and returns a GPtrArray of MdbProps*
 */
GPtrArray*
mdb_kkd_to_props(MdbHandle *mdb, void *buffer, size_t len) {
	guint32 record_len;
	guint16 record_type;
	size_t pos;
	GPtrArray *names = NULL;
	MdbProperties *props;
	GPtrArray *result;

#if MDB_DEBUG
	mdb_buffer_dump(buffer, 0, len);
#endif
	if (len < 4 || (memcmp("KKD\0", buffer, 4) && memcmp("MR2\0", buffer, 4))) {
		property_error(mdb, "Invalid catalog property signature");
		return NULL;
	}
	mdb_debug(MDB_DEBUG_PROPS,"starting prop parsing of type %.3s", buffer);

	result = g_ptr_array_new();

	pos = 4;
	while (pos < len) {
		if (len - pos < 6) {
			property_error(mdb, "Incomplete property chunk header");
			goto fail;
		}
		record_len = mdb_get_int32(buffer, pos);
		record_type = mdb_get_int16(buffer, pos + 4);
		mdb_debug(MDB_DEBUG_PROPS,"prop chunk type:0x%04x len:%d", record_type, record_len);
		//mdb_buffer_dump(buffer, pos+4, record_len);
		/* each chunk is a 6 byte header followed by its payload */
		if (record_len < 6 || record_len > len - pos) {
			property_error(mdb, "Invalid property chunk length");
			goto fail;
		}
		switch (record_type) {
			case 0x80:
				if (names) free_names(names);
				names = mdb_read_props_list(mdb, (char*)buffer+pos+6, record_len - 6);
				if (!names)
					goto fail;
				break;
			default:
				if (!names) {
					property_error(mdb, "Property values precede their names");
					goto fail;
				}
				props = mdb_read_props(mdb, names, (char*)buffer+pos+6, record_len - 6);
				if (!props)
					goto fail;
				g_ptr_array_add(result, props);
				//mdb_dump_props(props, stderr, 1);
				break;
		}
		pos += record_len;
	}
	if (names) free_names(names);
	return result;
fail:
	if (names) free_names(names);
	for (guint i = 0; i < result->len; ++i)
		mdb_free_props(g_ptr_array_index(result, i));
	g_ptr_array_free(result, TRUE);
	return NULL;
}
