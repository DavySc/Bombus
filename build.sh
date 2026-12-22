#!/bin/sh
# Builds the library's tools into build/ and runs the tests. CC defaults to
# `zig cc` (Windows has no libc headers for plain clang here); on Linux,
# CC=gcc or CC=clang work too. SAN=1 adds AddressSanitizer and
# UndefinedBehaviorSanitizer (Linux). JOBS (4): how many steps run at once.
set -e
cd "$(dirname "$0")"
CC=${CC:-zig cc}
JOBS=${JOBS:-4}
FLAGS="-std=c17 -Wall -Wextra -Werror -O2 -g -fvisibility=hidden -Iinclude -Isrc"
[ "${SAN:-0}" = 1 ] && FLAGS="$FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer"
# the fuzzer: undefined behaviour traps (no sanitizer runtime needed, so it builds with zig cc on Windows)
FUZZ_FLAGS=${FUZZ_FLAGS:--fsanitize=undefined -fsanitize-trap=undefined}
mkdir -p build
SRC="src/bm.c src/style.c src/lex.c src/words.c src/parse.c src/builtins.c src/facts.c src/rel.c src/brk.c src/tok.c src/check.c src/print.c src/infer.c"

# ---- steps that do not depend on each other, JOBS at a time ----
# run_jobs reads lines "NAME COMMAND.." and runs the commands (functions of this script too). A command that fails
# fails the build, after the others are done, with all of its output; of the others the last line is shown.
run_jobs() {
	rm -rf build/jobs
	mkdir -p build/jobs
	cat > build/jobs/list
	pids=
	i=0
	while [ $i -lt "$JOBS" ]; do
		lane & pids="$pids $!"
		i=$((i + 1))
	done
	failed=
	for p in $pids; do wait "$p" || failed="$failed lane"; done
	while read -r name cmd || [ -n "$name" ]; do
		if [ "$(cat "build/jobs/$name.status" 2>/dev/null)" = 0 ]; then tail -n 1 "build/jobs/$name.out"
		else failed="$failed $name"; echo "---- $name: FAILED: $cmd"; cat "build/jobs/$name.out" 2>/dev/null || :; echo "----"; fi
	done < build/jobs/list
	[ -z "$failed" ] || { echo "FAILED:$failed"; exit 1; }
}
# one of the JOBS: takes the next command nobody has (mkdir makes a directory once, whoever asks first)
lane() {
	while read -r name cmd || [ -n "$name" ]; do
		mkdir "build/jobs/$name.taken" 2>/dev/null || continue
		if eval "$cmd" > "build/jobs/$name.out" 2>&1 < /dev/null; then echo 0; else echo 1; fi > "build/jobs/$name.status"
	done < build/jobs/list
}
# gate WHAT PATTERN COMMAND..: the command (a path list on its standard input) succeeds, and its last line has the
# pattern: "failed 0" is also what no file at all gives, so the pattern says the files were there
gate() {
	what=$1 pattern=$2
	shift 2
	out=$("$@" 2>&1) || { echo "$out"; echo "$what: exit status not 0"; return 1; }
	last=$(echo "$out" | grep -E '^(files|iterations|infer:|scale:)' | tail -n 1)
	# shellcheck disable=SC2254
	case "$last" in
		$pattern) echo "$what: $last" ;;
		*) echo "$out"; echo "$what: unexpected: $last"; return 1 ;;
	esac
}

# ---- compiling ----
compile() { $CC $FLAGS $3 -c -o "$2" "$1"; }
link() { exe=$1; shift; $CC $FLAGS -o "build/$exe.exe" "$@"; }
rm -rf build/obj
mkdir -p build/obj
OBJ= FUZZ_OBJ=
for f in $SRC; do
	o=build/obj/$(basename "$f" .c)
	OBJ="$OBJ $o.o" FUZZ_OBJ="$FUZZ_OBJ $o.fuzz.o"
done
for f in $SRC; do
	b=$(basename "$f" .c)
	echo "cc_$b compile $f build/obj/$b.o"
	echo "cc_fuzz_$b compile $f build/obj/$b.fuzz.o '$FUZZ_FLAGS'"
done | run_jobs
{
	for t in bmparse perturb bench chunkdiff infercheck matrix gendoc; do echo "link_$t link $t tools/$t.c $OBJ"; done
	echo "link_bombus link bombus tools/bombus.c tools/config.c $OBJ"
	for t in test style; do echo "link_$t link $t tests/$t.c $OBJ"; done
	echo "link_fuzz link fuzz $FUZZ_FLAGS tools/fuzz.c $FUZZ_OBJ"
} | run_jobs
echo built build/bombus.exe build/bmparse.exe build/test.exe build/style.exe build/perturb.exe build/fuzz.exe

# ---- the unit tests, the style tests, the documents made from rules.def ----
build/matrix.exe --check tests/matrix.txt
run_jobs <<'END'
test build/test.exe
style build/style.exe tests/matrix.txt tests/samples/*.sql
gendoc build/gendoc.exe --check
END

if [ -d spec/golden ]; then
# the golden files parse; the only failure is the doc's own syntax error (update, line 21)
golden=$(ls spec/golden/*/*.sql | build/bmparse.exe -t --errors 2>&1 >/dev/null | tail -1)
case "$golden" in
	*"failed 2 ("*) echo "golden files: $golden" ;;
	*) echo "golden files: unexpected: $golden"; exit 1 ;;
esac
# the checker against the golden files: .out clean, every changed hunk of .in reported
PY=
for c in python3 python; do if "$c" -c 1 >/dev/null 2>&1; then PY=$c; break; fi; done
if [ -n "$PY" ]; then "$PY" -I tests/golden.py build/bmparse.exe spec/golden; else echo "golden check: SKIPPED (no python)"; [ "${REQUIRE_GOLDEN:-0}" = 1 ] && exit 1; fi
# the normal-form test on the golden files: fmt(p(O)) = O for perturbations p
perturb=$(ls spec/golden/*/*.sql | build/perturb.exe -t -n 50 -s 1 2>&1 | grep '^files')
case "$perturb" in
	*"failed 0") echo "golden perturbation: $perturb" ;;
	*) echo "golden perturbation: $perturb"; exit 1 ;;
esac
# per-statement fallback: a forced failure keeps one statement, the rest is formatted
keep=$(ls spec/golden/*/*.sql | build/perturb.exe -t -k -n 10 -s 1 2>&1 | grep '^files')
case "$keep" in
	*"more 0, the whole text 0;"*"bad 0") echo "golden fallback: $keep" ;;
	*) echo "golden fallback: $keep"; exit 1 ;;
esac
# a short fuzz run on the golden files: no crash, the result formats to itself
fuzz=$(ls spec/golden/*/*.sql | build/fuzz.exe -t -n 3000 -s 1 -o build 2>&1 | grep '^iterations')
case "$fuzz" in
	*"problems 0 ("*) echo "golden fuzz: $fuzz" ;;
	*) echo "golden fuzz: $fuzz"; exit 1 ;;
esac
else
	echo "golden checks: SKIPPED (no spec/golden): the golden, perturbation, fallback and fuzz gates did not run on it (tests/samples has its own below)"
	[ "${REQUIRE_GOLDEN:-0}" = 1 ] && { echo "REQUIRE_GOLDEN=1: the corpus is missing"; exit 1; }
fi

# ---- the speed gate ----
# no synthetic shape may grow worse than linear, in time, memory or output (no list of exceptions), in the Bombus style
# and in two far from it. The three run at once and nothing beside them; they still share a cache, which a ratio of
# times can show, so one that fails runs again by itself, and that decides: a quadratic fails there too.
FAR1=indent.style=tab,indent.width=8,keyword-case=upper,function-case=upper,type-case=upper,comma=leading,lists.select=vertical,lists.group-by=vertical,lists.order-by=vertical,lists.declare=vertical,lists.set=vertical,lists.exec=vertical,joins.on=join-line,case.then=own-line,align.conditions=indent,align.join-conditions=indent,end-of-line=crlf,final-newline=always
FAR2=indent.width=2,keyword-case=keep,function-case=upper,type-case=keep,comma=leading,align.leading-comma=item,lists.select=vertical,case.then=when-line,align.conditions=under,align.join-conditions=under,align.join-on=12,align.nested-join=0,blank-lines.max=3,blank-lines.in-blocks=keep
speed() {   # NAME STYLE
	gate "speed, $1" '*, 0 failing*' build/bench.exe --set "$2" --scale && return 0
	: > "build/jobs/$1.again"
	echo "speed, $1: again, by itself"
}
run_jobs <<END
speed_bombus speed bombus preset=bombus
speed_far1 speed far1 $FAR1
speed_far2 speed far2 $FAR2
END
for a in "bombus preset=bombus" "far1 $FAR1" "far2 $FAR2"; do
	[ -f "build/jobs/${a%% *}.again" ] || continue
	gate "speed, ${a%% *}" '*, 0 failing*' build/bench.exe --set "${a#* }" --scale || exit 1
done

# ---- the gates on tests/samples, in many styles ----
# the samples of a dialect, and the templates when $2 is -t
samples() { ls tests/samples/"$1"_*.sql; if [ "$2" = -t ]; then ls tests/samples/tpl_*.sql; fi; }
# a row of tests/matrix.txt: NUMBER DIALECT -t|- STYLE
# fmt(p(O)) = O for perturbations p; a forced failure keeps one statement; a fuzz run: no crash, the result formats to
# itself, the checker agrees, nothing kept that the Bombus style lays out; batch by batch is the same as in one piece
# (T-SQL files that are no templates only: nothing else is cut apart, so every row takes those)
row() {
	n=$1 where="$2 $3" style=$4
	list=build/jobs/row$1.lst dir=build/jobs/row$1.d
	mkdir -p "$dir"
	samples "$2" "$3" > "$list" && [ -s "$list" ] || return 1
	set -- "$2" "$3"
	case "$1" in tsql) d= ;; *) d=--$1 ;; esac
	case "$2" in -t) t=-t ;; *) t= ;; esac
	files="files $(wc -l < "$list" | tr -d ' ')"
	gate "row $n, perturb" "$files (kept as written 0)*failed 0" build/perturb.exe $t $d --set "$style" -n 40 -s 2 < "$list" || return 1
	gate "row $n, fallback" "$files,*more 0, the whole text 0;*bad 0" build/perturb.exe -k $t $d --set "$style" -n 20 -s 2 < "$list" || return 1
	gate "row $n, fuzz" "*problems 0 (*" build/fuzz.exe $t $d --set "$style" -n 3000 -s 2 -o "$dir" < "$list" || return 1
	samples tsql - > "$list"
	gate "row $n, batches" "files *, pieces [1-9]*, failed 0" build/chunkdiff.exe --set "$style" < "$list" || return 1
	echo "row $n, $where: perturb, fallback, fuzz and batches pass"
}
# random styles, one for each file or iteration
styles_perturb() {   # DIALECT [--db2|--pg]
	list=build/jobs/styles_$1.lst
	: > "$list"
	for k in 1 2 3 4 5 6 7 8; do samples "$1" -t >> "$list"; done
	gate "random styles, perturb, $1" "files [1-9]* (kept as written 0)*failed 0" build/perturb.exe -t $2 --styles -n 40 -s 1 < "$list" || return 1
	gate "random styles, fallback, $1" "files [1-9]*more 0, the whole text 0;*bad 0" build/perturb.exe -t -k $2 --styles -n 10 -s 1 < "$list"
}
styles_fuzz() {
	list=build/jobs/fuzz_$1.lst
	mkdir -p build/jobs/fuzz_$1.d
	samples "$1" -t > "$list"
	gate "random styles, fuzz, $1" "*problems 0 (*" build/fuzz.exe -t $2 --styles -n 12000 -s 3 -o "build/jobs/fuzz_$1.d" < "$list"
}
# a style derived from texts written in it is that style
derive() {
	list=build/jobs/infer_$1.lst
	samples "$1" - > "$list"
	gate "styles from examples, $1" "infer: *wrong 0;*" build/infercheck.exe $2 -n 40 -s 1 < "$list"
}
# a text in GO batches is formatted a group of batches at a time: the same text and findings as in one piece (the
# golden files too, when there are any; the synthetic shapes always)
batches() {
	mkdir -p build/shapes
	for s in $(build/bench.exe --shapes | tr -d '\r'); do build/bench.exe --synth "$s" 60 > "build/shapes/$s.sql" || return 1; done
	{ ls build/shapes/*.sql; if [ -d spec/golden ]; then ls spec/golden/*/*.sql; fi; } > build/jobs/batches.lst
	gate batches "files *, pieces [1-9]*, failed 0" build/chunkdiff.exe < build/jobs/batches.lst
}
{
	n=0
	while read -r dialect template style || [ -n "$dialect" ]; do
		case "$dialect" in ''|'#'*) continue ;; esac
		n=$((n + 1))
		echo "row$n row $n $dialect $template $style"
	done < tests/matrix.txt
	for a in tsql 'db2 --db2' 'pg --pg'; do
		d=${a%% *}
		echo "styles_perturb_$d styles_perturb $a"
		echo "styles_fuzz_$d styles_fuzz $a"
		echo "derive_$d derive $a"
	done
	echo "batches batches"
} | run_jobs

# the parser recurses at most MAXDEPTH deep: a 512 KB stack is enough (not under sanitizers: their frames are bigger)
if [ "${SAN:-0}" != 1 ]; then
	case $(uname -s) in MINGW*|MSYS*|CYGWIN*) PT= ;; *) PT=-pthread ;; esac
	$CC $FLAGS $PT -o build/stack.exe tests/stack.c $OBJ
	stack=$(build/stack.exe) || { echo "$stack"; echo "stack test: FAILED"; exit 1; }; echo "$stack"
fi
ver=$(grep '^#define BM_VERSION' tools/bombus.c | cut -d'"' -f2); pkg=$(grep '"version"' editors/vscode/package.json | head -1 | cut -d'"' -f4); [ -n "$ver" ] && [ "$ver" = "$pkg" ] || { echo "version: tools/bombus.c says '$ver', editors/vscode/package.json says '$pkg'"; exit 1; }
cli=$(sh tests/cli_write.sh "$PWD/build/bombus.exe") || { echo "$cli"; echo "cli -w test: FAILED"; exit 1; }; echo "$cli"
cli=$(sh tests/cli_config.sh "$PWD/build/bombus.exe") || { echo "$cli"; echo "cli configuration test: FAILED"; exit 1; }; echo "$cli"
# the VS Code extension against a stub of the vscode API, running build/bombus.exe
if command -v node >/dev/null 2>&1; then ext=$(node editors/vscode/test.js "$PWD/build/bombus.exe") || { echo "$ext"; echo "extension test: FAILED"; exit 1; }; echo "$ext" | tail -1; else echo "extension test: skipped (no node)"; fi
# the WebAssembly build (zig cc: it carries the WASI libc) against the command, for editors in a browser
if command -v zig >/dev/null 2>&1; then
	zig cc -target wasm32-wasi -mexec-model=reactor -std=c17 -Wall -Wextra -Werror -O2 -s -Iinclude -Isrc -o build/bombus.wasm tools/wasm.c $SRC
	if command -v node >/dev/null 2>&1; then web=$(node editors/web/test.mjs build/bombus.wasm build/bombus.exe) || { echo "$web"; echo "web test: FAILED"; exit 1; }; echo "$web" | tail -1
		node editors/web/playground.mjs build/bombus.wasm build/playground.html >/dev/null
		page=$(node editors/web/playground.test.cjs build/playground.html) || { echo "$page"; echo "page test: FAILED"; exit 1; }; echo "$page" | tail -1
		page=$(node editors/web/playground.walk.cjs build/playground.html 1 4 25) || { echo "$page"; echo "page walk: FAILED"; exit 1; }; echo "$page" | tail -1
	else echo "web test: skipped (no node)"; fi
else echo "web build: skipped (no zig)"; fi
