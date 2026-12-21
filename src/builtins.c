/* Built-in function and type names of SQL Server (and PostgreSQL's types), lowercase and sorted by
   byte: the names the checker wants lowercase when the parser gave a word the
   role of a function or a type (user functions and types keep their case). */
#include <string.h>
#include "bm.h"

static const char *const functions[] = {
	"abs", "acos", "ai_generate_chunks", "ai_generate_embeddings", "app_name", "approx_count_distinct",
	"approx_percentile_cont", "approx_percentile_disc", "ascii", "asin", "atan", "atn2", "avg",
	"base64_decode", "base64_encode", "binary_checksum", "bit_count", "cast", "ceiling", "char",
	"charindex", "checksum", "checksum_agg", "choose", "coalesce", "col_length", "col_name",
	"columnproperty", "compress", "concat", "concat_ws", "context_info", "convert", "cos", "cot", "count",
	"count_big", "cume_dist", "current_timestamp", "current_user", "cursor_status", "datalength",
	"date_bucket", "dateadd", "datediff", "datediff_big", "datefromparts", "datename", "datepart",
	"datetime2fromparts", "datetimefromparts", "datetrunc", "day", "db_id", "db_name", "decompress",
	"degrees", "dense_rank", "difference", "edit_distance", "edit_distance_similarity", "eomonth",
	"error_line", "error_message", "error_number", "error_procedure", "error_severity", "error_state",
	"exp", "file_id", "file_name", "first_value", "floor", "format", "formatmessage", "generate_series",
	"get_bit", "getdate", "getutcdate", "greatest", "grouping", "grouping_id", "has_perms_by_name",
	"hashbytes", "host_name", "ident_current", "identity", "iif", "is_member", "is_srvrolemember",
	"isdate", "isjson", "isnull", "isnumeric", "jaro_winkler_distance", "jaro_winkler_similarity",
	"json_array", "json_arrayagg", "json_modify", "json_object", "json_objectagg", "json_path_exists",
	"json_query", "json_value", "lag", "last_value", "lead", "least", "left", "left_shift", "len", "log",
	"log10", "lower", "ltrim", "max", "min", "month", "nchar", "newid", "newsequentialid", "ntile",
	"nullif", "object_definition", "object_id", "object_name", "object_schema_name", "objectproperty",
	"openjson", "openquery", "openrowset", "openxml", "original_login", "parse", "parsename", "patindex",
	"percent_rank", "percentile_cont", "percentile_disc", "pi", "power", "product", "quotename",
	"radians", "rand", "rank", "regexp_count", "regexp_instr", "regexp_like", "regexp_matches",
	"regexp_replace", "regexp_split_to_table", "regexp_substr", "replace", "replicate", "reverse",
	"right", "right_shift", "round", "row_number", "rowcount_big", "rtrim", "schema_id", "schema_name",
	"scope_identity", "serverproperty", "session_context", "session_user", "set_bit", "sign", "sin",
	"soundex", "space", "sqrt", "square", "stdev", "stdevp", "str", "string_agg", "string_escape",
	"string_split", "stuff", "substring", "sum", "suser_name", "suser_sname", "switchoffset",
	"sysdatetime", "sysdatetimeoffset", "system_user", "sysutcdatetime", "tan", "timefromparts",
	"todatetimeoffset", "translate", "trigger_nestlevel", "trim", "try_cast", "try_convert", "try_parse",
	"type_id", "type_name", "unicode", "unistr", "upper", "user", "user_id", "user_name", "var", "varp",
	"vector_distance", "vector_norm", "vector_normalize", "vector_search", "vectorproperty", "xact_state",
	"year",
};

static const char *const types[] = {
	"bigint", "binary", "bit", "char", "cursor", "date", "datetime", "datetime2", "datetimeoffset",
	"decimal", "double", "float", "geography", "geometry", "hierarchyid", "image", "int", "json", "money",
	"nchar", "ntext", "numeric", "nvarchar", "precision", "real", "rowversion", "smalldatetime",
	"smallint", "smallmoney", "sql_variant", "sysname", "table", "text", "time", "timestamp", "tinyint",
	"uniqueidentifier", "varbinary", "varchar", "varying", "vector", "xml",
};

/* PostgreSQL's types beyond SQL Server's */
static const char *const pg_types[] = {
	"bigserial", "bool", "boolean", "bytea", "character", "cidr", "float4", "float8", "inet", "int2", "int4",
	"int8", "integer", "interval", "jsonb", "macaddr", "oid", "record", "regclass", "serial", "smallserial",
	"timestamptz", "timetz", "trigger", "tsquery", "tsvector", "uuid", "varbit", "void",
};

/* SQL Server's @@ functions (a variable may be named @@x too) */
static const char *const variables[] = {
	"@@connections", "@@cpu_busy", "@@cursor_rows", "@@datefirst", "@@dbts", "@@error", "@@fetch_status",
	"@@identity", "@@idle", "@@io_busy", "@@langid", "@@language", "@@lock_timeout", "@@max_connections",
	"@@max_precision", "@@microsoftversion", "@@nestlevel", "@@options", "@@pack_received", "@@pack_sent",
	"@@packet_errors", "@@procid", "@@remserver", "@@rowcount", "@@servername", "@@servicename", "@@spid",
	"@@textsize", "@@timeticks", "@@total_errors", "@@total_read", "@@total_write", "@@trancount", "@@version",
};

/* words that are keywords only where the grammar expects them and that the word table (words.h) does not hold: what
   may be written in capitals when the parser says keyword (tok.c) */
static const char *const context[] = {
	"absolute", "append", "array", "ascii", "atomic", "auto", "base64", "begin_dialog", "both", "called",
	"caller", "cascaded", "catalog", "ccsid", "collation", "committed", "concurrent", "constant", "contained",
	"conversation", "counter", "cube", "cycle", "day", "days", "definer", "delay", "deterministic", "dialog",
	"disabled", "disallow", "distribute", "dynamic", "dynamic_only", "each", "elements", "enabled",
	"encryption", "exclude", "explicit", "false", "fast_forward", "first", "flush", "following", "force",
	"forceseek", "forward_only", "found", "global", "groups", "hash", "hint", "hour", "hours", "ignore",
	"ilike", "immediate", "immutable", "include", "increment", "inherited", "inline", "inout", "input",
	"insensitive", "invoker", "isolation", "json", "keyset", "label", "language", "last", "lateral", "leading",
	"leakproof", "level", "limit", "local", "localtime", "locked", "login", "lower", "mark", "materialized",
	"max_recursion", "maxdop", "maxrecursion", "maxvalue", "minute", "minutes", "minvalue", "mode", "modifies",
	"month", "months", "move", "name", "native_compilation", "natural", "no", "nocount", "noexpand", "nolock",
	"none", "nothing", "notify", "nowait", "nulls", "object", "only", "optimistic", "optimize", "ordinality",
	"others", "overlaps", "overriding", "owner", "paglock", "parallel", "path", "persisted", "placing",
	"preceding", "prior", "query", "range", "raw", "read_only", "readonly", "readpast", "reads", "receive",
	"recompile", "recursive", "relative", "release", "repeatable", "replace", "resample", "respect",
	"restricted", "result", "returned_sqlstate", "returning", "reverse", "role", "rollup", "root", "row",
	"rowlock", "rows", "safe", "savepoint", "scalar", "schemabinding", "scroll", "scroll_locks", "second",
	"seconds", "security", "self", "send", "sensitive", "sequence", "serializable", "server", "setof", "sets",
	"share", "similar", "skip", "slice", "snapshot", "specific", "sql", "sqlexception", "sqlstate",
	"sqlwarning", "stable", "start", "static", "strict", "symmetric", "synonym", "system_time", "tablock",
	"tablockx", "time", "timestamp", "trailing", "true", "type", "type_warning", "unbounded", "uncommitted",
	"unknown", "unsafe", "updlock", "value", "view_metadata", "volatile", "wait", "window", "without", "work",
	"xact_abort", "xlock", "xml", "xmlattributes", "year", "years", "zone",
};

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int find(const char *const *list, size_t count, const char *s, size_t n)
{
	size_t lo = 0, hi = count;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2, i = 0;
		const char *w = list[mid];
		int c = 0;
		for (; i < n && w[i]; i++)
			if ((c = lower((unsigned char)s[i]) - (unsigned char)w[i])) break;
		if (!c) c = i < n ? 1 : w[i] ? -1 : 0;
		if (!c) return 1;
		if (c < 0) hi = mid;
		else lo = mid + 1;
	}
	return 0;
}

int bm_builtin_function(const char *s, size_t n) { return find(functions, sizeof functions / sizeof *functions, s, n); }
int bm_builtin_type(const char *s, size_t n) { return find(types, sizeof types / sizeof *types, s, n); }
int bm_builtin_type_in(const char *s, size_t n, unsigned dialect)
{
	return bm_builtin_type(s, n) || (dialect == BM_OPT_PG && find(pg_types, sizeof pg_types / sizeof *pg_types, s, n));
}
int bm_builtin_variable(const char *s, size_t n) { return find(variables, sizeof variables / sizeof *variables, s, n); }
int bm_context_word(const char *s, size_t n) { return find(context, sizeof context / sizeof *context, s, n); }

/* for the tests: the lists are sorted */
int bm_builtins_sorted(void)
{
	for (size_t i = 1; i < sizeof functions / sizeof *functions; i++) if (strcmp(functions[i - 1], functions[i]) >= 0) return 0;
	for (size_t i = 1; i < sizeof types / sizeof *types; i++) if (strcmp(types[i - 1], types[i]) >= 0) return 0;
	for (size_t i = 1; i < sizeof variables / sizeof *variables; i++) if (strcmp(variables[i - 1], variables[i]) >= 0) return 0;
	for (size_t i = 1; i < sizeof context / sizeof *context; i++) if (strcmp(context[i - 1], context[i]) >= 0) return 0;
	for (size_t i = 1; i < sizeof pg_types / sizeof *pg_types; i++) if (strcmp(pg_types[i - 1], pg_types[i]) >= 0) return 0;
	return 1;
}
