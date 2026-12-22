#!/bin/sh
# the configuration of the command: bombus.toml, the flags, the reports. usage: sh tests/cli_config.sh path/to/bombus
case $1 in /*|[A-Za-z]:*) BIN=$1 ;; *) BIN=$PWD/$1 ;; esac
D=$(mktemp -d) || exit 2
trap 'rm -rf "$D"' EXIT
D=$(cd "$D" && pwd -P)
cd "$D" || exit 2
fail=0
bad() { echo "cli_config: $1"; fail=1; }
# opt KEY ARGS..: the value of an option as --print-config tells it, without its source
opt() { k=$1; shift; "$BIN" --print-config "$@" 2>&1 | sed -n "s/^$k = \([^ ]*\)  # .*/\1/p"; }
src() { k=$1; shift; "$BIN" --print-config "$@" 2>&1 | sed -n "s/^$k = [^ ]*  # //p"; }
is() { [ "$2" = "$3" ] || bad "$1: '$2', not '$3'"; }
# refused TEXT ARGS..: exit 2, the message has TEXT, nothing on stdout
refused() {
	t=$1; shift
	"$BIN" "$@" > out 2> err < /dev/null; r=$?
	[ $r -eq 2 ] || bad "$*: exit $r, not 2"
	[ ! -s out ] || bad "$*: something on stdout"
	grep -qF -e "$t" err || bad "$*: the message is '$(cat err)', not '$t'"
}
PY=
for c in python3 python; do if "$c" -c 1 >/dev/null 2>&1; then PY=$c; break; fi; done
json() { [ -z "$PY" ] || "$PY" -I -c "import json, sys
d = json.load(sys.stdin.buffer)
assert $2, d" < "$1" || bad "$3"; }

# 1. discovery: the nearest file, bombus.toml before .bombus.toml, no file, --no-config, --config, stdin
mkdir -p p/a/b p/c q
UGLY='select a,b from t'
for f in p/x.sql p/a/x.sql p/a/b/x.sql p/c/x.sql q/x.sql; do printf '%s\n' "$UGLY" > $f; done
echo 'keyword-case = "upper"' > p/bombus.toml
echo 'indent.width = 2' > p/a/.bombus.toml
is "the file in the directory" "$(opt keyword-case p/x.sql)" '"upper"'
is "the file above" "$(opt keyword-case p/c/x.sql)" '"upper"'
is "the nearest file wins" "$(opt indent.width p/a/b/x.sql)" 2
is "and is not merged with the one above" "$(opt keyword-case p/a/b/x.sql)" '"lower"'
is "no file" "$(opt keyword-case q/x.sql)" '"lower"'
is "the source" "$(src keyword-case p/c/x.sql)" "p/bombus.toml:1"
is "the source of a preset value" "$(src comma p/c/x.sql)" preset
echo 'indent.width = 3' > p/a/bombus.toml
is "bombus.toml before .bombus.toml" "$(opt indent.width p/a/x.sql)" 3
is "--no-config" "$(opt keyword-case --no-config p/x.sql)" '"lower"'
is "--config" "$(opt indent.width --config p/a/.bombus.toml p/x.sql)" 2
is "stdin: the current directory" "$(cd p/c && printf '%s\n' "$UGLY" | "$BIN" -)" "SELECT a, b FROM t"
is "--stdin-filepath" "$(printf '%s\n' "$UGLY" | "$BIN" --stdin-filepath p/new/dir/../x.sql -)" "SELECT a, b FROM t"
printf 'select a or\n' | "$BIN" --check --name N --stdin-filepath p/x.sql - 2>&1 | grep -q '^N:1:' || bad "--stdin-filepath: the findings do not carry --name"
is "a relative path with .." "$(opt keyword-case q/../p/x.sql)" '"upper"'
is "--config-root: a file outside of it is not searched for" "$(opt keyword-case --config-root q p/x.sql)" '"lower"'
is "--config-root: nor one above it" "$(opt keyword-case --config-root p/c p/c/x.sql)" '"lower"'
is "--config-root: the directory itself" "$(opt keyword-case --config-root p p/c/x.sql)" '"upper"'
refused "--config-root wants a directory" --config-root nowhere p/x.sql
refused "do not go together" --no-config --config p/bombus.toml p/x.sql
refused "nope.toml:1:1: config: cannot be read" --config nope.toml p/x.sql
mkdir -p p/isdir/bombus.toml; printf '%s\n' "$UGLY" > p/isdir/x.sql
is "a directory named bombus.toml is none" "$(opt keyword-case p/isdir/x.sql)" '"upper"'

# 2. one run, files under different configurations; Markdown and --range/--lines use them too
cp -r p w
"$BIN" -w w/x.sql w/a/x.sql w/c/x.sql q/x.sql || bad "-w over several directories: exit $?"
is "-w: upper" "$(cat w/x.sql w/c/x.sql)" "$(printf 'SELECT a, b FROM t\nSELECT a, b FROM t')"
is "-w: lower" "$(cat w/a/x.sql q/x.sql)" "$(printf 'select a, b from t\nselect a, b from t')"
printf 'Text\n```sql\nselect a,b from t\n```\n' > p/m.md
is "Markdown" "$("$BIN" p/m.md | sed -n 3p)" "SELECT a, b FROM t"
printf 'select a from t\nselect b from t\n' > p/r.sql
is "--lines" "$("$BIN" --lines 2:2 p/r.sql)" "$(printf 'select a from t\nSELECT b FROM t')"
is "--range" "$("$BIN" --range 0:15 p/r.sql)" "$(printf 'SELECT a FROM t\nselect b from t')"

# 3. what wins: --set, the file's overrides, the file, what it extends, .editorconfig, --default, the preset
mkdir -p l/sub
printf 'select a\n' > l/x.sql; cp l/x.sql l/y.sql
cat > l/base.toml <<'E'
version = 1
indent.width = 5
lint.long-limit = 111
[[overrides]]
files = ["*"]
align.set = 7
align.declare = 7
E
cat > l/bombus.toml <<'E'
extends = "base.toml"
indent.width = 6
align.set = 6
[[overrides]]
files = ["x.sql"]
indent.width = 7
E
printf 'root = true\n[*]\nindent_size = 3\nmax_line_length = 99\ninsert_final_newline = true\n' > l/.editorconfig
is "the preset" "$(opt indent.width --no-config l/x.sql)" 4
is "--default" "$(opt indent.width --no-config --default indent.width=2 l/x.sql)" 2
is ".editorconfig over --default" "$(opt indent.width --no-config --editorconfig --default indent.width=2 l/x.sql)" 3
is "the file over .editorconfig" "$(opt indent.width --editorconfig --default indent.width=2 l/y.sql)" 6
is "its override over its keys" "$(opt indent.width --editorconfig --default indent.width=2 l/x.sql)" 7
is "--set over all" "$(opt indent.width --editorconfig --set indent.width=8 --default indent.width=2 l/x.sql)" 8
is "the last --set" "$(opt indent.width --set indent.width=8 --set indent.width=1 l/x.sql)" 1
is "the extended file over .editorconfig" "$(opt lint.long-limit --editorconfig l/x.sql)" 111
is "its own keys over the overrides of what it extends" "$(opt align.set l/x.sql)" 6
is "the overrides of what it extends" "$(opt align.declare l/x.sql)" 7
is "the source of an override" "$(src indent.width l/x.sql)" "l/bombus.toml:6"
is "the source of an extended key" "$(src lint.long-limit l/x.sql)" "l/base.toml:3"
is "the source of --set" "$(src indent.width --set indent.width=8 l/x.sql)" "--set"
is "the source of --default" "$(src comma --default comma=leading l/x.sql)" "--default"
printf 'dialect = "db2"\ntemplate = true\ntab-width = 8\n' > d.toml
is "dialect of the file" "$(opt dialect --config d.toml x.sql)" '"db2"'
is "--dialect over the file" "$(opt dialect --config d.toml --dialect pg x.sql)" '"pg"'
is "--set dialect" "$(opt dialect --config d.toml --set dialect=tsql x.sql)" '"tsql"'
is "--default dialect under the file" "$(opt dialect --config d.toml --default dialect=pg x.sql)" '"db2"'
is "template of the file" "$(opt template --config d.toml x.sql)" true
is "--set template" "$(opt template --config d.toml --set template=false x.sql)" false
is "--tab-width over the file" "$(opt tab-width --config d.toml --tab-width 2 x.sql)" 2
refused "--set wants KEY=VALUE" --set comma l/x.sql
refused "--set: no option coma; did you mean comma?" --set coma=leading l/x.sql
refused "--default: comma: not one of its values: trailing, leading" --default comma=up l/x.sql
refused "--set needs a value" l/x.sql --set

# 4. .editorconfig only when asked for: --editorconfig, or editorconfig = true
is ".editorconfig is not read unasked" "$(opt final-newline l/x.sql)" '"keep"'
is "--editorconfig" "$(opt final-newline --editorconfig l/x.sql)" '"always"'
is "its source" "$(src final-newline --editorconfig l/x.sql)" "l/.editorconfig:5"
mkdir -p e/sub
printf 'editorconfig = true\n' > e/bombus.toml
printf '[*]\nindent_style = tab\nindent_size = 4\ntab_width = 8\nend_of_line = crlf\n[*.{py,sql}]\ntab_width = 3 ; three\n[sub/**.sql]\nindent_style = space\nindent_size = 2\ntab_width = unset\n[[!a-w]?.sql]\nmax_line_length = 77\nindent_size = 50\n' > e/.editorconfig
is "indent_style = tab" "$(opt indent.style e/x.sql)" '"tab"'
is "tab_width is the indent of tabs, {a,b}" "$(opt indent.width e/x.sql)" 3
is "tab_width of another file" "$(opt indent.width e/x.txt)" 8
is "a section with a path" "$(opt indent.width e/sub/x.sql)" 2
is "end_of_line" "$(opt end-of-line e/sub/x.sql)" '"crlf"'
is "max_line_length, [!a-w]" "$(opt lint.long-limit e/xy.sql)" 77
is "max_line_length, not matched" "$(opt lint.long-limit e/ab.sql)" 150

# 5. overrides: patterns, dialects, the later one wins
mkdir -p o/old/deep/er o/new
cat > o/bombus.toml <<'E'
[[overrides]]
files = ["old/**/*.sql",   # with any number of directories, none too
         "*.pg.sql",
]
dialect = "pg"
[overrides.indent]
width = 2
[[overrides]]
files = ["new/?.sql"]
indent.width = 3
[[overrides]]
files = ["old/deep/**"]
indent.width = 5
[[overrides]]
files = ["new/*"]
comma = "leading"
E
is "** without a directory" "$(opt indent.width o/old/x.sql)" 2
is "** and the later override" "$(opt indent.width o/old/deep/er/x.sql)" 5
is "** at the end keeps the other keys" "$(opt dialect o/old/deep/er/x.sql)" '"pg"'
is "a name in any directory" "$(opt dialect o/new/sub/x.pg.sql)" '"pg"'
is "? is one character" "$(opt indent.width o/new/a.sql)" 3
is "? is one character of two bytes" "$(opt indent.width "o/new/$(printf '\303\251').sql")" 3
is "? is not two" "$(opt indent.width o/new/ab.sql)" 4
is "* stays in its directory" "$(opt comma o/new/sub/a.sql)" '"trailing"'
is "a path is relative to the file" "$(opt indent.width o/new/old/x.sql)" 4
printf 'create function f() returns integer language plpgsql as $$ begin return a::int; end; $$;\n' > o/f.pg.sql
"$BIN" -q o/f.pg.sql > /dev/null || bad "the dialect of an override is not used"

# 6. extends: relative to its file, a circle, too deep, outside of --config-root, never the text of the file
mkdir -p x/one/two x/deep
echo 'comma = "leading"' > x/base.toml
echo 'extends = "../base.toml"' > x/one/mid.toml
echo 'extends = "../mid.toml"' > x/one/two/bombus.toml
is "extends of extends" "$(opt comma x/one/two/x.sql)" '"leading"'
is "extends inside --config-root" "$(opt comma --config-root x x/one/two/x.sql)" '"leading"'
refused "x/one/mid.toml:1:11: config: extends: the file is outside of --config-root" --config-root x/one x/one/two/x.sql
if ln -s ../base.toml x/one/link.toml 2>/dev/null && [ -L x/one/link.toml ]; then
	echo 'extends = "link.toml"' > x/one/bombus.toml
	is "extends through a link" "$(opt comma x/one/x.sql)" '"leading"'
	refused "outside of --config-root" --config-root x/one x/one/x.sql
fi
printf '\n extends = "b.toml"\n' > x/a.toml; echo 'extends = "./a.toml"' > x/b.toml
refused "x/b.toml:1:11: config: extends: the files extend each other in a circle" --config x/a.toml q/x.sql
echo 'extends = "self.toml"' > x/self.toml
refused "x/self.toml:1:11: config: extends: the files extend each other in a circle" --config x/self.toml q/x.sql
echo > x/deep/0.toml
for i in 1 2 3 4 5 6 7 8 9; do echo "extends = \"$((i - 1)).toml\"" > x/deep/$i.toml; done
is "eight files deep" "$(opt comma --config x/deep/8.toml q/x.sql)" '"trailing"'
refused "config: extends: more than 8 files deep" --config x/deep/9.toml q/x.sql
for v in "$D/x/base.toml" 'C:/base.toml' '\\\\host\\base.toml' ''; do
	printf 'extends = "%s"\n' "$v" > x/abs.toml
	refused "x/abs.toml:1:11: config: extends: a path relative to this file" --config x/abs.toml q/x.sql
done
echo 'extends = "nope.toml"' > x/abs.toml
refused "x/abs.toml:1:11: config: extends: not a file" --config x/abs.toml q/x.sql
echo 'hunter2 = topsecret' > x/secret; echo 'extends = "secret"' > x/abs.toml
refused "x/secret:1:1: config: unknown key" --config x/abs.toml q/x.sql
grep -q 'hunter2\|topsecret' err && bad "a message repeats the text of a file"

# 7. each mistake: FILE:LINE:COL, exit 2, and -w leaves every file alone, those of other directories too
mkdir -p m; printf '%s\n' "$UGLY" > m/x.sql; printf '%s\n' "$UGLY" > good.sql
wrong() { # what the file holds (for printf), LINE:COL, message
	printf "$1" > m/bombus.toml
	refused "m/bombus.toml:$2: config: $3" -w good.sql m/x.sql
	[ "$(cat m/x.sql good.sql)" = "$(printf '%s\n%s' "$UGLY" "$UGLY")" ] || bad "$3: a file was formatted"
}
wrong 'keyword-cse = "upper"\n' 1:1 "unknown key; did you mean keyword-case?"
wrong '# x\n[indent]\n  size = 2\n' 3:3 "unknown key in this table"
wrong '[indent]\nwidth = 2\nroot = true\n' 3:1 "unknown key in this table; a key of the whole file goes before the first [table]"
wrong '[layout]\n' 1:2 "unknown table"
wrong '\nkeyword-case = "uper"\n' 2:16 "keyword-case: not one of its values: lower, upper, keep"
wrong 'indent.width = 9\n' 1:16 "indent.width: not one of its values: a whole number from 1 to 8"
wrong 'indent.width = true\n' 1:16 "indent.width: not one"
wrong 'lint.case = "off"\n' 1:13 "lint.case: not one of its values: info, warning, error"
wrong 'template = "yes"\n' 1:12 "template: not one of its values: true, false"
wrong 'comma = "leading"\ncomma = "leading"\n' 2:1 "comma is set twice, first on line 1"
wrong 'indent.width = 2\n[indent]\nstyle = "tab"\n' 2:1 "[indent] after a key like indent.x"
wrong '[indent]\n[lint]\n[indent]\n' 3:1 "[indent] is here twice"
wrong 'version = 2\nnew-key = 1\n' 1:11 "this configuration needs a newer bombus"
wrong 'version = "one"\n' 1:11 "version is 1"
wrong 'root = 1\n' 1:8 "root is true or false"
wrong 'comma = leading\n' 1:9 "not a value"
wrong 'comma = "leading\n' 1:9 "the string has no end on its line"
wrong 'comma "leading"\n' 1:7 "= is expected here"
wrong 'comma = "leading" indent.width = 2\n' 1:19 "the end of the line is expected here"
wrong "comma = 'leading'\\\\n" 1:9 "a string is written in double quotes"
wrong 'indent = { width = 2 }\n' 1:1 "unknown key"
wrong 'comma = { a = 2 }\n' 1:9 "an inline table is not supported"
wrong '"comma" = "leading"\n' 1:1 "a key is written without quotes"
wrong 'indent.width = 1.5\n' 1:16 "not a value"
wrong 'indent.width = 04\n' 1:16 "not a value"
wrong '[overrides]\n' 1:1 "write [[overrides]], with two brackets"
wrong '[[overrides]]\ncomma = "leading"\n' 1:1 "[[overrides]] needs files"
wrong '[[overrides]]\nfiles = []\n' 2:9 "files: an array of one or more patterns"
wrong '[[overrides]]\nfiles = "*.sql"\n' 2:9 "files: an array of one or more patterns"
wrong '[[overrides]]\nfiles = ["*.{a,b}"]\n' 2:10 "files: a pattern has only"
wrong '[[overrides]]\nfiles = ["../*"]\n' 2:10 "files: a pattern is for files under"
wrong '[[overrides]]\nfiles = ["no"]\nversion = 1\n' 3:1 "version is a key of the whole file"
wrong '[[overrides]]\nfiles = ["no"]\ncomma = "x"\n' 3:9 "comma: not one of its values"
wrong 'files = ["no"]\n' 1:1 "files belongs in [[overrides]]"
wrong 'comma = "\\x41"\n' 1:10 "an escape that is not one of TOML"
wrong '# \303\251\n# \377\n' 2:3 "the file is not text in UTF-8"
wrong 'comma = "leading"\n\000' 2:1 "a NUL byte"
# tabs, and a tab of another width than the indent
wrong 'tab-width = 8\nindent.style = "tab"\n' 1:1 "tab-width: with indent.style = tab, a tab is indent.width columns"
printf 'tab-width = 8\nindent.width = 8\nindent.style = "tab"\n' > m/bombus.toml
is "tabs as wide as the indent" "$(opt indent.width m/x.sql)" 8
printf 'indent.style = "tab"\n' > m/bombus.toml
refused "bombus: --tab-width: tab-width: with indent.style = tab" --tab-width 8 m/x.sql
is "an editor's tab-width gives way to the file's tabs" "$(opt indent.style --default tab-width=8 m/x.sql)" '"tab"'
# a byte order mark, CRLF, no final line break
printf '\357\273\277comma = "leading"\r\n[indent]\r\nwidth = 2' > m/bombus.toml
is "a file from Windows" "$(opt comma m/x.sql)$(opt indent.width m/x.sql)" '"leading"2'
printf '\357\273\277coma = "leading"' > m/bombus.toml
refused "m/bombus.toml:1:1: config: unknown key" m/x.sql
{ printf '#'; head -c 65536 /dev/zero | tr '\0' x; } > m/bombus.toml
refused "larger than 64 KiB" m/x.sql

# 8. --config-check: every override, exit 0 or 2
printf 'tab-width = 8\n[[overrides]]\nfiles = ["never"]\nindent.style = "tab"\n' > m/bombus.toml
"$BIN" m/x.sql > /dev/null || bad "an override that is not for the file counts"
"$BIN" --config-check m/x.sql > /dev/null 2> err; [ $? -eq 2 ] || bad "--config-check: a bad override is not exit 2"
grep -q '^m/bombus.toml:1:1: config: tab-width' err || bad "--config-check: $(cat err)"
is "--config-check" "$("$BIN" --config-check p/x.sql o/old/x.sql q/x.sql 2>&1; echo $?)" "$(printf 'p/x.sql: ok (p/bombus.toml)\no/old/x.sql: ok (o/bombus.toml)\nq/x.sql: ok (no configuration file)\n0')"
is "--config-check of a directory" "$(cd p && "$BIN" --config-check)" ".: ok (bombus.toml)"

# 9. --print-config: a configuration that gives itself again, as TOML and as JSON
for f in p/x.sql l/x.sql e/x.sql e/sub/x.sql o/old/deep/er/x.sql "--dialect db2 l/x.sql" "-t --set tsql.target-version=2019 p/x.sql"; do
	"$BIN" --print-config $f > one.toml || bad "--print-config $f"
	"$BIN" --print-config --config one.toml > two.toml || bad "--print-config $f is no configuration"
	"$BIN" --print-config --config two.toml > three.toml
	[ "$(sed 's/  # .*//; s/^# the options.*(/(/' one.toml)" = "$(sed 's/  # .*//; s/^# the options.*(/(/' two.toml)" ] || bad "--print-config $f does not give itself again"
done
"$BIN" --print-config --json --dialect pg l/x.sql > c.json
json c.json "d['options']['indent.width'] == {'value': 7, 'source': 'l/bombus.toml:6'} and d['dialect'] == 'pg' and d['template'] is False and [f.rsplit('/', 1)[1] for f in d['files']] == ['bombus.toml', 'base.toml'] and len(d['style']) == 16" "--print-config --json"
refused "--print-config is for one FILE" --print-config p/x.sql q/x.sql

# 10. --explain, --list-options, --list-rules
"$BIN" --explain or | grep -q 'brackets' || bad "--explain of a rule"
"$BIN" --explain keyword-case | grep -q 'values: lower, upper, keep' || bad "--explain of an option"
"$BIN" --explain dialect | grep -q 'default: tsql' || bad "--explain dialect"
refused "did you mean keyword-case?" --explain keyword-cas
"$BIN" --list-options | grep -q '^indent.width  *4 ' || bad "--list-options"
"$BIN" --list-rules | grep -q '^or  *lint  *warning ' || bad "--list-rules"
"$BIN" --list-options --json > c.json
json c.json "len(d) > 30 and all(o['kind'] == 'enum' and o['default'] in o['values'] or o['kind'] == 'int' and o['min'] <= o['default'] <= o['max'] for o in d) and all(o['key'] and o['doc'] and type(o['layout']) is type(o['advanced']) is bool for o in d)" "--list-options --json"
"$BIN" --list-rules --json > c.json
json c.json "[r for r in d if r['name'] == 'or'][0]['severity'] == 'warning' and all(r['doc'] and type(r['lint']) is bool for r in d)" "--list-rules --json"

# 11. severities: in --json and SARIF, an error without --lint, and the exit codes
printf 'select a\nfrom t\nwhere x = 1\n  and y = 2 or z = 3\n' | "$BIN" -q - > s.sql
"$BIN" --check s.sql 2> err; [ $? -eq 0 ] && [ ! -s err ] || bad "a lint finding without --lint"
"$BIN" --check --set lint.or=error s.sql 2> err; [ $? -eq 1 ] && grep -q ': or: ' err || bad "a lint rule set to error: not reported, or not exit 1"
"$BIN" --check -q --set lint.or=error s.sql; [ $? -eq 1 ] || bad "a lint rule set to error with -q: not exit 1"
"$BIN" --set lint.or=error s.sql 2>&1 > /dev/null | grep -q ': or: ' || bad "a lint rule set to error: not reported when formatting"
"$BIN" --check --lint --set lint.or=info s.sql 2> /dev/null; [ $? -eq 0 ] || bad "--lint: exit 1 for a lint finding"
"$BIN" --check --lint-error --set lint.or=off s.sql 2> err; [ $? -eq 0 ] && [ ! -s err ] || bad "a rule that is off is reported"
"$BIN" --check --lint --json --set lint.or=info s.sql 2>&1 | grep -q '"rule":"or","lint":true,"severity":"info","message":' || bad "--json: the severity"
"$BIN" --check --json --set lint.case=error --set keyword-case=upper s.sql 2>&1 | grep -q '"rule":"case","lint":false,"severity":"error"' || bad "--json: the severity of a layout rule"
level() { "$BIN" --check --lint --sarif "$@" s.sql | sed -n 's/^{"ruleId":"[a-z]*","level":"\([a-z]*\)".*/\1/p' | sort -u; }
is "SARIF: lint as before" "$(level)" note
is "SARIF: lint, error" "$(level --set lint.or=error)" error
is "SARIF: lint, warning is the preset's" "$(level --set lint.or=warning)" note
is "SARIF: lint, info" "$(level --set lint.or=info)" note
is "SARIF: layout as before" "$(level --set lint.or=off --set keyword-case=upper)" warning
is "SARIF: layout, error" "$(level --set lint.or=off --set keyword-case=upper --set lint.case=error)" error

# 12. --infer: the examples are in the style found, which is a configuration, and one to tweak
infer() { # name, flags, the style, the text on stdin
	mkdir -p i/$1; cat > i/$1/raw.sql
	n=$1; f=$2; shift 2
	"$BIN" --no-config $f "$@" i/$n/raw.sql > i/$n/x.sql 2> /dev/null || bad "--infer $n: the example is not formatted"
	(	cd i/$n || exit
		"$BIN" --infer $f x.sql > bombus.toml 2> err || echo "exit $?"
		"$BIN" --print-config x.sql > printed.toml || echo "not a configuration"
		"$BIN" --check x.sql || echo "the example is not in its style"
		"$BIN" --config-check x.sql > /dev/null || echo "--config-check"
		"$BIN" raw.sql 2> /dev/null | cmp -s - x.sql || echo "another text is not formatted as the example"
		# every key that is commented out can be used
		sed 's/^#\([a-z]\)/\1/' bombus.toml > all.toml
		"$BIN" --config all.toml --check x.sql || echo "with every key"
		[ "$(grep -c '^[a-z].* = ' all.toml)" -ge 40 ] || echo "not every option is there"
	) > got 2>&1
	[ ! -s got ] || bad "--infer $n: $(cat got)"
}
infer tsql "" --set keyword-case=upper --set indent.width=2 --set comma=leading <<'E'
create procedure dbo.p @a int as
begin
    set nocount on
    select o.id, o.total,
        o.name
    from dbo.orders o
    join dbo.c c on c.id = o.cid
    where o.a = @a and o.b = 2
    update dbo.t set a = 1, b = 2,
        c = 3 where id = @a
end
E
grep -q '^keyword-case = "upper"  # [0-9]* places$' i/tsql/bombus.toml || bad "--infer: keyword-case with its evidence"
grep -q '^indent.width = 2  # [0-9]* places$' i/tsql/bombus.toml || bad "--infer: indent.width"
grep -q '^comma = "leading"' i/tsql/bombus.toml || bad "--infer: comma"
grep -q '^# advanced$' i/tsql/bombus.toml || bad "--infer: no advanced options"
infer db2 "--dialect db2" --set keyword-case=upper --set indent.width=3 <<'E'
create procedure p (in a integer, out n integer)
language sql
begin
    declare v integer default 0;
    if a > 1 then
        set v = 1;
    else
        set v = 2;
    end if;
    while v < 20 do
        set v = v + 1;
    end while;
    select count(*) into n from t where id = a and x = 1;
end
E
grep -q '^dialect = "db2"$' i/db2/bombus.toml || bad "--infer --dialect db2: no dialect"
grep -q '^indent.width = 3 ' i/db2/bombus.toml || bad "--infer --dialect db2: indent.width"
infer pg "--dialect pg" --set indent.style=tab --set joins.on=join-line <<'E'
create function f(a integer, b text)
returns integer
language plpgsql
as $$
declare
    n integer := 0;
begin
    if a > 1 then
        n := n + 1;
    end if;
    select x::int, y
    from t
    join u on u.id = t.id
    where t.a = a and t.b = b;
    return n;
end;
$$;
E
grep -q '^dialect = "pg"$' i/pg/bombus.toml || bad "--infer --dialect pg: no dialect"
grep -q '^indent.style = "tab"' i/pg/bombus.toml || bad "--infer --dialect pg: indent.style"
grep -q '^joins.on = "join-line"' i/pg/bombus.toml || bad "--infer --dialect pg: joins.on"
"$BIN" --infer --json --dialect pg i/pg/x.sql > c.json 2> err || bad "--infer --json: exit $?"
[ ! -s err ] || bad "--infer --json: something on stderr"
json c.json "d['options']['indent.style']['value'] == 'tab' and d['options']['indent.style']['how'] == 'shown' and not d['options']['indent.style']['default'] and d['options']['comma']['default'] and d['findings'] == 0 < d['presetFindings'] and d['skipped'] == 0 < d['tokens'] and d['left'] == []" "--infer --json"
# words against the style, and a place no option explains: on stderr like a finding, unless -q
{ sed 's/^/ /;s/^ //' i/tsql/x.sql; printf 'SELECT a\n FROM t\n'; } > i/left.sql
"$BIN" --infer i/left.sql 2> err > out; [ $? -eq 0 ] || bad "--infer with a place left: not exit 0"
grep -q '^i/left.sql:[0-9]*:[0-9]*: indent: ' err || bad "--infer: the place left is not shown: $(cat err)"
grep -q '^# with it [0-9]* of the [0-9]* lines of the examples still change: 1 place that' out || bad "--infer: no summary"
"$BIN" --infer -q i/left.sql 2>&1 > /dev/null | grep -q . && bad "--infer -q: something on stderr"
"$BIN" --infer --json i/left.sql > c.json
json c.json "len(d['left']) == d['findings'] == 1 and d['left'][0]['file'] == 'i/left.sql' and d['left'][0]['rule'] == 'indent' and d['left'][0]['column'] == 2" "--infer --json: left"
"$BIN" --infer < i/tsql/x.sql 2> /dev/null | grep -q '^keyword-case = "upper"' || bad "--infer of stdin"
"$BIN" --infer i/tsql/x.sql i/left.sql 2> /dev/null | grep -q 'derived from 2 examples' || bad "--infer of two files"
{ echo 'Our style:'; echo '```sql'; cat i/tsql/x.sql; echo '```'; } > i/x.md
"$BIN" --infer i/x.md 2> /dev/null | grep -q '^indent.width = 2 ' || bad "--infer of Markdown"
"$BIN" --infer i/tsql/x.sql nope.sql > out 2> /dev/null; [ $? -eq 2 ] && [ ! -s out ] || bad "--infer with a missing file"
: > empty.sql; refused "the examples hold no SQL" --infer empty.sql
refused "not for a report" --infer -w i/x.md

# names outside ASCII, and outside any one code page of Windows: found, matched, extended, told in UTF-8, written
for n in café Łódź 日本; do
	mkdir -p "u/$n/$n" "u/in/$n"
	for f in "u/$n/$n/$n.sql" "u/in/$n/x.sql"; do printf '%s\n' "$UGLY" > "$f"; done
	echo 'keyword-case = "upper"' > "u/$n/$n.toml"
	printf 'extends = "%s.toml"\n[[overrides]]\nfiles = ["%s/**"]\nindent.width = 2\n[[overrides]]\nfiles = ["%s.sql"]\ncomma = "leading"\n' "$n" "$n" "$n" > "u/$n/bombus.toml"
	is "$n: extends" "$(opt keyword-case "u/$n/$n/$n.sql")" '"upper"'
	is "$n: a pattern for a directory" "$(opt indent.width "u/$n/$n/$n.sql")" 2
	is "$n: a pattern for a name" "$(opt comma "u/$n/$n/$n.sql")" '"leading"'
	is "$n: the source" "$(src keyword-case "u/$n/$n/$n.sql")" "u/$n/$n.toml:1"
	is "$n: --config-root, --stdin-filepath" "$("$BIN" --config-root "u/$n" --stdin-filepath "u/$n/new/x.sql" - < "u/$n/$n/$n.sql" 2>&1)" 'SELECT a, b FROM t'
	is "$n: --config" "$("$BIN" --config "u/$n/$n.toml" "u/in/$n/x.sql" 2>&1 | tr -d '\r')" 'SELECT a, b FROM t'
	"$BIN" --print-config --json "u/$n/$n/$n.sql" > c.json
	json c.json "any(f.endswith('u/$n/$n.toml') for f in d['files'])" "$n: --print-config --json"
	"$BIN" -w "u/$n/$n/$n.sql" 2> err || bad "$n: -w: $(cat err)"
	is "$n: -w" "$(cat "u/$n/$n/$n.sql")" 'SELECT a, b FROM t'
	is "$n: -w leaves no other file" "$(ls "u/$n/$n")" "$n.sql"
	refused "u/$n/no.sql" "u/$n/no.sql"
	echo 'x = 1' > "u/$n/bombus.toml"
	refused "u/$n/bombus.toml:1:1: config: " "u/$n/$n/$n.sql"
done
[ -n "$PY" ] || [ "${REQUIRE_GOLDEN:-0}" != 1 ] || bad "no python for the JSON checks"
[ $fail -eq 0 ] && echo "cli config: all passed$([ -n "$PY" ] || echo " (the JSON checks: SKIPPED, no python)")"
exit $fail
