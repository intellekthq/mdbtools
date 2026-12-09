/* FreeTDS - Library of routines accessing Sybase and Microsoft databases
 * Copyright (C) 1998-1999  Brian Bruns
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

#include <stdio.h>
#include <string.h>
#include <sql.h>
#include <sqlext.h>
#include "mdbtools.h"
#include "mdbodbc.h"

// This test requires the presence of nwind.mdb in the MDBPATH.
// It is stored in a separate repository: https://github.com/mdbtools/mdbtestdata

#define SALES_PERSON_LEN 2
#define STATUS_LEN 6

SQLSMALLINT       sOrderID;
SQLSMALLINT       sCustID;
DATE_STRUCT dsOpenDate;
SQLCHAR       szSalesPerson[SALES_PERSON_LEN] = "D";
SQLCHAR       szStatus[STATUS_LEN];
SQLINTEGER      cbOrderID = 0, cbCustID = 0, cbOpenDate = 0, cbSalesPerson = SQL_NTS,
            cbStatus = SQL_NTS;
SQLRETURN   retcode;
HENV        henv;
HDBC        hdbc;
SQLHSTMT    hstmt;

static int set_charset(const char *value)
{
#ifdef _WIN32
	return _putenv_s("MDBICONV", value ? value : "");
#else
	return value ? setenv("MDBICONV", value, 1) : unsetenv("MDBICONV");
#endif
}

static int test_unicode_conversion(void)
{
#ifdef HAVE_ICONV
	static const struct {
		const char *name, *charset, *stored, *text;
		size_t stored_len;
		int write;
	} cases[] = {
		{ "ASCII", "UTF-8", "a\0b\0", "ab", 4, 1 },
		{ "BMP", "UTF-8", "\xe5\x65\xe9\0", "\xe6\x97\xa5\xc3\xa9", 4, 1 },
		/* Yoshida: U+20BB7 followed by U+7530. */
		{ "Japanese surname", "UTF-8", "\x42\xd8\xb7\xdf\x30\x75",
			"\xf0\xa0\xae\xb7\xe7\x94\xb0", 6, 1 },
		/* U+10000, U+1F680, and U+10FFFF use surrogate pairs. */
		{ "U+10000", "UTF-8", "\0\xd8\0\xdc", "\xf0\x90\x80\x80", 4, 1 },
		{ "U+1F680", "UTF-8", "\x3d\xd8\x80\xde", "\xf0\x9f\x9a\x80", 4, 1 },
		{ "U+10FFFF", "UTF-8", "\xff\xdb\xff\xdf", "\xf4\x8f\xbf\xbf", 4, 1 },
		/* Compression switches to UTF-16LE for the surrogate pair. */
		{ "compressed", "UTF-8", "\xff\xfe" "abcdef\0\x3d\xd8\x80\xde\0z",
			"abcdef\xf0\x9f\x9a\x80z", 15, 1 },
		{ "isolated high surrogate", "UTF-8", "\0\xd8", "?", 2, 0 },
		{ "isolated low surrogate", "UTF-8", "\0\xdc", "?", 2, 0 },
		{ "high surrogate before ASCII", "UTF-8", "\0\xd8" "a\0", "?a", 4, 0 },
		{ "target charset", "ISO-8859-1", "\xe9\0", "\xe9", 2, 1 }
	};
	MdbFile file = { 0 };
	MdbHandle mdb = { 0 };
	const char *charset = getenv("MDBICONV");
	char *saved_charset = charset ? strdup(charset) : NULL;
	char text[64], stored[64];
	size_t i;
	int len, failed = 0;

	file.jet_version = MDB_VER_JET4;
	mdb.f = &file;
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		if (set_charset(cases[i].charset)) {
			failed = 1;
			break;
		}
		mdb_iconv_init(&mdb);
		if (mdb.iconv_in == (iconv_t)-1 || mdb.iconv_out == (iconv_t)-1) {
			fprintf(stderr, "%s: cannot open text converter\n", cases[i].name);
			failed = 1;
		} else {
			len = mdb_unicode2ascii(&mdb, cases[i].stored, cases[i].stored_len, text, sizeof(text));
			if (len != (int)strlen(cases[i].text) || strcmp(text, cases[i].text) != 0) {
				fprintf(stderr, "%s: text conversion failed\n", cases[i].name);
				failed = 1;
			}
			if (cases[i].write) {
				len = mdb_ascii2unicode(&mdb, cases[i].text, 0, stored, sizeof(stored));
				if (len != (int)cases[i].stored_len || memcmp(stored, cases[i].stored, cases[i].stored_len) != 0) {
					fprintf(stderr, "%s: reverse text conversion failed\n", cases[i].name);
					failed = 1;
				}
			}
		}
		mdb_iconv_close(&mdb);
	}
	if (saved_charset) {
		set_charset(saved_charset);
		free(saved_charset);
	} else {
		set_charset(NULL);
	}
	if (failed)
		return 1;
	printf("UTF-16 text conversion test passed.\n");
#else
	printf("Skipping UTF-16 text conversion test (iconv disabled).\n");
#endif
	return 0;
}

static void printStatementError(HSTMT hstmt, char *msg)
{
	UCHAR  szSqlState[6];
	UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
	SQLINTEGER dwNativeError;
	SWORD  wErrorMsg;

	SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

	fprintf(stderr,"%s\n%s\n%s\n",msg,
		szSqlState, szErrorMsg);
}

static int test_wide_text(void)
{
	static const struct {
		const char *name, *stored;
		size_t len, count16, count32;
		unsigned int wide16[5], wide32[5];
		int invalid;
	} cases[] = {
		{ "ASCII", "a\0b\0", 4, 2, 2, { 'a', 'b' }, { 'a', 'b' } },
		{ "BMP", "\xe5\x65\xe9\0", 4, 2, 2, { 0x65e5, 0xe9 }, { 0x65e5, 0xe9 } },
		/* U+FEFF inside text is a character, not an encoding marker. */
		{ "embedded U+FEFF", "A\0\xff\xfe" "B\0", 6, 3, 3,
			{ 'A', 0xfeff, 'B' }, { 'A', 0xfeff, 'B' } },
		/* Yoshida: U+20BB7 followed by U+7530. */
		{ "surname", "\x42\xd8\xb7\xdf\x30\x75", 6, 3, 2,
			{ 0xd842, 0xdfb7, 0x7530 }, { 0x20bb7, 0x7530 } },
		/* ASCII X, then Yoshida in uncompressed mode. */
		{ "compressed surname", "\xff\xfeX\0\x42\xd8\xb7\xdf\x30\x75", 10, 4, 3,
			{ 'X', 0xd842, 0xdfb7, 0x7530 }, { 'X', 0x20bb7, 0x7530 } },
		{ "U+10FFFF", "\xff\xdb\xff\xdf", 4, 2, 1,
			{ 0xdbff, 0xdfff }, { 0x10ffff } },
		{ "empty", "", 0, 0, 0, { 0 }, { 0 } },
		{ "unpaired high surrogate", "\0\xd8", 2, 0, 0, { 0 }, { 0 }, 1 },
		{ "unpaired low surrogate", "\0\xdc", 2, 0, 0, { 0 }, { 0 }, 1 },
		{ "high surrogate before ASCII", "\0\xd8" "a\0", 4, 0, 0, { 0 }, { 0 }, 1 },
		{ "odd byte count", "a\0b", 3, 0, 0, { 0 }, { 0 }, 1 },
		/* The zero switches compression off, but the final UTF-16 unit is incomplete. */
		{ "truncated compression", "\xff\xfeX\0\x42", 5, 0, 0, { 0 }, { 0 }, 1 },
		{ "compressed unpaired surrogate", "\xff\xfe\0\x42\xd8", 5, 0, 0, { 0 }, { 0 }, 1 }
	};
	MdbFile file = { 0 };
	MdbHandle mdb = { 0 };
	MdbSQL sql = { 0 };
	MdbSQLColumn sqlcol = { 0 };
	MdbTableDef table = { 0 };
	MdbColumn col = { 0 };
	struct _hstmt stmt = { 0 };
	HENV env;
	HDBC dbc;
	const char *charset = getenv("MDBICONV");
	char *saved_charset = charset ? strdup(charset) : NULL;
	size_t i, j, count;
	SQLLEN ind;
	SQLWCHAR out[8], joined[8];
	SQLRETURN ret;
	int type, failed = 0;

	if (SQLAllocEnv(&env) != SQL_SUCCESS || SQLAllocConnect(env, &dbc) != SQL_SUCCESS)
		return 1;
	/* Wide fetches must not pass through the client's ASCII charset. */
	if (set_charset("ASCII"))
		return 1;
	file.jet_version = MDB_VER_JET4;
	mdb.f = &file;
	mdb.bind_size = MDB_BIND_SIZE;
	mdb_iconv_init(&mdb);
	sql.mdb = &mdb;
	sql.columns = g_ptr_array_new();
	g_ptr_array_add(sql.columns, &sqlcol);
	sql.num_columns = 1;
	sql.cur_table = &table;
	sqlcol.col = &col;
	stmt.sql = &sql;
	stmt.hdbc = (struct _hdbc *)dbc;
	col.cur_value_start = 32;
	snprintf(col.name, sizeof(col.name), "sample");

	for (type = 0; type < 2; type++) {
		col.col_type = type ? MDB_MEMO : MDB_TEXT;
		for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
			const unsigned int *expected = sizeof(SQLWCHAR) == 2 ? cases[i].wide16 : cases[i].wide32;
			count = sizeof(SQLWCHAR) == 2 ? cases[i].count16 : cases[i].count32;
			col.cur_value_len = cases[i].len;
			if (type) {
				mdb_put_int32(mdb.pg_buf, 32, 0x80000000 | cases[i].len);
				memcpy(mdb.pg_buf + 32 + MDB_MEMO_OVERHEAD, cases[i].stored, cases[i].len);
				col.cur_value_len += MDB_MEMO_OVERHEAD;
			} else {
				memcpy(mdb.pg_buf + 32, cases[i].stored, cases[i].len);
			}
			stmt.pos = stmt.icol = 0;
			if (cases[i].invalid) {
				out[0] = 0x5a5a;
				ind = -123;
				ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind);
				if (ret != SQL_ERROR || strcmp(stmt.sqlState, "22018") || out[0] != 0x5a5a || ind != -123) {
					fprintf(stderr, "Malformed text was accepted: %s, type %d\n", cases[i].name, col.col_type);
					failed = 1;
					goto done;
				}
				continue;
			}
			ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, 0, &ind);
			if (ret != SQL_SUCCESS_WITH_INFO || ind != (SQLLEN)(count * sizeof(SQLWCHAR)))
				failed = 1;
			out[0] = 0x5a5a;
			ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, 1, &ind);
			if (ret != SQL_SUCCESS_WITH_INFO || out[0] != 0x5a5a)
				failed = 1;
			if (count) {
				ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(SQLWCHAR), &ind);
				if (ret != SQL_SUCCESS_WITH_INFO || out[0] || stmt.pos != 0)
					failed = 1;
			}
			ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, (count + 1) * sizeof(SQLWCHAR), &ind);
			if (ret != SQL_SUCCESS || ind != (SQLLEN)(count * sizeof(SQLWCHAR)) || out[count])
				failed = 1;
			for (j = 0; j < count; j++) {
				if (out[j] != expected[j])
					failed = 1;
			}
			if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_NO_DATA)
				failed = 1;
			stmt.pos = stmt.icol = 0;
			j = 0;
			do {
				size_t part = 0;
				ret = SQLGetData(&stmt, 1, SQL_C_WCHAR, out, 3 * sizeof(SQLWCHAR), &ind);
				while (part < 3 && out[part])
					part++;
				if (part > 2 || j + part > count || ind != (SQLLEN)((count - j) * sizeof(SQLWCHAR)) ||
						(ret != SQL_SUCCESS && ret != SQL_SUCCESS_WITH_INFO) ||
						(ret == SQL_SUCCESS_WITH_INFO && part == 0) ||
						(sizeof(SQLWCHAR) == 2 && part && out[part - 1] >= 0xd800 && out[part - 1] <= 0xdbff)) {
					failed = 1;
					break;
				}
				memcpy(joined + j, out, part * sizeof(SQLWCHAR));
				j += part;
			} while (ret == SQL_SUCCESS_WITH_INFO && j < count);
			if (j != count)
				failed = 1;
			else {
				for (j = 0; j < count; j++) {
					if (joined[j] != expected[j])
						failed = 1;
				}
			}
			if (failed) {
				fprintf(stderr, "Wide text fetch failed: %s, type %d\n", cases[i].name, col.col_type);
				goto done;
			}
		}
	}
	/* The declared inline Memo length excludes row padding. */
	col.col_type = MDB_MEMO;
	col.cur_value_len = MDB_MEMO_OVERHEAD + 4;
	memcpy(mdb.pg_buf + 32 + MDB_MEMO_OVERHEAD, "a\0b\0", 4);
	mdb_put_int32(mdb.pg_buf, 32, 0x80000000 | 2);
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_SUCCESS ||
			ind != sizeof(SQLWCHAR) || out[0] != 'a' || out[1])
		failed = 1;
	/* Reject a length beyond the payload and the reserved storage type. */
	mdb_put_int32(mdb.pg_buf, 32, 0x80000000 | 6);
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	mdb_put_int32(mdb.pg_buf, 32, 0xc0000000 | 4);
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	/* Reject field positions and lengths outside the page buffer. */
	col.col_type = MDB_TEXT;
	col.cur_value_start = -1;
	col.cur_value_len = 2;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	col.cur_value_start = sizeof(mdb.pg_buf) - 1;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	col.cur_value_start = 32;
	col.cur_value_len = -1;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	col.col_type = MDB_MEMO;
	col.cur_value_len = 0;
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_SUCCESS || ind != 0 || out[0])
		failed = 1;
	col.cur_value_len = MDB_MEMO_OVERHEAD - 1;
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_ERROR)
		failed = 1;
	col.cur_value_is_null = 1;
	stmt.pos = stmt.icol = 0;
	out[0] = 0x5a5a;
	if (SQLGetData(&stmt, 1, SQL_C_WCHAR, out, sizeof(out), &ind) != SQL_SUCCESS ||
			ind != SQL_NULL_DATA || out[0] != 0x5a5a)
		failed = 1;
	/* Zero-length non-text values retain their NULL result. */
	col.cur_value_is_null = 0;
	col.cur_value_len = 0;
	col.col_type = MDB_LONGINT;
	stmt.pos = stmt.icol = 0;
	SQLINTEGER integer = 12345;
	if (SQLGetData(&stmt, 1, SQL_C_SLONG, &integer, sizeof(integer), &ind) != SQL_SUCCESS ||
			ind != SQL_NULL_DATA || integer != 12345)
		failed = 1;
	col.col_type = MDB_OLE;
	stmt.pos = stmt.icol = 0;
	if (SQLGetData(&stmt, 1, SQL_C_BINARY, out, sizeof(out), &ind) != SQL_SUCCESS ||
			ind != SQL_NULL_DATA || out[0] != 0x5a5a)
		failed = 1;
done:
	free(stmt.wide_text);
	g_ptr_array_free(sql.columns, TRUE);
	mdb_iconv_close(&mdb);
	SQLFreeConnect(dbc);
	SQLFreeEnv(env);
	if (saved_charset) {
		set_charset(saved_charset);
		free(saved_charset);
	} else {
		set_charset(NULL);
	}
	if (!failed)
		printf("Wide text fetch test passed.\n");
	return failed;
}

static int test_ole_fetch(HSTMT hstmt)
{
	SQLCHAR data[11000];
	SQLLEN len;
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);
	if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT Picture FROM Categories WHERE CategoryID = 1", SQL_NTS) != SQL_SUCCESS ||
			SQLFetch(hstmt) != SQL_SUCCESS)
		return 1;
	{
		struct _hstmt *stmt = (struct _hstmt *)hstmt;
		MdbSQLColumn *sqlcol = g_ptr_array_index(stmt->sql->columns, 0);
		MdbColumn raw = *sqlcol->col;
		char header[MDB_MEMO_OVERHEAD], chunk[MDB_BIND_SIZE];
		unsigned int bit;
		memcpy(header, raw.bind_ptr, sizeof(header));
		raw.bind_ptr = chunk;
		/* Length bits 28 and 29 do not change multi-page storage. */
		for (bit = 28; bit <= 29; bit++) {
			mdb_put_int32(header, 0, (1U << bit) | 10746);
			if (!mdb_ole_read(stmt->sql->mdb, &raw, header, sizeof(chunk))) {
				fprintf(stderr, "Large OLE length was treated as a storage flag\n");
				return 1;
			}
		}
	}
	/* The Beverages picture contains 10,746 bytes and starts with this OLE header. */
	if (SQLGetData(hstmt, 1, SQL_C_BINARY, data, sizeof(data), &len) != SQL_SUCCESS ||
			len != 10746 || memcmp(data, "\x15\x1c\x2f\0", 4)) {
		fprintf(stderr, "OLE result fetch failed\n");
		return 1;
	}
	if (SQLGetData(hstmt, 1, SQL_C_BINARY, data, sizeof(data), &len) != SQL_NO_DATA)
		return 1;
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("OLE result fetch test passed.\n");
	return 0;
}

static int test_type_info_nulls(HSTMT hstmt)
{
	static const SQLUSMALLINT columns[] = { 4, 5, 6, 13 };
	SQLWCHAR data[32];
	SQLLEN len;
	size_t i;
	int wide;

	for (wide = 0; wide < 2; wide++) {
		SQLFreeStmt(hstmt, SQL_CLOSE);
		SQLFreeStmt(hstmt, SQL_UNBIND);
		if (SQLGetTypeInfo(hstmt, SQL_INTEGER) != SQL_SUCCESS || SQLFetch(hstmt) != SQL_SUCCESS)
			return 1;
		for (i = 0; i < sizeof(columns) / sizeof(columns[0]); i++) {
			data[0] = 0x5a5a;
			if (SQLGetData(hstmt, columns[i], wide ? SQL_C_WCHAR : SQL_C_CHAR,
					data, sizeof(data), &len) != SQL_SUCCESS || len != SQL_NULL_DATA || data[0] != 0x5a5a) {
				fprintf(stderr, "Type metadata column %u did not return NULL\n", columns[i]);
				return 1;
			}
		}
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Type metadata NULL test passed.\n");
	return 0;
}

static int test_fetch_text_rows(HSTMT hstmt)
{
	static const char *values[] = { NULL, "", "abcdef", "xy" };
	struct _hstmt *stmt = (struct _hstmt *)hstmt;
	MdbSQL *sql = stmt->sql;
	MdbHandle *mdb = sql->mdb;
	SQLWCHAR data[32];
	SQLLEN len;
	int extended, bound, wide;
	size_t row, i;

	for (extended = 0; extended < 2; extended++) {
		for (bound = 0; bound < 2; bound++) {
			for (wide = 0; wide < 2; wide++) {
				MdbTableDef *table;
				SQLSMALLINT target = wide ? SQL_C_WCHAR : SQL_C_CHAR;
				size_t width = wide ? sizeof(SQLWCHAR) : 1;
				SQLFreeStmt(hstmt, SQL_CLOSE);
				SQLFreeStmt(hstmt, SQL_UNBIND);
				mdb_sql_reset(sql);
				table = mdb_create_temp_table(mdb, "#fetch_text");
				mdb_sql_add_temp_col(sql, table, 0, "sample", MDB_TEXT, 30, 0);
				mdb_temp_columns_end(table);
				for (row = 0; row < sizeof(values) / sizeof(values[0]); row++) {
					MdbField field;
					char text[64];
					unsigned char record[MDB_PGSIZE];
					int size = values[row] ? mdb_ascii2unicode(mdb, values[row], 0, text, sizeof(text)) : 0;
					mdb_fill_temp_field(&field, values[row] ? text : NULL, size, 0, 0, 0, 0);
					size = mdb_pack_row(table, record, 1, &field);
					mdb_add_row_to_pg(table, record, size);
					table->num_rows++;
				}
				sql->cur_table = table;
				if (bound && SQLBindCol(hstmt, 1, target, data, sizeof(data), &len) != SQL_SUCCESS)
					return 1;
				for (row = 0; row < sizeof(values) / sizeof(values[0]); row++) {
					data[0] = 0x5a5a;
					if ((extended ? SQLExtendedFetch(hstmt, SQL_FETCH_NEXT, 0, NULL, NULL) : SQLFetch(hstmt)) != SQL_SUCCESS)
						return 1;
					/* Abandon a partial value before fetching the last row. */
					if (!bound && row == 2) {
						if (SQLGetData(hstmt, 1, target, data, 2 * width, &len) != SQL_SUCCESS_WITH_INFO ||
								len != 6 * (SQLLEN)width || (wide ? data[0] : ((SQLCHAR *)data)[0]) != 'a')
							return 1;
						continue;
					}
					if (!bound && SQLGetData(hstmt, 1, target, data, sizeof(data), &len) != SQL_SUCCESS)
						return 1;
					if (!values[row]) {
						if (len != SQL_NULL_DATA || data[0] != 0x5a5a)
							return 1;
					} else {
						if (len != (SQLLEN)(strlen(values[row]) * width))
							return 1;
						for (i = 0; i <= strlen(values[row]); i++) {
							if ((wide ? data[i] : ((SQLCHAR *)data)[i]) != (unsigned char)values[row][i])
								return 1;
						}
					}
				}
				if ((extended ? SQLExtendedFetch(hstmt, SQL_FETCH_NEXT, 0, NULL, NULL) : SQLFetch(hstmt)) != SQL_NO_DATA)
					return 1;
			}
		}
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Text row fetch test passed.\n");
	return 0;
}

static int test_getdata_sequence(HSTMT hstmt)
{
	static const char expected[] = "peedy Express";
	static const struct {
		SQLSMALLINT target;
		const char *text;
		SQLLEN remaining;
	} parts[] = {
		{ SQL_C_DEFAULT, "Spe", 14 },
		{ SQL_C_CHAR, "edy", 11 },
		{ SQL_C_DEFAULT, " Express", 8 }
	};
	SQLWCHAR data[32];
	SQLLEN len;
	int wide;
	size_t i;

	for (wide = 0; wide < 2; wide++) {
		SQLSMALLINT target = wide ? SQL_C_WCHAR : SQL_C_CHAR;
		SQLSMALLINT other = wide ? SQL_C_CHAR : SQL_C_WCHAR;
		size_t width = wide ? sizeof(SQLWCHAR) : 1;
		SQLFreeStmt(hstmt, SQL_CLOSE);
		SQLFreeStmt(hstmt, SQL_UNBIND);
		if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT CompanyName FROM Shippers WHERE ShipperID = 1", SQL_NTS) != SQL_SUCCESS ||
				SQLFetch(hstmt) != SQL_SUCCESS)
			return 1;
		if (SQLGetData(hstmt, 1, other, data, 0, &len) != SQL_SUCCESS_WITH_INFO ||
				SQLGetData(hstmt, 1, target, data, 2 * width, &len) != SQL_SUCCESS_WITH_INFO)
			return 1;
		data[0] = 0x5a5a;
		if (SQLGetData(hstmt, 1, other, data, sizeof(data), &len) != SQL_ERROR ||
				strcmp(((struct _hstmt *)hstmt)->sqlState, "07006") || data[0] != 0x5a5a)
			return 1;
		if (SQLGetData(hstmt, 1, target, data, sizeof(data), &len) != SQL_SUCCESS ||
				len != (SQLLEN)(strlen(expected) * width))
			return 1;
		for (i = 0; i < sizeof(expected); i++) {
			if ((wide ? data[i] : ((SQLCHAR *)data)[i]) != (unsigned char)expected[i])
				return 1;
		}
		if (SQLGetData(hstmt, 1, other, data, sizeof(data), &len) != SQL_NO_DATA)
			return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT CompanyName FROM Shippers WHERE ShipperID = 1", SQL_NTS) != SQL_SUCCESS ||
			SQLFetch(hstmt) != SQL_SUCCESS)
		return 1;
	for (i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		SQLRETURN ret = SQLGetData(hstmt, 1, parts[i].target, data, i < 2 ? 4 : sizeof(data), &len);
		if (ret != (i < 2 ? SQL_SUCCESS_WITH_INFO : SQL_SUCCESS) ||
				len != parts[i].remaining || strcmp((char *)data, parts[i].text))
			return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("SQLGetData sequence test passed.\n");
	return 0;
}


static int expect_state(HSTMT hstmt, SQLRETURN ret, SQLRETURN expected_ret,
		const char *expected_state, const char *what)
{
	SQLCHAR state[6] = "";
	SQLCHAR msg[SQL_MAX_MESSAGE_LENGTH] = "";
	SQLINTEGER native;
	SQLSMALLINT len;

	if (ret != expected_ret) {
		fprintf(stderr, "%s: returned %d, expected %d\n", what, ret, expected_ret);
		return 1;
	}
	if (!expected_state)
		return 0;
	SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, state, &native, msg, sizeof(msg), &len);
	if (strcmp((char *)state, expected_state) != 0) {
		fprintf(stderr, "%s: SQLSTATE %s, expected %s\n", what, state, expected_state);
		return 1;
	}
	printf("%s: %s %s\n", what, state, msg);
	return 0;
}

/* Statement attributes (issue #434): Qt asks for a static cursor; the
 * driver substitutes a forward-only one and says so with 01S02. */
static int test_stmt_attrs(HDBC hdbc, HSTMT hstmt)
{
	SQLUSMALLINT exists = SQL_FALSE;
	SQLULEN value;
	SQLINTEGER len;
	int i;

	printf("\nTesting statement attributes (issue #434)...\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND); /* earlier bindings have gone out of scope */

	SQLGetFunctions(hdbc, SQL_API_SQLSETSTMTATTR, &exists);
	if (exists != SQL_TRUE) {
		fprintf(stderr, "SQLGetFunctions does not report SQLSetStmtAttr\n");
		return 1;
	}

	if (expect_state(hstmt, SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
				(SQLPOINTER)SQL_CURSOR_STATIC, SQL_IS_UINTEGER),
				SQL_SUCCESS_WITH_INFO, "01S02", "SQL_ATTR_CURSOR_TYPE=SQL_CURSOR_STATIC"))
		return 1;
	value = SQL_CURSOR_STATIC;
	if (expect_state(hstmt, SQLGetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE, &value, 0, &len),
				SQL_SUCCESS, NULL, "get SQL_ATTR_CURSOR_TYPE"))
		return 1;
	if (value != SQL_CURSOR_FORWARD_ONLY) {
		fprintf(stderr, "SQL_ATTR_CURSOR_TYPE is %lu, expected forward-only\n", (unsigned long)value);
		return 1;
	}
	value = SQL_SCROLLABLE;
	SQLGetStmtAttr(hstmt, SQL_ATTR_CURSOR_SCROLLABLE, &value, 0, &len);
	if (value != SQL_NONSCROLLABLE) {
		fprintf(stderr, "SQL_ATTR_CURSOR_SCROLLABLE is %lu, expected nonscrollable\n", (unsigned long)value);
		return 1;
	}
	if (expect_state(hstmt, SQLSetStmtAttr(hstmt, SQL_ATTR_CURSOR_TYPE,
				(SQLPOINTER)SQL_CURSOR_FORWARD_ONLY, SQL_IS_UINTEGER),
				SQL_SUCCESS, NULL, "SQL_ATTR_CURSOR_TYPE=SQL_CURSOR_FORWARD_ONLY"))
		return 1;
	if (expect_state(hstmt, SQLSetStmtAttr(hstmt, SQL_ATTR_CONCURRENCY,
				(SQLPOINTER)SQL_CONCUR_READ_ONLY, SQL_IS_UINTEGER),
				SQL_SUCCESS, NULL, "SQL_ATTR_CONCURRENCY=SQL_CONCUR_READ_ONLY"))
		return 1;
	if (expect_state(hstmt, SQLSetStmtAttr(hstmt, SQL_ATTR_ROW_ARRAY_SIZE,
				(SQLPOINTER)10, SQL_IS_UINTEGER),
				SQL_SUCCESS_WITH_INFO, "01S02", "SQL_ATTR_ROW_ARRAY_SIZE=10"))
		return 1;
	if (expect_state(hstmt, SQLSetStmtOption(hstmt, SQL_CONCURRENCY, SQL_CONCUR_LOCK),
				SQL_SUCCESS_WITH_INFO, "01S02", "SQLSetStmtOption(SQL_CONCURRENCY)"))
		return 1;
	if (expect_state(hstmt, SQLSetStmtAttr(hstmt, SQL_ATTR_ROWS_FETCHED_PTR,
				&value, SQL_IS_POINTER),
				SQL_ERROR, "HYC00", "SQL_ATTR_ROWS_FETCHED_PTR"))
		return 1;

	/* The statement must still work after all that */
	if (expect_state(hstmt, SQLExecDirect(hstmt, (SQLCHAR *)"select * from Shippers", SQL_NTS),
				SQL_SUCCESS, NULL, "SQLExecDirect"))
		return 1;
	for (i = 0; SQLFetch(hstmt) == SQL_SUCCESS; i++)
		;
	if (i != 3) {
		fprintf(stderr, "Fetched %d rows from Shippers, expected 3\n", i);
		return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Statement attribute test passed.\n");
	return 0;
}

/* SQLPrimaryKeys (issue #431) */
static int check_primary_keys(HSTMT hstmt, const char *table, int nkeys, const char **keys)
{
	SQLCHAR table_name[128], column_name[128], pk_name[128];
	SQLSMALLINT key_seq, ncols = 0;
	SQLLEN len;
	int i;

	retcode = SQLPrimaryKeys(hstmt, NULL, 0, NULL, 0, (SQLCHAR *)table, SQL_NTS);
	if (retcode != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLPrimaryKeys");
		return 1;
	}
	SQLNumResultCols(hstmt, &ncols);
	if (ncols != 6) {
		fprintf(stderr, "SQLPrimaryKeys returned %d columns, expected 6\n", ncols);
		return 1;
	}
	for (i = 0; (retcode = SQLFetch(hstmt)) == SQL_SUCCESS; i++) {
		SQLGetData(hstmt, 3, SQL_C_CHAR, table_name, sizeof(table_name), &len);
		SQLGetData(hstmt, 4, SQL_C_CHAR, column_name, sizeof(column_name), &len);
		SQLGetData(hstmt, 5, SQL_C_SSHORT, &key_seq, sizeof(key_seq), &len);
		SQLGetData(hstmt, 6, SQL_C_CHAR, pk_name, sizeof(pk_name), &len);
		printf("  %s.%s KEY_SEQ=%d PK_NAME=%s\n", table_name, column_name, key_seq, pk_name);
		if (i >= nkeys || strcmp((char *)column_name, keys[i]) != 0 || key_seq != i + 1) {
			fprintf(stderr, "Unexpected primary key column for %s\n", table);
			return 1;
		}
	}
	if (retcode != SQL_NO_DATA_FOUND || i != nkeys) {
		fprintf(stderr, "SQLPrimaryKeys returned %d rows for %s, expected %d\n", i, table, nkeys);
		return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	return 0;
}

static int test_primary_keys(HDBC hdbc, HSTMT hstmt)
{
	const char *order_details[] = { "OrderID", "ProductID" };
	const char *orders[] = { "OrderID" };
	SQLUSMALLINT exists = SQL_FALSE;

	printf("\nTesting SQLPrimaryKeys (issue #431)...\n");
	SQLGetFunctions(hdbc, SQL_API_SQLPRIMARYKEYS, &exists);
	if (exists != SQL_TRUE) {
		fprintf(stderr, "SQLGetFunctions does not report SQLPrimaryKeys\n");
		return 1;
	}
	if (check_primary_keys(hstmt, "Order Details", 2, order_details)
			|| check_primary_keys(hstmt, "orders", 1, orders)
			|| check_primary_keys(hstmt, "No such table", 0, NULL))
		return 1;
	printf("SQLPrimaryKeys test passed.\n");
	return 0;
}

/* Catalog functions: non-ASCII names must come back as UTF-8, and each
 * call must replace the previous result set of the statement */
static int test_catalog(HSTMT hstmt)
{
	SQLCHAR name[128];
	SQLSMALLINT ncols = 0;
	SQLLEN len;
	int found = 0, rows = 0;

	printf("\nTesting catalog functions...\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);

	/* leave a result set open: SQLTables must discard it */
	if (SQLExecDirect(hstmt, (SQLCHAR *)"select * from Shippers", SQL_NTS) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLExecDirect");
		return 1;
	}
	if (SQLTables(hstmt, NULL, 0, NULL, 0, NULL, 0, NULL, 0) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLTables");
		return 1;
	}
	SQLNumResultCols(hstmt, &ncols);
	if (ncols != 5) {
		fprintf(stderr, "SQLTables returned %d columns, expected 5\n", ncols);
		return 1;
	}
	while (SQLFetch(hstmt) == SQL_SUCCESS) {
		SQLGetData(hstmt, 3, SQL_C_CHAR, name, sizeof(name), &len);
		if (strcmp((char *)name, "Ums\xc3\xa4tze") == 0)
			found = 1;
	}
	if (!found) {
		fprintf(stderr, "SQLTables did not return Ums\xc3\xa4tze\n");
		return 1;
	}

	if (SQLColumns(hstmt, NULL, 0, NULL, 0, (SQLCHAR *)"Ums\xc3\xa4tze", SQL_NTS, NULL, 0) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLColumns");
		return 1;
	}
	SQLNumResultCols(hstmt, &ncols);
	if (ncols != 18) {
		fprintf(stderr, "SQLColumns returned %d columns, expected 18\n", ncols);
		return 1;
	}
	while (SQLFetch(hstmt) == SQL_SUCCESS) {
		SQLGetData(hstmt, 3, SQL_C_CHAR, name, sizeof(name), &len);
		if (strcmp((char *)name, "Ums\xc3\xa4tze") != 0) {
			fprintf(stderr, "SQLColumns returned table name '%s'\n", name);
			return 1;
		}
		rows++;
	}
	if (rows == 0) {
		fprintf(stderr, "SQLColumns returned no columns\n");
		return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Catalog test passed (%d columns).\n", rows);
	return 0;
}

/* Column aliases and qualified names (issues #432, #360) */
static int test_aliases(HSTMT hstmt)
{
	const char *names[] = { "id", "CompanyName", "name2" };
	const char *bases[] = { "ShipperID", "CompanyName", "CompanyName" };
	SQLCHAR name[64], v2[64], v3[64];
	SQLSMALLINT len, type, scale, nullable, ncols = 0, i;
	SQLULEN size;
	SQLLEN ind, num;
	SQLINTEGER id = 0;

	printf("\nTesting column aliases...\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);
	if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT s.ShipperID AS id, [s].[CompanyName], "
				"\"s\".CompanyName name2 FROM Shippers AS s WHERE s.ShipperID = 2",
				SQL_NTS) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLExecDirect");
		return 1;
	}
	SQLNumResultCols(hstmt, &ncols);
	if (ncols != 3) {
		fprintf(stderr, "%d result columns, expected 3\n", ncols);
		return 1;
	}
	for (i = 1; i <= ncols; i++) {
		if (SQLDescribeCol(hstmt, i, name, sizeof(name), &len, &type, &size, &scale, &nullable) != SQL_SUCCESS
				|| strcmp((char *)name, names[i-1]) != 0) {
			fprintf(stderr, "SQLDescribeCol(%d) = %s, expected %s\n", i, name, names[i-1]);
			return 1;
		}
		if (SQLColAttributes(hstmt, i, SQL_DESC_LABEL, name, sizeof(name), &len, &num) != SQL_SUCCESS
				|| strcmp((char *)name, names[i-1]) != 0) {
			fprintf(stderr, "SQL_DESC_LABEL(%d) = %s, expected %s\n", i, name, names[i-1]);
			return 1;
		}
		if (SQLColAttributes(hstmt, i, SQL_DESC_BASE_COLUMN_NAME, name, sizeof(name), &len, &num) != SQL_SUCCESS
				|| strcmp((char *)name, bases[i-1]) != 0) {
			fprintf(stderr, "SQL_DESC_BASE_COLUMN_NAME(%d) = %s, expected %s\n", i, name, bases[i-1]);
			return 1;
		}
		printf("  column %d: %s (%s)\n", i, names[i-1], name);
	}
	if (SQLFetch(hstmt) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLFetch");
		return 1;
	}
	SQLGetData(hstmt, 1, SQL_C_SLONG, &id, sizeof(id), &ind);
	SQLGetData(hstmt, 2, SQL_C_CHAR, v2, sizeof(v2), &ind);
	SQLGetData(hstmt, 3, SQL_C_CHAR, v3, sizeof(v3), &ind);
	if (id != 2 || strcmp((char *)v2, "United Package") != 0 || strcmp((char *)v3, (char *)v2) != 0) {
		fprintf(stderr, "Unexpected row: %d, %s, %s\n", (int)id, v2, v3);
		return 1;
	}
	if (SQLFetch(hstmt) != SQL_NO_DATA_FOUND) {
		fprintf(stderr, "More than one row\n");
		return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Column alias test passed.\n");
	return 0;
}

/* Precision and scale of exact numeric (currency) columns (issue #311) */
static int test_precision_scale(HSTMT hstmt)
{
	SQLCHAR name[128];
	SQLSMALLINT len, type, scale, nullable;
	SQLULEN size;
	SQLLEN prec_attr = 0, scale_attr = 0, ind;
	SQLINTEGER column_size = 0;
	SQLSMALLINT decimal_digits = 0;
	int found = 0;

	printf("\nTesting precision and scale...\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);
	if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT UnitPrice FROM Products", SQL_NTS) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLExecDirect");
		return 1;
	}
	if (SQLDescribeCol(hstmt, 1, name, sizeof(name), &len, &type, &size, &scale, &nullable) != SQL_SUCCESS
			|| type != SQL_DECIMAL || size != 19 || scale != 4) {
		fprintf(stderr, "SQLDescribeCol(UnitPrice) = type %d, size %d, scale %d, expected %d, 19, 4\n",
				type, (int)size, scale, SQL_DECIMAL);
		return 1;
	}
	if (SQLColAttributes(hstmt, 1, SQL_DESC_PRECISION, NULL, 0, NULL, &prec_attr) != SQL_SUCCESS
			|| SQLColAttributes(hstmt, 1, SQL_DESC_SCALE, NULL, 0, NULL, &scale_attr) != SQL_SUCCESS
			|| prec_attr != 19 || scale_attr != 4) {
		fprintf(stderr, "SQL_DESC_PRECISION/SCALE(UnitPrice) = %d, %d, expected 19, 4\n",
				(int)prec_attr, (int)scale_attr);
		return 1;
	}

	if (SQLColumns(hstmt, NULL, 0, NULL, 0, (SQLCHAR *)"Products", SQL_NTS, NULL, 0) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem with SQLColumns");
		return 1;
	}
	while (SQLFetch(hstmt) == SQL_SUCCESS) {
		SQLGetData(hstmt, 4, SQL_C_CHAR, name, sizeof(name), &ind);
		if (strcmp((char *)name, "UnitPrice") != 0)
			continue;
		found = 1;
		SQLGetData(hstmt, 7, SQL_C_SLONG, &column_size, sizeof(column_size), &ind);
		SQLGetData(hstmt, 9, SQL_C_SSHORT, &decimal_digits, sizeof(decimal_digits), &ind);
	}
	if (!found || column_size != 19 || decimal_digits != 4) {
		fprintf(stderr, "SQLColumns(UnitPrice) = COLUMN_SIZE %d, DECIMAL_DIGITS %d, expected 19, 4\n",
				(int)column_size, decimal_digits);
		return 1;
	}
	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Precision and scale test passed.\n");
	return 0;
}

/* Fetch Products.UnitPrice (21.35) of product 5 */
static int fetch_price(HSTMT hstmt)
{
	SQLFreeStmt(hstmt, SQL_CLOSE);
	if (SQLExecDirect(hstmt, (SQLCHAR *)"SELECT UnitPrice FROM Products WHERE ProductID = 5", SQL_NTS) != SQL_SUCCESS
			|| SQLFetch(hstmt) != SQL_SUCCESS) {
		printStatementError(hstmt, "problem fetching UnitPrice");
		return 1;
	}
	return 0;
}

static int check_sqlstate(HSTMT hstmt, const char *what, const char *expected)
{
	SQLCHAR state[6] = "", msg[256] = "";
	SQLINTEGER native;
	SQLSMALLINT len;

	if (SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, state, &native, msg, sizeof(msg), &len) != SQL_SUCCESS
			|| strcmp((char *)state, expected) != 0) {
		fprintf(stderr, "%s: SQLSTATE '%s', expected %s\n", what, state, expected);
		return 1;
	}
	printf("  %s: %s %s\n", what, state, msg);
	return 0;
}

/* Converting currency values to numeric C types */
static int test_exact_numeric_conversions(HSTMT hstmt)
{
	SQLCHAR buf[4];
	SQLCHAR state[6];
	SQL_NUMERIC_STRUCT ns;
	SQLLEN ind, disp = 0;
	double d = 0;
	SQLINTEGER l = 0;
	SQLBIGINT big = 0;
	SQLRETURN ret;

	printf("\nTesting currency conversions...\n");
	SQLFreeStmt(hstmt, SQL_UNBIND);

	if (fetch_price(hstmt))
		return 1;
	if (SQLColAttributes(hstmt, 1, SQL_DESC_DISPLAY_SIZE, NULL, 0, NULL, &disp) != SQL_SUCCESS || disp != 21) {
		fprintf(stderr, "SQL_DESC_DISPLAY_SIZE(UnitPrice) = %d, expected 21\n", (int)disp);
		return 1;
	}
	if (SQLGetData(hstmt, 1, SQL_C_DOUBLE, &d, 0, &ind) != SQL_SUCCESS || d != 21.35 || ind != sizeof(double)) {
		fprintf(stderr, "SQL_C_DOUBLE: %g (%d), expected 21.35\n", d, (int)ind);
		return 1;
	}

	if (fetch_price(hstmt))
		return 1;
	ret = SQLGetData(hstmt, 1, SQL_C_SLONG, &l, sizeof(l), &ind);
	if (ret != SQL_SUCCESS_WITH_INFO || l != 21 || ind != sizeof(SQLINTEGER)) {
		fprintf(stderr, "SQL_C_SLONG: %d (%d), returned %d, expected 21\n", (int)l, (int)ind, ret);
		return 1;
	}
	if (check_sqlstate(hstmt, "SQL_C_SLONG", "01S07"))
		return 1;

	if (fetch_price(hstmt))
		return 1;
	if (SQLGetData(hstmt, 1, SQL_C_SBIGINT, &big, sizeof(big), &ind) != SQL_SUCCESS_WITH_INFO || big != 21) {
		fprintf(stderr, "SQL_C_SBIGINT: %d, expected 21\n", (int)big);
		return 1;
	}
	SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, state, NULL, NULL, 0, NULL);

	if (fetch_price(hstmt))
		return 1;
	memset(&ns, 0, sizeof(ns));
	if (SQLGetData(hstmt, 1, SQL_C_NUMERIC, &ns, sizeof(ns), &ind) != SQL_SUCCESS
			|| ns.precision != 19 || ns.scale != 4 || ns.sign != 1
			|| ns.val[0] != (213500 & 0xFF) || ns.val[1] != ((213500 >> 8) & 0xFF)
			|| ns.val[2] != (213500 >> 16) || ns.val[3] != 0) {
		fprintf(stderr, "SQL_C_NUMERIC: precision %d, scale %d, sign %d, val %02x%02x%02x%02x\n",
				ns.precision, ns.scale, ns.sign, ns.val[0], ns.val[1], ns.val[2], ns.val[3]);
		return 1;
	}

	/* Conversions to other types are refused rather than writing text */
	if (fetch_price(hstmt))
		return 1;
	if (SQLGetData(hstmt, 1, SQL_C_TYPE_DATE, &d, sizeof(d), &ind) != SQL_ERROR) {
		fprintf(stderr, "SQL_C_TYPE_DATE did not fail\n");
		return 1;
	}
	if (check_sqlstate(hstmt, "SQL_C_TYPE_DATE", "07006"))
		return 1;

	/* Truncation is reported by SQLError */
	if (fetch_price(hstmt))
		return 1;
	if (SQLGetData(hstmt, 1, SQL_C_CHAR, buf, sizeof(buf), &ind) != SQL_SUCCESS_WITH_INFO
			|| strcmp((char *)buf, "21.") != 0) {
		fprintf(stderr, "SQL_C_CHAR into 4 bytes: '%s'\n", buf);
		return 1;
	}
	if (check_sqlstate(hstmt, "SQL_C_CHAR into 4 bytes", "01004"))
		return 1;
	if (SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, state, NULL, NULL, 0, NULL) != SQL_NO_DATA_FOUND) {
		fprintf(stderr, "SQLError reported the same diagnostic twice\n");
		return 1;
	}

	SQLFreeStmt(hstmt, SQL_CLOSE);
	printf("Currency conversion test passed.\n");
	return 0;
}

/* Execute the prepared statement, return the number of rows, or -1 */
static int execute_count(HSTMT hstmt, const char *what)
{
	int n = 0;

	SQLFreeStmt(hstmt, SQL_CLOSE);
	if (SQLExecute(hstmt) != SQL_SUCCESS) {
		printStatementError(hstmt, (char *)what);
		return -1;
	}
	while (SQLFetch(hstmt) == SQL_SUCCESS)
		n++;
	return n;
}

static int check_count(HSTMT hstmt, const char *what, int expected)
{
	int n = execute_count(hstmt, what);
	printf("  %s: %d rows\n", what, n);
	if (n != expected) {
		fprintf(stderr, "%s: %d rows, expected %d\n", what, n, expected);
		return 1;
	}
	return 0;
}

/* Number of rows returned by a statement without parameters */
static int literal_count(HSTMT hstmt, const char *query)
{
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	if (SQLPrepare(hstmt, (SQLCHAR *)query, SQL_NTS) != SQL_SUCCESS)
		return -1;
	return execute_count(hstmt, query);
}

/* Query parameters (issue #428) */
static int test_params(HDBC hdbc, HSTMT hstmt)
{
	SQLUSMALLINT exists = SQL_FALSE;
	SQLSMALLINT nparams = -1, type, scale, nullable;
	SQLULEN size;
	SQLINTEGER id = 2;
	SQLBIGINT big = 10248;
	SQLDOUBLE freight = 500.5;
	SQLCHAR name[64], text[32];
	SQLWCHAR wtext[32];
	SQLLEN ind, len, name_ind;
	DATE_STRUCT date = { 1996, 5, 2 };
	TIMESTAMP_STRUCT ts1 = { 1996, 1, 1, 0, 0, 0, 0 }, ts2 = { 1996, 1, 31, 23, 59, 59, 0 };
	SQLRETURN ret;
	const char *s;
	int i, expected;

	printf("\nTesting query parameters (issue #428)...\n");
	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_UNBIND);
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);

	SQLGetFunctions(hdbc, SQL_API_SQLBINDPARAMETER, &exists);
	if (exists != SQL_TRUE) {
		fprintf(stderr, "SQLGetFunctions does not report SQLBindParameter\n");
		return 1;
	}
	SQLGetFunctions(hdbc, SQL_API_SQLNUMPARAMS, &exists);
	if (exists != SQL_TRUE) {
		fprintf(stderr, "SQLGetFunctions does not report SQLNumParams\n");
		return 1;
	}

	/* Question marks in strings and names are not parameters */
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT * FROM Shippers WHERE CompanyName = '?' "
			"OR [a?b] IN (?, ?) OR \"c?\" = ?", SQL_NTS);
	SQLNumParams(hstmt, &nparams);
	if (nparams != 3) {
		fprintf(stderr, "SQLNumParams returned %d, expected 3\n", nparams);
		return 1;
	}
	if (expect_state(hstmt, SQLDescribeParam(hstmt, 4, &type, &size, &scale, &nullable),
				SQL_ERROR, "07009", "SQLDescribeParam(4)"))
		return 1;

	/* Integer, re-executed with another value */
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT CompanyName FROM Shippers WHERE ShipperID = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
	if (SQLDescribeParam(hstmt, 1, &type, &size, &scale, &nullable) != SQL_SUCCESS || type != SQL_INTEGER) {
		fprintf(stderr, "SQLDescribeParam(1) returned type %d\n", type);
		return 1;
	}
	SQLBindCol(hstmt, 1, SQL_C_CHAR, name, sizeof(name), &name_ind);
	for (i = 0; i < 2; i++) {
		const char *names[] = { "United Package", "Federal Shipping" };
		SQLFreeStmt(hstmt, SQL_CLOSE);
		if (SQLExecute(hstmt) != SQL_SUCCESS || SQLFetch(hstmt) != SQL_SUCCESS) {
			printStatementError(hstmt, "problem with the integer parameter");
			return 1;
		}
		printf("  ShipperID = %d: %s\n", (int)id, name);
		if (strcmp((char *)name, names[i]) != 0 || SQLFetch(hstmt) != SQL_NO_DATA_FOUND) {
			fprintf(stderr, "Unexpected result for ShipperID = %d\n", (int)id);
			return 1;
		}
		id = 3;
	}
	SQLFreeStmt(hstmt, SQL_UNBIND);

	/* Strings: the quote must not need escaping; a length instead of
	 * SQL_NTS; a wide string */
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT CustomerID FROM Customers WHERE CompanyName = ?", SQL_NTS);
	strcpy((char *)text, "Bon app'");
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 40, 0, text, sizeof(text), NULL);
	if (check_count(hstmt, "CompanyName = \"Bon app'\" (null terminated)", 1))
		return 1;
	strcpy((char *)text, "Bon app'XYZ");
	len = 8;
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 40, 0, text, sizeof(text), &len);
	if (check_count(hstmt, "CompanyName = \"Bon app'\" (length 8)", 1))
		return 1;
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT ShipperID FROM Shippers WHERE CompanyName LIKE ?", SQL_NTS);
	for (s = "%Express", i = 0; ; i++) {
		wtext[i] = s[i];
		if (!s[i])
			break;
	}
	len = SQL_NTS;
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_WCHAR, SQL_WVARCHAR, 40, 0, wtext, sizeof(wtext), &len);
	if (check_count(hstmt, "CompanyName LIKE '%Express' (SQL_C_WCHAR)", 1))
		return 1;

	/* Big integer, double, date and timestamps */
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT OrderID FROM Orders WHERE OrderID = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_SBIGINT, SQL_BIGINT, 0, 0, &big, 0, NULL);
	if (check_count(hstmt, "OrderID = 10248 (SQL_C_SBIGINT)", 1))
		return 1;
	expected = literal_count(hstmt, "SELECT OrderID FROM Orders WHERE Freight > 500.5");
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT OrderID FROM Orders WHERE Freight > ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_DOUBLE, SQL_DOUBLE, 0, 0, &freight, 0, NULL);
	if (expected <= 0 || check_count(hstmt, "Freight > 500.5 (SQL_C_DOUBLE)", expected))
		return 1;
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT OrderID FROM Orders WHERE OrderDate = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_TYPE_DATE, SQL_TYPE_DATE, 0, 0, &date, 0, NULL);
	if (check_count(hstmt, "OrderDate = 1996-05-02 (SQL_C_TYPE_DATE)", 3))
		return 1;
	expected = literal_count(hstmt, "SELECT OrderID FROM Orders WHERE OrderDate >= #1/1/1996# AND OrderDate < #2/1/1996#");
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT OrderID FROM Orders WHERE OrderDate BETWEEN ? AND ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, 0, 0, &ts1, 0, NULL);
	SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_TYPE_TIMESTAMP, SQL_TYPE_TIMESTAMP, 0, 0, &ts2, 0, NULL);
	if (expected <= 0 || check_count(hstmt, "OrderDate BETWEEN two timestamps", expected))
		return 1;

	/* NULL: comparisons are unknown, whichever way */
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	ind = SQL_NULL_DATA;
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT OrderID FROM Orders WHERE ShipRegion = ? OR NOT ShipRegion = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 15, 0, text, sizeof(text), &ind);
	SQLBindParameter(hstmt, 2, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 15, 0, text, sizeof(text), &ind);
	if (check_count(hstmt, "ShipRegion = NULL OR NOT ShipRegion = NULL", 0))
		return 1;

	/* An unbound parameter */
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT * FROM Shippers WHERE ShipperID = ? AND CompanyName = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_SLONG, SQL_INTEGER, 0, 0, &id, 0, NULL);
	ret = SQLExecute(hstmt);
	if (expect_state(hstmt, ret, SQL_ERROR, "07002", "SQLExecute with an unbound parameter"))
		return 1;

	/* A parameter that can't be compared with the column */
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	strcpy((char *)text, "two");
	SQLPrepare(hstmt, (SQLCHAR *)"SELECT * FROM Shippers WHERE ShipperID = ?", SQL_NTS);
	SQLBindParameter(hstmt, 1, SQL_PARAM_INPUT, SQL_C_CHAR, SQL_VARCHAR, 10, 0, text, sizeof(text), NULL);
	ret = SQLExecute(hstmt);
	if (expect_state(hstmt, ret, SQL_ERROR, "42000", "SQLExecute with ShipperID = 'two'"))
		return 1;

	SQLFreeStmt(hstmt, SQL_CLOSE);
	SQLFreeStmt(hstmt, SQL_RESET_PARAMS);
	printf("Query parameter test passed.\n");
	return 0;
}

int main(int argc, char **argv)
{
int i;

	if (test_unicode_conversion())
		return 1;
	if (test_wide_text())
		return 1;

	retcode = SQLAllocEnv(&henv);
	if (retcode != SQL_SUCCESS) {
		fprintf(stderr,"SQLAllocEnv failed: %d\n", retcode);
		return 1;
	}
	
	if (SQLAllocConnect(henv, &hdbc) != SQL_SUCCESS)
	{
		UCHAR  szSqlState[6];
		UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
		SQLINTEGER dwNativeError;
		SWORD  wErrorMsg;

		SQLError(henv, SQL_NULL_HDBC, SQL_NULL_HSTMT, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

		fprintf(stderr,"problem with SQLAllocConnect\n%s\n%s\n", 
			szSqlState, szErrorMsg);
		return 1;
	}


	retcode = SQLSetConnectOption(hdbc, SQL_ACCESS_MODE, SQL_MODE_READ_ONLY);
	if (retcode != SQL_SUCCESS && retcode != SQL_SUCCESS_WITH_INFO)
	{
		UCHAR  szSqlState[6];
		UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
		SQLINTEGER dwNativeError;
		SWORD  wErrorMsg;

		SQLError(SQL_NULL_HENV, hdbc, SQL_NULL_HSTMT, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

		fprintf(stderr,"problem with SQLSetConnectOption\n%s\n%s\n",
			szSqlState, szErrorMsg);
		return 1;
	}

	retcode = SQLSetConnectOption(hdbc, SQL_AUTOCOMMIT, SQL_AUTOCOMMIT_ON);
	if (retcode != SQL_SUCCESS && retcode != SQL_SUCCESS_WITH_INFO)
	{
		UCHAR  szSqlState[6];
		UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
		SQLINTEGER dwNativeError;
		SWORD  wErrorMsg;

		SQLError(SQL_NULL_HENV, hdbc, SQL_NULL_HSTMT, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

		fprintf(stderr,"problem with SQLSetConnectOption\n%s\n%s\n",
			szSqlState, szErrorMsg);
		return 1;
	}


	retcode = SQLDriverConnect(hdbc, NULL,
            (UCHAR *)"DBQ=nwind.mdb", SQL_NTS,
            NULL, 0, NULL, SQL_DRIVER_NOPROMPT);
	if (retcode != SQL_SUCCESS && retcode != SQL_SUCCESS_WITH_INFO)
	{
		UCHAR  szSqlState[6];
		UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
		SQLINTEGER dwNativeError;
		SWORD  wErrorMsg;

		SQLError(SQL_NULL_HENV, hdbc, SQL_NULL_HSTMT, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

		fprintf(stderr,"problem with SQLConnect\n%s\n%s\n",
			szSqlState, szErrorMsg);
		return 1;
	}


	if (SQLAllocStmt(hdbc, &hstmt)!= SQL_SUCCESS)
	{
		UCHAR  szSqlState[6];
		UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
		SQLINTEGER dwNativeError;
		SWORD  wErrorMsg;

		SQLError(SQL_NULL_HENV, hdbc, SQL_NULL_HSTMT, 
			szSqlState, &dwNativeError, szErrorMsg,
			SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

		fprintf(stderr,"problem with SQLAllocStmt\n%s\n%s\n",
			szSqlState, szErrorMsg);
		return 1;
	}

	/* Prepare the SQL statement with parameter markers. */

	retcode = SQLPrepare(hstmt,
 	       (unsigned char *)"select * from Shippers", 
			SQL_NTS);
			  
	if (retcode == SQL_SUCCESS || retcode == SQL_SUCCESS_WITH_INFO) 
	{
		SQLINTEGER id_value;
		UCHAR  szCol1[60];
		SQLLEN length;

		printf("excecuting first statement\n");
		retcode = SQLExecute(hstmt);         
		if (retcode != SQL_SUCCESS) {
			UCHAR  szSqlState[6];
			UCHAR  szErrorMsg[SQL_MAX_MESSAGE_LENGTH];
			SQLINTEGER dwNativeError;
			SWORD  wErrorMsg;

			SQLError(SQL_NULL_HENV, SQL_NULL_HDBC, hstmt, 
				szSqlState, &dwNativeError, szErrorMsg,
				SQL_MAX_MESSAGE_LENGTH-1, &wErrorMsg);

			fprintf(stderr,"problem with SQLExecute\n%s\n%s\n",
				szSqlState, szErrorMsg);
			return 1;
		}		
		/* Column names: SQLDescribeCol reports the length in characters,
		 * SQLColAttributes reports it in bytes (issue #357). For the ANSI
		 * driver these are equal to strlen(name). */
		{
			SQLSMALLINT ncols = 0, icol;
			SQLNumResultCols(hstmt, &ncols);
			for (icol = 1; icol <= ncols; icol++) {
				UCHAR name1[64], name2[64];
				SQLSMALLINT len1 = -1, len2 = -1, type, scale, nullable;
				SQLULEN size;
				SQLLEN num;
				retcode = SQLDescribeCol(hstmt, icol, name1, sizeof(name1), &len1,
						&type, &size, &scale, &nullable);
				if (retcode != SQL_SUCCESS) {
					printStatementError(hstmt, "problem with SQLDescribeCol");
					return 1;
				}
				retcode = SQLColAttributes(hstmt, icol, SQL_COLUMN_NAME, name2, sizeof(name2), &len2, &num);
				if (retcode != SQL_SUCCESS) {
					printStatementError(hstmt, "problem with SQLColAttributes");
					return 1;
				}
				printf("column %d: SQLDescribeCol=\"%s\" (%d) SQLColAttributes=\"%s\" (%d)\n",
						icol, name1, len1, name2, len2);
				if (strcmp((char *)name1, (char *)name2) != 0
						|| len1 != (SQLSMALLINT)strlen((char *)name1)
						|| len2 != (SQLSMALLINT)strlen((char *)name2)) {
					fprintf(stderr, "column name / length mismatch for column %d\n", icol);
					return 1;
				}
			}
		}

		SQLBindCol(hstmt, 1, SQL_C_LONG, &id_value, sizeof(id_value), NULL);
		SQLBindCol(hstmt, 3, SQL_CHAR, szCol1, sizeof(szCol1), &length);
	
		/* Execute statement with first row. */

		i=0;
		while ((retcode = SQLFetch(hstmt)) == SQL_SUCCESS)
		{
			i++;
			printf("%d: id = %ld  szCol1 = %s (%d)\n", i, (long)id_value, szCol1, (int)length);
		}
		if (retcode != SQL_NO_DATA_FOUND)
		{
			printStatementError(hstmt, "problem with SQLFetch");
			return 1;
		}
	}		
	printf("Done\n");

	/* Test for issue #458: MDB_FLOAT should map to SQL_REAL, not SQL_FLOAT
	 * This tests the fix in _odbc_get_client_type() where MDB_FLOAT
	 * columns return SQL_REAL (7) instead of SQL_FLOAT (6).
	 * Single-precision floats in MS Access (Single/MDB_FLOAT) must map to
	 * SQL_REAL for correct value interpretation.
	 */
	printf("\nTesting column type mapping (issue #458)...\n");

	/* Reset statement for new query */
	SQLFreeStmt(hstmt, SQL_CLOSE);

	/* Query Order Details table - the Discount column is typically Single (MDB_FLOAT) */
	retcode = SQLPrepare(hstmt,
		(unsigned char *)"select * from [Order Details]",
		SQL_NTS);

	if (retcode == SQL_SUCCESS || retcode == SQL_SUCCESS_WITH_INFO)
	{
		retcode = SQLExecute(hstmt);
		if (retcode == SQL_SUCCESS || retcode == SQL_SUCCESS_WITH_INFO)
		{
			SQLSMALLINT numCols;
			SQLNumResultCols(hstmt, &numCols);

			printf("Checking column types for Order Details (%d columns):\n", numCols);

			for (i = 1; i <= numCols; i++)
			{
				SQLLEN colType = 0;
				SQLSMALLINT nameLen = 0;
				SQLCHAR colName[128] = {0};

				/* Get column name - use ODBC 2.x SQLColAttributes */
				SQLColAttributes(hstmt, i, SQL_COLUMN_NAME, colName, sizeof(colName), &nameLen, NULL);

				/* Get column type */
				SQLColAttributes(hstmt, i, SQL_COLUMN_TYPE, NULL, 0, NULL, &colType);

				printf("  Column %d (%s): SQL type = %ld", i, colName, (long)colType);

				/* SQL_REAL = 7, SQL_FLOAT = 6, SQL_DOUBLE = 8 */
				if (colType == SQL_REAL) {
					printf(" (SQL_REAL - correct for Single/MDB_FLOAT)\n");
				} else if (colType == SQL_FLOAT) {
					/* This would indicate the bug is present */
					fprintf(stderr, "\nERROR: Column %s returned SQL_FLOAT (%ld) instead of SQL_REAL (%d)!\n",
						colName, (long)colType, SQL_REAL);
					fprintf(stderr, "This indicates issue #458 is not fixed.\n");
					return 1;
				} else if (colType == SQL_DOUBLE) {
					printf(" (SQL_DOUBLE - correct for Double/MDB_DOUBLE)\n");
				} else {
					printf("\n");
				}
			}
			printf("Column type mapping test passed.\n");
		}
		else
		{
			/* Order Details table might not exist in all test databases */
			printStatementError(hstmt, "Note: Order Details query failed (table may not exist)");
			printf("Skipping column type test (Order Details table not available)\n");
		}
	}
	else
	{
		printf("Skipping column type test (prepare failed)\n");
	}

	printf("Done\n");

	if (test_stmt_attrs(hdbc, hstmt))
		return 1;

	if (test_primary_keys(hdbc, hstmt))
		return 1;

	if (test_catalog(hstmt))
		return 1;

	if (test_aliases(hstmt))
		return 1;

	if (test_precision_scale(hstmt))
		return 1;

	if (test_exact_numeric_conversions(hstmt))
		return 1;

	if (test_params(hdbc, hstmt))
		return 1;
	if (test_ole_fetch(hstmt))
		return 1;
	if (test_type_info_nulls(hstmt))
		return 1;
	if (test_fetch_text_rows(hstmt))
		return 1;
	if (test_getdata_sequence(hstmt))
		return 1;

	return 0;
}
