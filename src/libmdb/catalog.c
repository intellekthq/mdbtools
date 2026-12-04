/* MDB Tools - A library for reading MS Access database file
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

#include "mdbtools.h"

static int mdb_catalog_bind(MdbTableDef *table, const char *name, int type,
                            int width, void *buffer, int *length)
{
	MdbHandle *mdb = table->entry->mdb;
	int index = mdb_bind_column_by_name(table, (char *)name, buffer, length);
	if (index < 1) {
		mdb_set_read_error(mdb, MDB_READ_FORMAT_ERROR, mdb->cur_pg,
		                  "A required catalog column is missing");
		return -1;
	}
	MdbColumn *column = g_ptr_array_index(table->columns, index - 1);
	if (column->col_type != type || (width &&
			(!column->is_fixed || column->col_size != width))) {
		mdb_set_read_error(mdb, MDB_READ_FORMAT_ERROR, mdb->cur_pg,
		                  "Invalid catalog column type or width");
		return -1;
	}
	return index;
}

const char *
mdb_get_objtype_string(int obj_type)
{
    static const char *type_name[] = {"Form",
			"Table",
			"Macro",
			"System Table",
			"Report",
			"Query",
			"Linked Table",
			"Module",
			"Relationship",
			"Unknown 0x09",
			"User Info",
			"Database"
		};

	if (obj_type >= (int)(sizeof(type_name)/sizeof(type_name[0]))) {
		return NULL;
	} else {
		return type_name[obj_type]; 
	}
}

void mdb_free_catalog(MdbHandle *mdb)
{
	guint i, j;
	MdbCatalogEntry *entry;

	if ((!mdb) || (!mdb->catalog)) return;
	for (i=0; i<mdb->catalog->len; i++) {
		entry = (MdbCatalogEntry *)g_ptr_array_index(mdb->catalog, i);
		if (entry) {
			if (entry->props) {
				for (j=0; j<entry->props->len; j++)
					mdb_free_props(g_ptr_array_index(entry->props, j));
				g_ptr_array_free(entry->props, TRUE);
			}
			g_free(entry);
		}
	}
	g_ptr_array_free(mdb->catalog, TRUE);
	mdb->catalog = NULL;
	mdb->num_catalog = 0;
}

GPtrArray *mdb_read_catalog (MdbHandle *mdb, int objtype)
{
	MdbCatalogEntry *entry, msysobj;
	MdbTableDef *table;
	char *obj_id = NULL;
	char *obj_name = NULL;
	char *obj_type = NULL;
	char *obj_flags = NULL;
	char *obj_props = NULL;
	int type;
	int i;
	MdbColumn *col_props;
	int kkd_size_ole;
	int required[4];

	if (!mdb) return NULL;
	if (mdb->catalog) mdb_free_catalog(mdb);
	mdb->catalog = g_ptr_array_new();
	mdb->num_catalog = 0;

	obj_id = malloc(mdb->bind_size);
	obj_name = malloc(mdb->bind_size);
	obj_type = malloc(mdb->bind_size);
	obj_flags = malloc(mdb->bind_size);
	obj_props = malloc(mdb->bind_size);

	/* dummy up a catalog entry so we may read the table def */
	memset(&msysobj, 0, sizeof(MdbCatalogEntry));
	msysobj.mdb = mdb;
	msysobj.object_type = MDB_TABLE;
	msysobj.table_pg = 2;
	snprintf(msysobj.object_name, sizeof(msysobj.object_name), "%s", "MSysObjects");

	/* mdb_table_dump(&msysobj); */

	table = mdb_read_table(&msysobj);
    if (!table) {
        fprintf(stderr, "Unable to read table %s\n", msysobj.object_name);
        mdb_free_catalog(mdb);
        goto cleanup;
    }

	if (!mdb_read_columns(table)) {
		fprintf(stderr, "Unable to read columns of table %s\n", msysobj.object_name);
		mdb_free_catalog(mdb);
		goto cleanup;
	}

    required[0] = mdb_catalog_bind(table, "Id", MDB_LONGINT, 4, obj_id, NULL);
    required[1] = mdb_catalog_bind(table, "Name", MDB_TEXT, 0, obj_name, NULL);
    required[2] = mdb_catalog_bind(table, "Type", MDB_INT, 2, obj_type, NULL);
    required[3] = mdb_catalog_bind(table, "Flags", MDB_LONGINT, 4, obj_flags, NULL);
    if (required[0] < 1 || required[1] < 1 || required[2] < 1 || required[3] < 1) {
        fprintf(stderr, "Unable to bind columns from table %s (%d columns found)\n",
                msysobj.object_name, table->num_cols);
        mdb_free_catalog(mdb);
        goto cleanup;
    }
    if ((i = mdb_catalog_bind(table, "LvProp", MDB_OLE, 0, obj_props, &kkd_size_ole)) == -1) {
        fprintf(stderr, "Unable to bind column %s from table %s\n", "LvProp", msysobj.object_name);
        mdb_free_catalog(mdb);
        goto cleanup;
    }
	col_props = g_ptr_array_index(table->columns, i-1);

	mdb_rewind_table(table);

	while (mdb_fetch_row(table)) {
		for (i = 0; i < 4; ++i) {
			MdbColumn *column = g_ptr_array_index(table->columns, required[i] - 1);
			if (column->cur_value_is_null)
				mdb_set_read_error(mdb, MDB_READ_FORMAT_ERROR, mdb->cur_pg,
				                  "A required catalog value is NULL");
		}
		if (mdb->read_error != MDB_READ_OK)
			break;
		MdbColumn *name_column = g_ptr_array_index(table->columns, required[1] - 1);
		int name_length = mdb_unicode2ascii(mdb,
		    (char *)mdb->pg_buf + name_column->cur_value_start, name_column->cur_value_len,
		    obj_name, mdb->bind_size);
		if (!name_length || name_length >= sizeof(msysobj.object_name) ||
				strlen(obj_name) != (size_t)name_length)
			mdb_set_read_error(mdb, MDB_READ_FORMAT_ERROR, mdb->cur_pg,
			                  "Invalid catalog object name");
		if (mdb->read_error != MDB_READ_OK)
			break;
		type = atoi(obj_type);
		if (objtype==MDB_ANY || type == objtype) {
			//fprintf(stderr, "obj_id: %10ld objtype: %-3d (0x%04x) obj_name: %s\n",
			//	(atol(obj_id) & 0x00FFFFFF), type, type, obj_name);
			entry = g_malloc0(sizeof(MdbCatalogEntry));
			entry->mdb = mdb;
			snprintf(entry->object_name, sizeof(entry->object_name), "%s", obj_name);
			entry->object_type = (type & 0x7F);
			entry->table_pg = atol(obj_id) & 0x00FFFFFF;
			entry->flags = atol(obj_flags);
			mdb->num_catalog++;
			g_ptr_array_add(mdb->catalog, entry);
			if (kkd_size_ole) {
				size_t kkd_len;
				void *kkd = mdb_ole_read_full(mdb, col_props, &kkd_len);
				//mdb_buffer_dump(kkd, 0, kkd_len);
				if (kkd) {
					if (kkd_len)
						entry->props = mdb_kkd_to_props(mdb, kkd, kkd_len);
					free(kkd);
				}
				if (mdb->read_error != MDB_READ_OK)
					break;
			}
		}
	}
	//mdb_dump_catalog(mdb, MDB_TABLE);
 
cleanup:
	if (table)
		mdb_free_tabledef(table);

	free(obj_id);
	free(obj_name);
	free(obj_type);
	free(obj_flags);
	free(obj_props);

    return mdb->catalog;
}


MdbCatalogEntry *
mdb_get_catalogentry_by_name(MdbHandle *mdb, const gchar* name)
{
	unsigned int i;
	MdbCatalogEntry *entry;

	for (i=0; i<mdb->num_catalog; i++) {
		entry = g_ptr_array_index(mdb->catalog, i);
		if (!g_ascii_strcasecmp(entry->object_name, name))
			return entry;
	}
	return NULL;
}

void 
mdb_dump_catalog(MdbHandle *mdb, int obj_type)
{
	unsigned int i;
	MdbCatalogEntry *entry;

	mdb_read_catalog(mdb, obj_type);
	for (i=0;i<mdb->num_catalog;i++) {
                entry = g_ptr_array_index(mdb->catalog,i);
		if (obj_type==MDB_ANY || entry->object_type==obj_type) {
			const char *type_name = mdb_get_objtype_string(entry->object_type);
			printf("Type: %-12s Name: %-48s Page: %06lx\n",
			type_name ? type_name : "Unknown",
			entry->object_name,
			entry->table_pg);
		}
	}
	return;
}

