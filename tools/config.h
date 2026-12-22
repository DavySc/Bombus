/* The configuration of the command: bombus.toml, .editorconfig and the flags that set an option, resolved into
   the options for one text; and the reports about options (--print-config, --explain, --list-*, --infer).
   Uses only bombus.h.  usage() in bombus.c documents what a person sees of it. */
#ifndef BM_CONFIG_H
#define BM_CONFIG_H
#include <stdio.h>
#ifdef _WIN32
#include <wchar.h>
#endif
#include "bombus.h"

typedef struct Cfg Cfg;

/* where a value comes from, weakest first; a stronger layer wins, in one layer the later setting */
enum { CFG_DEFAULT = 1, CFG_EDITORCONFIG, CFG_FILE, CFG_FLAG };

/* the options for one text: opt.style is left NULL (the struct may move), cfg_options fills it in */
typedef struct { BmOptions opt; BmStyle style; } CfgOptions;
static inline BmOptions cfg_options(const CfgOptions *o)
{
	BmOptions r = o->opt;
	r.style = &o->style;
	return r;
}

/* out of memory ends the process with exit 2: nothing is written before the options are known */
Cfg *cfg_new(void);
void cfg_free(Cfg *c);

/* the messages go to buf (n bytes, NUL-terminated; the last one, ended by a line break) and not to stderr: for an
   editor that reads the configuration in-process, where stderr may be its own screen */
void cfg_errors(Cfg *c, char *buf, size_t n);

/* The functions below that return int: 0, or -1 with a message on stderr (or in cfg_errors's buffer) */

/* --config FILE, --no-config (NULL), --config-root DIR, --editorconfig */
void cfg_use_file(Cfg *c, const char *file);
int cfg_use_root(Cfg *c, const char *dir);
void cfg_use_editorconfig(Cfg *c);
/* KEY=VALUE of --set or --default (flag names it); or a flag of its own (-t, --dialect) for key and value */
int cfg_assign(Cfg *c, int layer, const char *flag, const char *assignment);
int cfg_flag(Cfg *c, const char *flag, const char *key, const char *value);

/* the options for the text at path (NULL: no path, the current directory) over base (limits, today) */
int cfg_resolve(Cfg *c, const char *path, const BmOptions *base, CfgOptions *out);
/* cfg_resolve, then every override of the files it used, and the library's self-test of each style */
int cfg_check(Cfg *c, const char *path, const BmOptions *base, const char *name, int quiet);
/* dialect and template of the flags alone, for --infer */
int cfg_flags_only(Cfg *c, const BmOptions *base, CfgOptions *out);

/* the options of the last cfg_resolve on stdout; name: the text they are for, or NULL */
void cfg_print(Cfg *c, const CfgOptions *o, const char *name, int json);

int cfg_explain(const char *name);
void cfg_list_options(int json);
void cfg_list_rules(int json);

/* a place in an example that the derived style does not explain */
typedef struct { const char *file; size_t line, column; int rule; const char *msg; } CfgPlace;
void cfg_print_inferred(const CfgOptions *o, const BmShown *shown, const BmInferStats *stats, size_t nfiles,
                        const CfgPlace *left, size_t nleft, size_t wrong, size_t lines, int json);

const char *cfg_severity_name(int severity);
/* a path is UTF-8, on Windows too: the file at it for reading, or NULL (errno); the same path for a wide function there,
   for the caller to free, or NULL (errno) */
FILE *path_open(const char *path);
#ifdef _WIN32
wchar_t *path_wide(const char *path);
#endif
void json_string(FILE *o, const char *s);
#endif
