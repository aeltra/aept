#!/bin/sh
# test_force_depends.sh - what --force-depends forces, and what it does not.
#
# Copyright (C) 2026 Tobias Koch
# SPDX-License-Identifier: MIT
#
# --force-depends installs a package although one of its dependencies
# cannot be met.  It used to take the first solution libsolv offered for
# each problem instead, and for a missing dependency that is "do not
# install the package": aept reported nothing to do and exited 0, and
# the packages it was asked for were not there.  A bootstrap that
# installs the C library before the libraries it requires is the case
# this exists for.
#
# Only the requirement that cannot be met is dropped.  The others still
# pull in their packages, and a conflict is still an error.

set -u

. "${srcdir:-.}/aeptlib.sh"

require_aept
require_tools ar tar sha256sum

work=$(mktemp -d) || fail "mktemp failed"
trap 'rm -rf "$work"' EXIT

root=$work/root
new_root "$root"
cache=$root/var/cache/aept
list=$root/var/lib/aept/lists/testrepo
mkdir -p "$cache"

installed() { aept_run "$root" list --installed 2>/dev/null | grep -q "^$1 "; }
reset() {
    aept_run "$root" remove --non-interactive --force-depends \
        app libc-variant libc-bin libfoo left right >/dev/null 2>&1
}

for p in app libc-variant libc-bin libfoo left right; do
    mkdir -p "$work/$p/usr/share/$p"
    printf '%s\n' "$p" > "$work/$p/usr/share/$p/f"
done

make_pkg_tree "$work/app_missing.aeltra" app 1.0 "Depends: libmissing" "$work/app"
make_pkg_tree "$work/app_both.aeltra"    app 1.0 "Depends: libfoo, libmissing" "$work/app"
make_pkg_tree "$work/app_bound.aeltra"   app 1.0 "Depends: libfoo (>= 2.0)" "$work/app"
make_pkg_tree "$work/app_dep.aeltra"     app 1.0 "Depends: libfoo" "$work/app"
make_pkg_tree "$work/libfoo.aeltra"      libfoo 1.0 "" "$work/libfoo"
make_pkg_tree "$work/libc-variant.aeltra" libc-variant 1.0 "Provides: libc
Depends: libgcc, libcrypt" "$work/libc-variant"
make_pkg_tree "$work/libc-bin.aeltra"    libc-bin 1.0 "Depends: libc" "$work/libc-bin"
make_pkg_tree "$work/left.aeltra"        left 1.0 "Conflicts: right" "$work/left"
make_pkg_tree "$work/right.aeltra"       right 1.0 "" "$work/right"

add_repo "$root" testrepo "$work"
cp "$work"/*.aeltra "$cache/"
packages_stanza libfoo 1.0 "$work/libfoo.aeltra" > "$list"

# ── without the option, a missing dependency is an error ─────────────

reset
out=$(aept_run "$root" install --non-interactive "$work/app_missing.aeltra" 2>&1)
rc=$?
[ "$rc" -ne 0 ] || fail "a missing dependency was accepted without --force-depends:
$out"
installed app && fail "app was installed without its dependency:
$out"
note "a missing dependency is refused without --force-depends"

# ── with it, the package is installed all the same ───────────────────

reset
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/app_missing.aeltra" 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "--force-depends did not install, exit $rc:
$out"
installed app || fail "--force-depends dropped the package instead of the dependency:
$out"
printf '%s\n' "$out" | grep -q "libmissing" \
    || fail "the dependency that was ignored is not reported:
$out"
note "--force-depends installs a package whose dependency is missing"

# ── and the next install, without it, leaves the package alone ───────
#
# The status database still has the dependency.  The solver must not
# take that as a reason to remove the package, or the bootstrap would
# lose its C library with the first package it installs after it.

out=$(aept_run "$root" install --non-interactive "$work/libfoo.aeltra" 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "an install after a forced one failed, exit $rc:
$out"
installed libfoo || fail "libfoo is not installed:
$out"
installed app || fail "the forced package was removed by the next install:
$out"
note "an install after a forced one keeps the forced package"

# ── only the missing requirement is dropped ──────────────────────────

reset
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/app_both.aeltra" 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "--force-depends failed, exit $rc:
$out"
installed app || fail "app is not installed:
$out"
installed libfoo || fail "a dependency that can be met was dropped as well:
$out"
note "a dependency that can be met still pulls in its package"

# ── a version bound that cannot be met is forced too ─────────────────

reset
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/app_bound.aeltra" 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "--force-depends failed on a version bound, exit $rc:
$out"
installed app || fail "app is not installed:
$out"
installed libfoo && fail "a version the bound excludes was installed:
$out"
note "an unmet version bound is ignored, not met with the wrong version"

# ── packages that depend on the forced one come along ────────────────
#
# The bootstrap case: a C library whose own dependencies are built
# later, given together with a package that requires it by a virtual
# name.  Dropping the library drops everything that requires it.

reset
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/libc-variant.aeltra" "$work/libc-bin.aeltra" 2>&1)
rc=$?
[ "$rc" -eq 0 ] || fail "--force-depends failed, exit $rc:
$out"
installed libc-variant || fail "the forced package is not installed:
$out"
installed libc-bin || fail "the package that requires it is not installed:
$out"
printf '%s\n' "$out" | grep "ignoring" | grep -q "libc-bin" \
    && fail "a dependency the forced package meets was ignored as well:
$out"
note "a package that requires the forced one is installed with it"

# ── a dependency whose providers cannot be installed ─────────────────
#
# libfoo is there, but conflicts with right, which is asked for as well.
# The dependency is dropped, the conflict is not: libfoo stays out.

reset
packages_stanza libfoo 1.0 "$work/libfoo.aeltra" "Conflicts: right" > "$list"
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/app_dep.aeltra" "$work/right.aeltra" 2>&1)
rc=$?
packages_stanza libfoo 1.0 "$work/libfoo.aeltra" > "$list"
[ "$rc" -eq 0 ] || fail "--force-depends failed, exit $rc:
$out"
installed app || fail "app is not installed:
$out"
installed right || fail "right is not installed:
$out"
installed libfoo && fail "a provider that conflicts was installed:
$out"
note "a dependency whose providers cannot be installed is ignored"

# ── a conflict is not a dependency ───────────────────────────────────

reset
out=$(aept_run "$root" install --non-interactive --force-depends \
    "$work/left.aeltra" "$work/right.aeltra" 2>&1)
rc=$?
[ "$rc" -ne 0 ] || fail "--force-depends overrode a conflict:
$out"
installed left && installed right && fail "two conflicting packages are installed:
$out"
note "a conflict is still an error with --force-depends"

exit 0
