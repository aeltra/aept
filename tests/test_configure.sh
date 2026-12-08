#!/bin/sh
# test_configure.sh - aept configure: the postinst of an installed
# package run again, without its package file.  It is called as a
# reinstall calls it, "configure <installed version>", it brings a
# package a failed postinst left unpacked to installed, and a failure
# changes no state.  The refusal beside a conflicting package is in
# test_script_order.sh, with the supersede that leaves one.
#
# Copyright (C) 2026 Tobias Koch
# SPDX-License-Identifier: MIT

set -u

. "${srcdir:-.}/aeptlib.sh"

require_aept
require_tools ar tar sha256sum

work=$(mktemp -d) || fail "mktemp failed"
trap 'rm -rf "$work"' EXIT

root=$work/root
new_root "$root"
provision_shell "$root" || skip "no shell to run maintainer scripts"
mkdir -p "$root/var/cache/aept"

log=$root/script.log
info=$root/var/lib/aept/info

state() { sed -n 's/^Status: install ok //p' "$info/$1.control"; }

# scripts <dir> <tag> [postinst-condition] -- the four scripts, each
# logging "<tag> <script> <args>"; with a condition, the postinst
# exits 1 after logging unless the condition holds.
scripts() {
    _dir=$1 _tag=$2 _cond=${3:-}
    mkdir -p "$_dir"
    for _s in preinst postinst prerm postrm; do
        printf '#!/bin/sh\necho "%s %s $*" >> /script.log\n' "$_tag" "$_s" > "$_dir/$_s"
    done
    [ -n "$_cond" ] && printf '%s || exit 1\n' "$_cond" >> "$_dir/postinst"
    return 0
}

mkdir -p "$work/svc/usr/bin" "$work/flaky/usr/bin"
printf 'svc\n' > "$work/svc/usr/bin/svc"
printf 'flaky\n' > "$work/flaky/usr/bin/flaky"
scripts "$work/s-svc" svc
scripts "$work/s-flaky" flaky '[ -e /ok ]'
make_pkg_scripts "$work/svc_1.0-2.aeltra" svc 1.0-2 "" "$work/svc" "$work/s-svc"
make_pkg_scripts "$work/flaky_2.1.aeltra" flaky 2.1 "" "$work/flaky" "$work/s-flaky"

# ── an installed package: postinst configure <version>, nothing else ─
#
# The package file is gone before the call: needing it is what the
# command exists to avoid.

aept_run "$root" install --non-interactive "$work/svc_1.0-2.aeltra" >/dev/null 2>&1 \
    || fail "installing svc failed"
rm -f "$work/svc_1.0-2.aeltra"

: > "$log"
out=$(aept_run "$root" configure svc 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "configuring svc exited $rc:
$out"
[ "$(cat "$log")" = "svc postinst configure 1.0-2" ] || fail "wrong scripts for configure:
$(cat "$log")"
[ "$(state svc)" = installed ] || fail "svc is not installed after configure: $(state svc)"
note "configure runs only the postinst, as configure <installed version>"

# ── a name that is not installed is an error ─────────────────────────

: > "$log"
out=$(aept_run "$root" configure nosuch 2>&1)
rc=$?
[ "$rc" -eq 1 ] || fail "configuring a package that is not installed exited $rc:
$out"
printf '%s\n' "$out" | grep -q "'nosuch' is not installed" \
    || fail "the error does not name the package:
$out"
[ -s "$log" ] && fail "a script ran for a package that is not installed:
$(cat "$log")"
note "a package that is not installed is refused by name"

# ── the first failure stops the call, unless --keep-going ────────────

: > "$log"
out=$(aept_run "$root" configure nosuch svc 2>&1)
rc=$?
[ "$rc" -eq 1 ] || fail "configure past a missing package exited $rc:
$out"
[ -s "$log" ] && fail "configure went on past the first failure:
$(cat "$log")"

: > "$log"
out=$(aept_run "$root" configure --keep-going nosuch svc 2>&1)
rc=$?
[ "$rc" -eq 1 ] || fail "configure --keep-going with a missing package exited $rc:
$out"
[ "$(cat "$log")" = "svc postinst configure 1.0-2" ] \
    || fail "configure --keep-going did not go on to svc:
$(cat "$log")"
note "the first failure ends the call, --keep-going carries on and still fails"

# ── unpacked by a failed postinst, installed once it succeeds ────────

: > "$log"
aept_run "$root" install --non-interactive "$work/flaky_2.1.aeltra" >/dev/null 2>&1 \
    && fail "installing flaky succeeded though its postinst fails"
[ "$(state flaky)" = unpacked ] || fail "flaky is not unpacked: $(state flaky)"

: > "$log"
out=$(aept_run "$root" configure flaky 2>&1)
rc=$?
[ "$rc" -eq 1 ] || fail "configuring flaky with its postinst still failing exited $rc:
$out"
[ "$(state flaky)" = unpacked ] || fail "a failed configure changed the state: $(state flaky)"

: > "$root/ok"
: > "$log"
out=$(aept_run "$root" configure flaky 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "configuring flaky exited $rc:
$out"
[ "$(cat "$log")" = "flaky postinst configure 2.1" ] || fail "wrong scripts for flaky:
$(cat "$log")"
[ "$(state flaky)" = installed ] || fail "flaky is not installed after configure: $(state flaky)"
note "an unpacked package is recorded installed once its postinst succeeds"

# ── a failed postinst leaves an installed package installed ──────────

rm -f "$root/ok"
out=$(aept_run "$root" configure flaky 2>&1)
rc=$?
[ "$rc" -eq 1 ] || fail "configure with a failing postinst exited $rc:
$out"
[ "$(state flaky)" = installed ] || fail "a failed configure changed the state: $(state flaky)"
note "a failure leaves the state as it was"

# ── a trigger still owed: triggers-pending, not installed ────────────
#
# The trigger machinery leaves the Status line of an unpacked package
# alone when it records a trigger it owes, so the record is all there
# is to go by.  It is written here by hand, in the form trigger.c
# writes it: one directory per line.

sed 's/^Status: install ok installed$/Status: install ok unpacked/' "$info/flaky.control" \
    > "$info/flaky.control.new" && mv "$info/flaky.control.new" "$info/flaky.control"
printf 'usr/share/data\n' > "$info/flaky.triggers-pending"
: > "$root/ok"
out=$(aept_run "$root" configure flaky 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "configuring flaky with a trigger owed exited $rc:
$out"
[ "$(state flaky)" = triggers-pending ] \
    || fail "flaky with a trigger owed is not triggers-pending: $(state flaky)"
[ -e "$info/flaky.triggers-pending" ] || fail "configure removed the trigger record"
note "an unpacked package that owes a trigger becomes triggers-pending"

exit 0
