#!/bin/sh
# test_libc_variant.sh - the two variants of the C library.
#
# Copyright (C) 2026 Tobias Koch
# SPDX-License-Identifier: MIT
#
# A libc comes as the clean package and as a variant for build-box
# targets, which provides the clean name at its own version, conflicts
# with and replaces it, and ships the same files.  From the repositories
# a build-box target (one with /etc/target) takes the variant and any
# other root the clean package, whatever asks for it: a request by
# either name, a dependency.  A package file given on the command line
# goes in as it is, and a root that has the other kind keeps it through
# an upgrade, until the clean name is asked for.  On a target whose
# repositories have no variant of a version, the clean package of that
# version is taken.

set -u

. "${srcdir:-.}/aeptlib.sh"

require_aept
require_tools ar tar sha256sum

work=$(mktemp -d) || fail "mktemp failed"
trap 'rm -rf "$work"' EXIT

root=$work/root
list=$root/var/lib/aept/lists/testrepo

# Which one is installed, by the file both of them ship.
libc() { cat "$root/usr/lib/libc.so" 2>/dev/null || echo none; }
installed() { aept_run "$root" list --installed 2>/dev/null | grep -q "^$1 "; }

bbox_rel() { printf 'Provides: musl-libc (= %s), libc\nConflicts: musl-libc\nReplaces: musl-libc' "$1"; }

for v in 1.0 2.0; do
    mkdir -p "$work/clean-$v/usr/lib" "$work/bbox-$v/usr/lib"
    echo "clean $v" > "$work/clean-$v/usr/lib/libc.so"
    echo "bbox $v" > "$work/bbox-$v/usr/lib/libc.so"
    make_pkg_tree "$work/musl-libc_$v.aeltra" musl-libc "$v" "Provides: libc" "$work/clean-$v"
    make_pkg_tree "$work/musl-libc-bbox_$v.aeltra" musl-libc-bbox "$v" "$(bbox_rel $v)" "$work/bbox-$v"
done
mkdir -p "$work/tool/usr/bin"
echo tool > "$work/tool/usr/bin/tool"
make_pkg_tree "$work/tool_1.0.aeltra" tool 1.0 "Depends: musl-libc" "$work/tool"

# repo <versions...> -- the index: both variants of each version, the
# clean package alone for a version written "clean-<version>", and tool.
repo() {
    : > "$list"
    for v in "$@"; do
        case $v in
            clean-*)
                v=${v#clean-}
                packages_stanza musl-libc "$v" "$work/musl-libc_$v.aeltra" "Provides: libc" >> "$list"
                ;;
            *)
                packages_stanza musl-libc "$v" "$work/musl-libc_$v.aeltra" "Provides: libc" >> "$list"
                packages_stanza musl-libc-bbox "$v" "$work/musl-libc-bbox_$v.aeltra" \
                    "$(bbox_rel $v)" >> "$list"
                ;;
        esac
    done
    packages_stanza tool 1.0 "$work/tool_1.0.aeltra" "Depends: musl-libc" >> "$list"
}

# fresh plain|target -- an empty root, a build-box target or not.
fresh() {
    rm -rf "$root"
    new_root "$root"
    mkdir -p "$root/var/cache/aept"
    add_repo "$root" testrepo "$work"
    cp "$work"/*.aeltra "$root/var/cache/aept/"
    [ "$1" = target ] && touch "$root/etc/target"
    repo 1.0
}

run() {
    out=$(aept_run "$root" "$@" 2>&1)
    rc=$?
}

expect() {
    [ "$(libc)" = "$1" ] || fail "$2: expected '$1', found '$(libc)', exit $rc:
$out"
}

# ── by the clean name, through a dependency ─────────────────────────

for kind in plain target; do
    want="clean 1.0"
    [ $kind = target ] && want="bbox 1.0"

    fresh $kind
    run install --non-interactive musl-libc
    [ "$rc" -eq 0 ] || fail "$kind: install musl-libc failed, exit $rc:
$out"
    expect "$want" "$kind: install musl-libc"

    fresh $kind
    run install --non-interactive tool
    [ "$rc" -eq 0 ] || fail "$kind: install tool failed, exit $rc:
$out"
    expect "$want" "$kind: a dependency on musl-libc"
    note "$kind root: musl-libc and a dependency on it give '$want'"
done

# ── by the name of the variant ───────────────────────────────────────

fresh target
run install --non-interactive musl-libc-bbox
[ "$rc" -eq 0 ] || fail "target: install musl-libc-bbox failed, exit $rc:
$out"
expect "bbox 1.0" "target: install musl-libc-bbox"
installed musl-libc && fail "target: the clean package is installed beside the variant"

fresh plain
run install --non-interactive musl-libc-bbox
[ "$rc" -ne 0 ] || fail "plain: the variant was installed by name outside a target:
$out"
printf '%s\n' "$out" | grep -q "variant of 'musl-libc' for build-box targets" \
    || fail "plain: the refusal does not say why:
$out"
expect none "plain: install musl-libc-bbox"
note "the variant by name: installed on a target, refused in words elsewhere"

# ── a package file goes in as it is ──────────────────────────────────

fresh plain
run install --non-interactive "$work/musl-libc-bbox_1.0.aeltra"
[ "$rc" -eq 0 ] || fail "plain: the file of the variant was refused, exit $rc:
$out"
expect "bbox 1.0" "plain: the file of the variant"

fresh target
run install --non-interactive "$work/musl-libc_1.0.aeltra"
[ "$rc" -eq 0 ] || fail "target: the file of the clean package was refused, exit $rc:
$out"
expect "clean 1.0" "target: the file of the clean package"
note "a package file of the other kind is installed as it is"

# ── the other kind stays through an upgrade, the clean name swaps ────

fresh plain
run install --non-interactive "$work/musl-libc-bbox_1.0.aeltra"
repo 1.0 2.0
run upgrade --non-interactive
[ "$rc" -eq 0 ] || fail "plain: upgrade with the variant installed failed, exit $rc:
$out"
expect "bbox 1.0" "plain: upgrade with the variant installed"
run verify
[ "$rc" -eq 0 ] || fail "plain: verify failed on the variant, exit $rc:
$out"
printf '%s\n' "$out" | grep -q "'musl-libc-bbox' is the libc for build-box targets" \
    || fail "plain: verify does not mention the variant:
$out"
run install --non-interactive musl-libc
[ "$rc" -eq 0 ] || fail "plain: install musl-libc over the variant failed, exit $rc:
$out"
expect "clean 2.0" "plain: install musl-libc over the variant"
installed musl-libc-bbox && fail "plain: the variant is still installed:
$out"
run verify
printf '%s\n' "$out" | grep -q "libc" && fail "plain: verify still mentions the libc:
$out"

fresh target
run install --non-interactive "$work/musl-libc_1.0.aeltra"
repo 1.0 2.0
run upgrade --non-interactive
[ "$rc" -eq 0 ] || fail "target: upgrade with the clean package installed failed, exit $rc:
$out"
expect "clean 1.0" "target: upgrade with the clean package installed"
run verify
printf '%s\n' "$out" | grep -q "'musl-libc' is installed in a build-box target" \
    || fail "target: verify does not mention the clean package:
$out"
run install --non-interactive musl-libc
[ "$rc" -eq 0 ] || fail "target: install musl-libc over the clean package failed, exit $rc:
$out"
expect "bbox 2.0" "target: install musl-libc over the clean package"
installed musl-libc && fail "target: the clean package is still installed:
$out"
note "the other kind stays through an upgrade, 'install musl-libc' replaces it"

# ── the variant is upgraded like any package ─────────────────────────

fresh target
run install --non-interactive tool
repo 1.0 2.0
run upgrade --non-interactive
[ "$rc" -eq 0 ] || fail "target: upgrade of the variant failed, exit $rc:
$out"
expect "bbox 2.0" "target: upgrade of the variant"

fresh plain
run install --non-interactive tool
repo 1.0 2.0
run upgrade --non-interactive
expect "clean 2.0" "plain: upgrade of the clean package"
note "each kind is upgraded to its own next version"

# ── a target without a variant of the version takes the clean one ───

fresh target
repo clean-1.0
run install --non-interactive tool
[ "$rc" -eq 0 ] || fail "target: no libc from repositories without the variant, exit $rc:
$out"
expect "clean 1.0" "target: repositories without the variant"
note "a target whose repositories have no variant takes the clean package"

exit 0
