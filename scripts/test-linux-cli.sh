#!/bin/sh
# Fixture-free checks. The generated Amiga program only returns 7 to its caller.
set -eu
cli=$(realpath "$1")
work=$(dirname "$cli")/smoke-$$
umask 077
mkdir "$work"
trap 'rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
cd "$work"
mkdir 'guest files'
"$cli" --version | grep -F 'AmiLibGate v'
rc=0
"$cli" >usage 2>&1 || rc=$?
test "$rc" = 2
grep -F 'usage: ami-lib-gate' usage >/dev/null
# HEADER, one CODE segment: MOVEQ #7,D0; RTS; END.
printf '\000\000\003\363\000\000\000\000\000\000\000\001\000\000\000\000\000\000\000\000\000\000\000\001\000\000\003\351\000\000\000\001\160\007\116\165\000\000\003\362' >'guest files/return seven'
"$cli" --amiga 'guest files' exe 'return seven' >result
grep -F 'exit_code=7' result >/dev/null
rc=0
"$cli" --amiga 'guest files' exe missing >result 2>&1 || rc=$?
test "$rc" = 1
printf '%s\n' 'Native Linux CLI smoke checks passed.'
