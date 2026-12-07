#!/bin/sh
# bombus -w: the file is replaced whole or not at all. usage: sh tests/cli_write.sh path/to/bombus
BIN=$1
D=$(mktemp -d) || exit 2
trap 'rm -rf "$D"' EXIT
fail=0
bad() { echo "cli_write: $1"; fail=1; }
UGLY='select a,b
from t
where x=1
'
NICE=$(printf '%s' "$UGLY" | "$BIN" - 2>/dev/null)

# 1. a file is formatted in place, and leaves no temporary file
printf '%s' "$UGLY" > "$D/a.sql"
"$BIN" -w "$D/a.sql" 2>/dev/null
[ "$(cat "$D/a.sql")" = "$NICE" ] || bad "a.sql was not formatted"
[ "$(ls -A "$D" | wc -l)" -eq 1 ] || bad "a temporary file was left: $(ls -A "$D")"

# 2. an unchanged file is not rewritten (its timestamp stays)
touch -d '2001-01-01 00:00:00' "$D/a.sql" 2>/dev/null && {
	"$BIN" -w "$D/a.sql" 2>/dev/null
	[ "$(date -r "$D/a.sql" +%Y)" = 2001 ] || bad "an unchanged file was rewritten"
}

# 3. a user file named like the old temporary file is never overwritten
printf '%s' "$UGLY" > "$D/b.sql"
printf 'precious' > "$D/b.sql.bombus-tmp"
"$BIN" -w "$D/b.sql" 2>/dev/null
[ "$(cat "$D/b.sql.bombus-tmp")" = precious ] || bad "a file next to the target was overwritten"

# 4. line endings stay
printf 'select a,b\r\nfrom t\r\n' > "$D/c.sql"
"$BIN" -w "$D/c.sql" 2>/dev/null
[ "$(tr -cd '\r' < "$D/c.sql" | wc -c)" -eq 2 ] || bad "CRLF was lost"

# 5. a missing file and a directory are errors (exit 2) and change nothing
"$BIN" -w "$D/nope.sql" 2>/dev/null; [ $? -eq 2 ] || bad "a missing file is not exit 2"
mkdir "$D/dir"; "$BIN" -w "$D/dir" 2>/dev/null; [ $? -eq 2 ] || bad "a directory is not exit 2"

# 6. an error in one file does not stop the others
printf '%s' "$UGLY" > "$D/d.sql"
"$BIN" -w "$D/nope.sql" "$D/d.sql" 2>/dev/null; [ $? -eq 2 ] || bad "exit code of a failing -w"
[ "$(cat "$D/d.sql")" = "$NICE" ] || bad "the file after a failing one was not formatted"

# 7. permissions and a symbolic link (POSIX; skipped where chmod/ln -s do not work)
case $(uname -s) in
MINGW*|MSYS*|CYGWIN*) ;;
*)
	printf '%s' "$UGLY" > "$D/e.sql"; chmod 640 "$D/e.sql"
	"$BIN" -w "$D/e.sql" 2>/dev/null
	[ "$(stat -c %a "$D/e.sql" 2>/dev/null || stat -f %Lp "$D/e.sql")" = 640 ] || bad "the permissions changed"
	printf '%s' "$UGLY" > "$D/real.sql"; ln -s real.sql "$D/link.sql"
	"$BIN" -w "$D/link.sql" 2>/dev/null
	[ -L "$D/link.sql" ] || bad "the symbolic link was replaced by a file"
	[ "$(cat "$D/real.sql")" = "$NICE" ] || bad "the link's target was not formatted"
	# a directory that cannot be written: the original stays whole (not as root)
	if [ "$(id -u)" != 0 ]; then
		mkdir "$D/ro"; printf '%s' "$UGLY" > "$D/ro/f.sql"; chmod 555 "$D/ro"
		"$BIN" -w "$D/ro/f.sql" 2>/dev/null; [ $? -eq 2 ] || bad "an unwritable directory is not exit 2"
		[ "$(cat "$D/ro/f.sql")" = "$UGLY" ] || bad "the original changed although it could not be replaced"
		chmod 755 "$D/ro"
	fi
	;;
esac
# 8. --version, --json, --lint-error, --lines, a short message for a bad option
"$BIN" --version | grep -q '^[a-z]* [0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*$' || bad "--version"
printf 'select a,b\nfrom t\nwhere x=1 or y=2\n' > "$D/j.sql"
"$BIN" --check --lint --json "$D/j.sql" 2> "$D/j.json" >/dev/null
[ "$(grep -c '^{"file":.*"line":[0-9]*,"column":[0-9]*,"offset":[0-9]*,"rule":"[a-z]*","lint":\(true\|false\),"message":".*}$' "$D/j.json")" -eq "$(wc -l < "$D/j.json")" ] && [ -s "$D/j.json" ] || bad "--json lines"
printf 'select Id\nfrom t\n' > "$D/l.sql"
"$BIN" --check --lint -q "$D/l.sql"; [ $? -eq 0 ] || bad "--check --lint with only lint findings is not exit 0"
"$BIN" --check --lint-error -q "$D/l.sql"; [ $? -eq 1 ] || bad "--lint-error is not exit 1"
printf 'select a,b from t\nselect   c,d   from u\nselect   e,f   from v\n' > "$D/m.sql"
[ "$("$BIN" --lines 2:2 "$D/m.sql" | sed -n 2p)" = "select c, d from u" ] || bad "--lines formats its line"
[ "$("$BIN" --lines 2:2 "$D/m.sql" | sed -n 3p)" = "select   e,f   from v" ] || bad "--lines leaves the other lines"
"$BIN" --lines 0:1 "$D/m.sql" 2>/dev/null; [ $? -eq 2 ] || bad "--lines 0:1 is not exit 2"
[ "$("$BIN" --bogus 2>&1 | wc -l)" -le 1 ] || bad "a bad option prints the whole usage"
printf 'select a,b from t\nselect from from from )\nselect e from v\n' > "$D/n.sql"
"$BIN" --lines 3:3 "$D/n.sql" >/dev/null 2>&1; [ $? -eq 0 ] || bad "--lines: a broken statement outside the range counts"
"$BIN" --lines 2:2 "$D/n.sql" >/dev/null 2>&1; [ $? -eq 1 ] || bad "--lines: a broken statement inside the range does not count"
[ $fail -eq 0 ] && echo "cli: all passed"
exit $fail
