#!/bin/sh
# Builds the library's tools into build/ and runs the tests. CC defaults to
# `zig cc` (Windows has no libc headers for plain clang here); on Linux,
# CC=gcc or CC=clang work too. SAN=1 adds AddressSanitizer and
# UndefinedBehaviorSanitizer (Linux).
set -e
cd "$(dirname "$0")"
CC=${CC:-zig cc}
FLAGS="-std=c17 -Wall -Wextra -Werror -O2 -g -fvisibility=hidden -Iinclude -Isrc"
[ "${SAN:-0}" = 1 ] && FLAGS="$FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer"
mkdir -p build
SRC="src/bm.c src/style.c src/lex.c src/words.c src/parse.c src/builtins.c src/facts.c src/rel.c src/brk.c src/tok.c src/check.c src/print.c"
$CC $FLAGS -o build/bmparse.exe tools/bmparse.c $SRC
$CC $FLAGS -o build/test.exe tests/test.c $SRC
$CC $FLAGS -o build/perturb.exe tools/perturb.c $SRC
$CC $FLAGS -o build/bombus.exe tools/bombus.c $SRC
$CC $FLAGS -o build/bench.exe tools/bench.c $SRC
$CC $FLAGS -o build/chunkdiff.exe tools/chunkdiff.c $SRC
# the fuzzer: undefined behaviour traps (no sanitizer runtime needed, so it builds with zig cc on Windows)
FUZZ_FLAGS=${FUZZ_FLAGS:--fsanitize=undefined -fsanitize-trap=undefined}
$CC $FLAGS $FUZZ_FLAGS -o build/fuzz.exe tools/fuzz.c $SRC
echo built build/bombus.exe build/bmparse.exe build/test.exe build/perturb.exe build/fuzz.exe
build/test.exe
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
	echo "golden checks: SKIPPED (no spec/golden): the golden, perturbation, fallback and fuzz gates did not run"
	[ "${REQUIRE_GOLDEN:-0}" = 1 ] && { echo "REQUIRE_GOLDEN=1: the corpus is missing"; exit 1; }
fi
# the speed gate: no synthetic shape may grow worse than linear, in time, memory or output (no list of exceptions)
scale=$(build/bench.exe --scale | tail -1)
case "$scale" in
	*", 0 failing"*) echo "scale: $scale" ;;
	*) build/bench.exe --scale; exit 1 ;;
esac
# a text in GO batches is formatted a group of batches at a time: the same text and findings as in one piece
# (the golden files too, when there are any; the synthetic shapes always)
mkdir -p build/shapes
for s in $(build/bench.exe --shapes | tr -d '\r'); do build/bench.exe --synth "$s" 60 > "build/shapes/$s.sql"; done
chunks=$( { ls build/shapes/*.sql; [ -d spec/golden ] && ls spec/golden/*/*.sql; } | build/chunkdiff.exe | tail -1)
case "$chunks" in
	*"failed 0") echo "batches: $chunks" ;;
	*) echo "batches: $chunks"; { ls build/shapes/*.sql; [ -d spec/golden ] && ls spec/golden/*/*.sql; } | build/chunkdiff.exe | head; exit 1 ;;
esac
# the VS Code extension against a stub of the vscode API, running build/bombus.exe
# the parser recurses at most MAXDEPTH deep: a 512 KB stack is enough (not under sanitizers: their frames are bigger)
if [ "${SAN:-0}" != 1 ]; then
	case $(uname -s) in MINGW*|MSYS*|CYGWIN*) PT= ;; *) PT=-pthread ;; esac
	$CC $FLAGS $PT -o build/stack.exe tests/stack.c $SRC
	stack=$(build/stack.exe) || { echo "$stack"; echo "stack test: FAILED"; exit 1; }; echo "$stack"
fi
ver=$(grep '^#define BM_VERSION' tools/bombus.c | cut -d'"' -f2); pkg=$(grep '"version"' editors/vscode/package.json | head -1 | cut -d'"' -f4); [ -n "$ver" ] && [ "$ver" = "$pkg" ] || { echo "version: tools/bombus.c says '$ver', editors/vscode/package.json says '$pkg'"; exit 1; }
cli=$(sh tests/cli_write.sh "$PWD/build/bombus.exe") || { echo "$cli"; echo "cli -w test: FAILED"; exit 1; }; echo "$cli"
if command -v node >/dev/null 2>&1; then ext=$(node editors/vscode/test.js "$PWD/build/bombus.exe") || { echo "$ext"; echo "extension test: FAILED"; exit 1; }; echo "$ext" | tail -1; else echo "extension test: skipped (no node)"; fi
# the WebAssembly build (zig cc: it carries the WASI libc) against the command, for editors in a browser
if command -v zig >/dev/null 2>&1; then
	zig cc -target wasm32-wasi -mexec-model=reactor -std=c17 -Wall -Wextra -Werror -O2 -s -Iinclude -Isrc -o build/bombus.wasm tools/wasm.c $SRC
	if command -v node >/dev/null 2>&1; then web=$(node editors/web/test.mjs build/bombus.wasm build/bombus.exe) || { echo "$web"; echo "web test: FAILED"; exit 1; }; echo "$web" | tail -1; else echo "web test: skipped (no node)"; fi
else echo "web build: skipped (no zig)"; fi
