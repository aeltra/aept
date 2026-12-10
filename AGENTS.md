# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

```bash
autoreconf -i        # after any configure.ac / Makefile.am change
./configure          # generate Makefiles (run once, or after the above)
make                 # build src/aept and libaept
make check           # run the test suite
make check VERBOSE=1 # ... dumping failing output to the console
make distcheck       # VPATH build from the release tarball + suite
make clean           # remove build artifacts
make format          # clang-format the files you changed (see Coding Conventions)
make coverage        # gcov report (needs --enable-coverage; see Coverage)
make coverage-check  # the ratchet CI runs
make coverage-lines FILE=src/foo.c   # which lines are not reached
make docs            # re-render docs/aept.1.md from aept.1.scd
```

**README.md is written by hand.** It used to be `scdoc | pandoc` output —
the manpage, rendered — which put NAME and SYNOPSIS at the top of the
landing page and left escaped brackets in every heading. The reference is
still generated, by `make docs`, but into `docs/aept.1.md`, which the README
links to. Do not regenerate README.md from the manpage.

**`make distcheck` passing does not mean the tarball is complete.** It runs
configure, make and `make check` against the unpacked tarball, and nothing
in that path touches `aept.1.scd`, `python/` or `NOTICE` — all three were
missing from `make dist` while distcheck was green, which broke a package
build from a release tarball (`debian/rules` runs `scdoc` over the manpage
source and builds a wheel from `python/`) and dropped the third-party BSD
attributions that a source redistribution has to carry. They are in
`EXTRA_DIST` now. Anything a *consumer* of the tarball needs, rather than
the build itself, has to be listed there deliberately; check `make dist`
output when adding such a file.

Build dependencies: libarchive and OpenSSL **>= 1.1.1** (pkg-config), libsolv
(AC_CHECK_LIB). **Not libsolvext**: `src/deb.c` parses control stanzas itself
and builds solvables through libsolv proper, so `repo_add_debpackages()` and
the rest of the extension library have no caller — see the deb.c entry under
Architecture for why. `src/libfetch/` is a **fork**, no longer tracked upstream — edit it
directly; there is no patch series and no re-import script. It has been pruned
to what aept uses: HTTP and HTTPS GET, the connection cache, redirects, proxies
and basic auth from the source URL. Uploads, stat, directory listing, `.netrc`,
`HTTP_AUTH` and `HTTP_PROXY_AUTH` are gone. **Credentials come from a URL or an
`auth.conf`, and nowhere else** — the source URL or an apt-style auth file
(authfile.c) for an origin server, the `$HTTP_PROXY` URL for a proxy; there is
no environment variable that supplies a user and password. The auth file was
added for build-box: a token in a source URL ends up in the sysroot's
`aept.conf`, while the file stays on the host (`--auth-file` while
bootstrapping, `~/RealHome/.aeltra/auth.conf` inside a target). Its
credentials land in the same `src->user`/`src->password` at config time, so
everything below holds for them unchanged.
They also go nowhere else, **by construction rather than by discipline**:
`aept_url_split()` (util.c) separates the userinfo out of a source URL at
config-parse time, so `src->url` — the string every log message, validator
record and download path circulates — never contains a password a future
`aept_log_*()` call could leak. The two halves meet again in exactly one
place, `aept_download_cond()`, which parses the clean URL and injects
`src->user`/`src->password` into the `struct libfetch_url` before
`libfetch_get_http()` — the same two fields libfetch's own parser fills, so a
URL that still carries its own userinfo (anything going through
`aept_download()` directly) keeps working. The split decodes
percent-escapes through `libfetch_pctdecode()` itself, not a copy of it, so
there is exactly one definition of what an escape means — invalid escapes and
`%00` refuse the source, and the length caps match `struct libfetch_url`. The
decoder lives in `src/libfetch/pctdecode.c`, split out of fetch.c **with its
BSD licence header intact** so that the unit tests linking util.c can pull in
that one file rather than the whole fork and its OpenSSL dependency — the
BSD-licensed expression stays in a BSD-labelled file, and nothing of it is
restated under aept's MIT headers. The one deliberate divergence from
libfetch's URL parser is splitting at the *last* `@` of the authority, which
it never handled (a raw `@` in a password ran the host up to the next `@` and
the connect failed), so reading it as the user meant it breaks nothing that
worked.
`aept_url_sanitized()` stays as defense in depth on top: download.c redacts
its log strings (its `name` argument too, because update.c passes the URL
there) and validator save/load both sanitize before writing or matching.
`tests/test_redact_credentials.sh` holds both directions down: no password in
output or state, *and* — via condserver's `AUTH` log line — the Basic header
still on the wire, because redaction that quietly stopped sending the
password would look identical from the outside.
Range requests, restart/resume and `struct url_stat` are gone as well: aept
never set `url->offset`, so that machinery was unreachable by design yet live
enough that an **unsolicited `206 Partial Content` was accepted and written out
as a whole file**. `206` and `416` are now protocol errors, and so is an
unsolicited `304` — see the conditional-GET note under update.c.
`tests/test_http.sh` characterises its behaviour — run it after any
change there. It carries **no OpenSSL compatibility shims**: 1.1.1 is the floor, so
`TLS_client_method()` and `X509_check_host()` are used unguarded, and
`src/libfetch/common.h` includes `<openssl/{err,ssl,x509,x509v3}.h>` directly.
Its identifiers are all `libfetch_*` / `LIBFETCH_*` now, snake_case like the
rest of the tree, and its two OpenSSL setup helpers return **0 on success,
-1 on error** like everything else — they used to return 1 on success, which
is the inverse. aept includes it as `"libfetch/fetch.h"`, not `<fetch.h>`:
it is a vendored header, not a system one.

**The tree builds warning-free.** `make check CFLAGS="-O2 -g -Wall -Wextra
-Wno-unused-parameter"` emits nothing, tests included, so any warning at all is
one you introduced. Note that a `CFLAGS` change does not force a recompile —
`make clean` first or you are reading stale objects.

## Project Overview

**aept** (Aeltra Package Tool) is a minimal package manager for .aeltra packages with dependency resolution. It handles update/install/remove/upgrade operations using libsolv for dependency solving and libarchive for archive extraction. Uses libfetch for downloads. External tools: usign (signature verification), plus `rm`, `diff` and `/bin/sh`. Every one of them is exec'd by absolute path from the `AEPT_*_BIN` defines in `internal.h` — aept normally runs as root, so no exec may resolve through `PATH` or `$SHELL`.

**Symbol visibility.** `libaept` is built with `-fvisibility=hidden`, so the ABI
is what `AEPT_API` marks in the headers — not whatever is spelled `aept_*`. It
exports **43** symbols: the 40 in `aept.h`, plus `aept_log()`,
`aept_malloc()` and `aept_asprintf()`, which the CLI needs because it links
`libaept` like any other consumer. Before this it exported 139, including every
internal helper, and `src/libfetch/` stayed hidden only because its names
failed the old `-export-symbols-regex '^aept_'`. Tests that reach past `aept.h`
link the static archive (`_LDFLAGS = -static` in `tests/Makefile.am`), where
hidden visibility does not apply.

**The ABI baseline.** `tests/libaept.abi` records the ABI as *declarations*,
not as names — 58 interfaces: the 43 exported functions, plus every type and
enum in `aept.h`. `tests/test_abi_symbols.sh` checks it, and
`tests/abi-declarations.sh` extracts the current one by preprocessing the
headers with `-DAEPT_API=AEPT_EXPORT` (everything from `aept.h`, since it is
the public header; only marked declarations from the internal ones). Whole
declarations, because a symbol table has no signatures in it: a name list
cannot see that `aept_install()` grew an argument, that a field was added to
`aept_pkg_info_t`, or that the `AEPT_FLAG_*` enumerators were reordered — and
those break un-recompiled callers *silently*, which is worse than a symbol
going missing. Regenerate with **`make abi-update`**.

The three cases are not treated alike, following the `-version-number` rules
in `src/Makefile.am`:

- **removed** or **changed** → **fails**. Needs `major++, minor = revision = 0`,
  so old binaries are refused at load time rather than dying at run time.
- **added** → **passes**, with a note. An addition breaks no existing caller.
  It needs `minor++, revision = 0` before release and an `abi-update` so it is
  guarded from then on.

Read the diff before believing the verdict. Appending an enumerator reads as
**changed**, because the baseline records declarations as text, but is an
addition: the earlier enumerators keep their values and the enum's size is
unchanged, so `minor++` and `abi-update`, as `AEPT_ERR_NOMEM` did at `0:4:0`.
One *inserted* or *renumbered* is a break — and so would be one *removed*
from the middle, since everything after it renumbers. Renaming one in place
is neither: every value stays, and a caller using the old name has a
source-level change to make, not a binary one.

Two further checks hold regardless of the baseline: the exported set must equal
exactly what `AEPT_API` marks (so neither a leaked internal nor a declared-but-
missing function passes — this is what the old `-export-symbols-regex '^aept_'`
could not do, since `src/libfetch/` stayed hidden only by failing the prefix),
and every symbol must be a function (`T`), since `AEPT_API` marks nothing else.
An exported signature naming a type the baseline does not record also fails,
or that type's layout would be ABI with nothing watching it.

`nm` needs no configure check: libtool cannot build a shared library without
it, so `$(NM)` — substituted by `LT_INIT`, host-prefixed on a cross build — is
already guaranteed, and `binutils` comes with `build-essential` on Debian. Run
**after `make clean`** if you have changed `CFLAGS` or `LDFLAGS`: a
`Makefile.am` flag change does not force a recompile, so a stale tree reports
the old surface. `abidiff` would add little here — every public type is either
opaque (`struct aept_ctx`) or defined in `aept.h` out of primitives, so the
declared text *is* the ABI.

## Coding Conventions

**All code is formatted with clang-format before it is committed.** No
exceptions and no hand-tuning afterwards — the config is the style, and a
commit that leaves the tree unformatted is a commit that will be reformatted by
somebody else's edit later.

```bash
make format        # format what you changed: unstaged, staged and new files
make format-all    # the whole tree — for a .clang-format change or a fresh import
make format-check  # read-only; silent when clean, names offenders when not
```

`make format` is the one for day-to-day use: it touches only the files you
have changed, so it never buries your diff under an unrelated reformat.
`make format-check` exits non-zero on the first badly formatted file, so it
works as a pre-commit hook or a CI step.

`.clang-format` at the top level encodes the style and governs the **whole
tree**, `src/libfetch/` included. It is written against **clang-format 19** —
check `clang-format --version` before a tree-wide run, because other versions
differ slightly and will churn lines they should not.

Two settings are chosen for stability under editing rather than looks, because
a formatter that reflows lines you did not touch breaks string-matching edits:
`ColumnLimit: 100` (renaming a widely-used identifier reflowed 77 unrelated
lines at 80 columns, 19 at 100) and `ReflowComments: false`. Comment prose is
wrapped by hand. `BreakStringLiterals: false` keeps a log or usage message on
one line so it can still be grepped for.

**No C++ keyword as an identifier.** clang-format reads C as C++, so a
variable called `new` is a keyword to it, and the `&&` after an
expression involving one gets annotated as GCC's label-address operator:
19 wrote `&&new != url`, and 20 through 22 break the line around it
differently again, so a tree formatted by one fails `format-check` under
the other. `http_request()`'s `new` became `next` for this; keep
`class`, `delete`, `template`, `this` and friends out of identifiers as
well.

The tree-wide reformat is listed in `.git-blame-ignore-revs`; enable it with
`git config blame.ignoreRevsFile .git-blame-ignore-revs`.

- **4 spaces** indentation, no tabs
- Header guards: `{NAME}_H_7BF97F` suffix (e.g. `ARCHIVE_H_7BF97F`)
- Project headers: `#include "aept/foo.h"` — all in `include/aept/`
- Autotools config: `#include <config.h>`
- Functions return 0 on success, -1 on error
- Error cleanup via `goto cleanup` pattern
- OOM-safe allocators: `aept_malloc()`, `aept_realloc()`, `aept_strdup()`,
  `aept_asprintf()`. They never return NULL, so no call site checks — see
  **The out-of-memory escape** for where a failure goes instead
- **`last_error` classifies, it does not explain.** It names the
  conditions a caller may want to act on differently — a timeout worth
  retrying, a trigger owed, an allocation that could not be met — and
  `AEPT_ERR_NONE` beside a non-zero return means the failure had no such
  classification, not that the call succeeded. Do not fill that gap with
  a catch-all: `AEPT_ERR_GENERAL` would tell a caller exactly what `-1`
  already told them, and making every failure look alike hides the ones
  that are misclassified. `AEPT_OOM_ENTER` clears the field on entry, so
  a caller is never handed a condition that happened to an earlier call
  on the same context; `tests/test_oom.c` pins that
- Types use `_t` suffix: `aept_config_t`, `aept_source_t`
- `_GNU_SOURCE` defined in configure.ac (needed for `unshare`, `CLONE_NEWUSER`)
- License: MIT; file headers include SPDX and copyright. **Generated files are
  the exception**: `tests/libaept.abi` and `tests/coverage.baseline` carry
  `SPDX-FileCopyrightText: NONE` beside the licence instead of a copyright line,
  because neither holds anything to own — one is extracted from the headers by
  `make abi-update`, the other is measurements of the tree, and a measurement is
  a fact rather than an expression of one. Both still name the licence, so a
  scanner has an answer for a file that ships in the tarball. Do not "fix" those
  back to a copyright line; the reasoning is in each file's header
- **No self-attribution.** Agents do not add `Co-Authored-By`, "Generated with"
  or any other line that names a model, an assistant or its provider, in commit
  messages, changelogs, comments or anywhere else. The project does not endorse
  specific models or providers

## Testing

`tests/` holds TAP-style unit tests in C and integration tests in shell, both
run by Automake's harness.

- **Every fix ships with a test that has been shown to fail without the fix.**
  Revert the fix, run `make check`, confirm red, restore. A test that has never
  failed proves nothing.
- Unit tests that need file-scope helpers `#include` the `.c` directly — see
  `test_archive_path.c` (`archive.c`) and `test_trigger_entries.c`
  (`trigger.c`); otherwise link the module normally.
- Tests that log expected errors install a quiet context — see
  `silence_logging()` in `test_clearsign.c` — so a passing run stays clean.
- Shell tests source `tests/aeptlib.sh` (`make_pkg`, `make_pkg_conffile`,
  `make_pkg_script`, `make_pkg_tree`, `make_pkg_scripts`, `packages_stanza`, `add_repo`,
  `new_root`, `provision_shell`, `aept_run`, `make_keypair`,
  `make_inpackages`, `http_serve`, `http_stub`, `cond_serve`,
  `stall_serve`, `dribble_serve`, `tls_serve`) and `skip` (exit 77) when a
  tool is missing rather than
  failing. A bare `new_root` has no `/bin/sh`, so maintainer and trigger
  scripts die at exec (255) — deliberate in the tests that only need
  "non-zero"; a test that needs a script to *run* calls `provision_shell`,
  which copies dash and its libraries into the root, and skips if it cannot.
- libfetch is built without `file.c`, so HTTP/HTTPS are the only transports.
  Tests needing a real fetch serve over loopback via `http_serve`. `cond_serve`
  starts `condserver.py` instead when the test is about revalidation: it emits
  `ETag` and `Last-Modified`, honours both conditional headers with the RFC's
  precedence, and **logs what each request asked**. python3's own `http.server`
  handles `If-Modified-Since` but emits no `ETag` and reports nothing, so a test
  built on it cannot tell a conditional request answered `304` from one that was
  never made — which is exactly the distinction being tested. `dribble_serve`
  starts `dribbleserver.py`, which sends a body one piece at a time — and in
  chunked mode splits each chunk header from its own CRLF, and each chunk from
  its trailer — so the client spends the transfer waiting in `poll()` and a
  signal has somewhere to land. A server answering at loopback speed opens no
  such window, and the test would pass without ever exercising anything.
  `tls_serve` starts `tlsserver.py`, which serves a directory over HTTPS
  with the certificate it is given: the rejection tests hand it one that
  nothing trusts, and `test_tls_verify.sh` one signed by a CA the test
  minted itself and injected through `tlsget -C`.
- **Every relationship field has a contract test**, because a resolver
  that reads one of them slightly wrong fails silently. `test_depends.sh`
  (version bounds both ways, the `<<` boundary, alternatives including
  the fall-back to the second side), `test_provides.sh` (a dependency
  satisfied by a virtual name, installing a virtual name, several
  providers, a conflict reaching a provider), `test_conflicts.sh`
  (versioned conflicts firing inside their range *and not outside it*,
  `Breaks` satisfied by an upgrade), `test_weak_deps.sh`
  (`Recommends`/`Suggests`), and for `Replaces` the three named under
  clash.c. **`tests/test_script_order.sh` is the maintainer-script
  contract**: every package in it ships all four scripts, each logging
  its name and arguments, and each section asserts the *whole*
  sequence for one path — install, upgrade, supersede, disappear, and
  every failure point's unwind. Add a section there for any change to
  when a script runs; assert the sequence, not the one call.
  `tests/test_integrity.sh` does the same for `aept verify`: one kind of
  damage at a time, the whole reported line compared. A fixture subtlety: a package's relationships once
  *installed* come from its own control file via the status database —
  `packages_stanza` sets only what the index offers, so a declaration
  that must survive installation has to be in `make_pkg_tree`'s control
  argument. An index-only `Provides` disappears exactly when the package
  becomes the installed one, which is precisely when a conflict against
  it has to see it.
- Register new tests in `check_PROGRAMS` or `dist_check_SCRIPTS` in
  `tests/Makefile.am`; new headers go in `noinst_HEADERS` in the top-level
  `Makefile.am`, or `make distcheck` breaks.
- `tests/test_python.sh` drives the cffi bindings against the built
  `libaept.so` and holds `_cdef.py` against `tests/libaept.abi` (both
  directions; the three CLI-only exports allowlisted).  It builds a
  regular-package shim before importing: the repo's `aeltra/` is a
  namespace package, and a machine with the Aeltra tooling installed has a
  *regular* `aeltra` in dist-packages that shadows every namespace portion
  regardless of `PYTHONPATH` — without the shim the test would silently
  test the installed bindings.
- `httpget`, `partialget`, `rawget`, `tlsget`, `httpstub.py`, `stallclient`,
  `threadrace` and `scriptprobe` are harnesses driven by shell tests, not tests
  themselves: they are in `check_PROGRAMS` but deliberately absent from
  `unit_tests`, so `TESTS` never runs them directly. `partialget`, `rawget`
  and `tlsget` go to libfetch directly rather than through `aept_download()`,
  each for something it cannot express: stopping a response part-way, passing
  flags aept never does (verbose and its error-body drain, the address-family
  pins, no-redirect), and reading the TLS error classification — plus, via
  `-C`, trusting a test-minted CA.
- **`make` does not build `check_PROGRAMS`.** Running `./tests/test_foo` or a
  shell test after a plain `make` runs the *previous* binary, so a revert probe
  can come out green on a fix that is no longer there. This has now happened
  twice. Build the harness first: `make -C tests stallclient`, or `make check`.

**Do not force a failure with a resource limit.** `test_verify.c` once made `fork()` fail by setting `RLIMIT_NPROC` to 1; root is exempt from that limit, so under the package build — which runs the suite as root — the fork succeeded, the test still passed (usign failed for its own reasons), and the fork-failure branch went unreached on that machine alone, which is how the coverage ratchet failed in CI against a baseline blessed as a user. `-Wl,--wrap=fork` fails it the same way for every uid. The same applies to anything a capability waives: file permissions (`chmod 000` does not stop root either — `test_mark.sh` notes its cases as skipped when the write goes through), `RLIMIT_*`, ownership. Use the linker, or skip and say so.

**I/O failures.** `tests/test_iofail.c` is `test_oom.c` one layer down:
the I/O calls aept makes are wrapped (`-Wl,--wrap` on `fopen`, `fgets`,
`fwrite`, `fputs`, `fprintf`, `fclose`, `rename`, `mkdir`, `opendir`,
`readdir`, `stat`, `lstat`), the *n*-th call of the function under test
is failed for every *n*, and each iteration must return — having neither
crashed nor spun — and leave a context `aept_cleanup()` can still take
apart. Whether the call reports the failure or carries on is not
asserted: a directory that will not open is how "nothing is installed"
legitimately looks. `--wrap` only rewrites call sites
in the objects linked into the test, so the injection reaches aept's own
code and leaves libsolv, libarchive and OpenSSL working normally — which
also means the shell tests cannot use it, since they drive the installed
binary.

Its fixture carries an installed package, a status database and an index
offering a newer version, because `test_oom.c`'s package-less one stopped
a handful of calls in. It sweeps 368 I/O calls against 132 allocations.
**Set every path option** — `marks_file` and `pin_file` default to
`/var/lib/aept/...`, and a fixture that forgets them tests only the
already-failing path.

Like `test_oom.c` it asserts behaviour and never counts: how many calls
anything makes depends on the build and on the filesystem.

**Data races.** `make check` catches crashes and wrong answers, but a race that
happens to come out right passes silently — this was demonstrated: with the
`api_sort_pool` bug restored, `test_threads.sh` still reported zero failures
while ThreadSanitizer flagged it every run. So check races with TSan, not the
suite:

```bash
gcc -fsanitize=thread -g -O1 -D_GNU_SOURCE -I. -Iinclude -Isrc/libfetch \
    -o /tmp/threadrace_tsan tests/threadrace.c \
    $(ls src/*.c | grep -vE 'main\.c|cmd_.*\.c') src/libfetch/*.c \
    $(pkg-config --cflags --libs libarchive openssl) -lsolv -lpthread
setarch $(uname -m) -R /tmp/threadrace_tsan 20 <root-a> <root-b> <url>
```

`setarch -R` is required: TSan aborts with "unexpected memory mapping" under
the ASLR settings on current kernels. Build the roots the way
`test_threads.sh` does. Do not add a TSan build to `make check` — it needs its
own build of everything.

**Coverage.** Like the TSan build, a measurement build of its own:

```bash
./configure --enable-coverage   # in its own build directory, not this one
make coverage                   # report, whatever the suite did
make coverage-check             # the gate: nothing regressed
make coverage-update            # re-bless tests/coverage.baseline
make coverage-clean             # drop accumulated counters
```

**`make coverage-lines FILE=src/foo.c`** answers the other question: not
which files slipped, but *which lines*. It reads whatever the `.gcda`
already hold, so run `make coverage` first; add
`COVERAGE_LINES_FLAGS=--branches` to list branches never taken as well.

Use it rather than running `gcov` by hand and parsing the text output.
Text `.gcov` marks a partly-executed line **`5*`**, which a parser
expecting a bare count reads as *uncovered* — a covered function then
looks like a bug to chase. And gcov writes one file per object, so the libtool double-compile has to be
unioned by hand or half the hits vanish. `coverage-report.py` parses
gcov's **JSON** instead, which has exact counts and is already summed.

One thing it surfaces that is worth knowing: a line can carry a
**negative** count. That is gcov's own arithmetic going wrong on merged
profiles, not a line no test reached — the report scores anything not
positive as unreached, and `--lines` marks the negative ones so they are
not mistaken for something a test could fix.

`tests/coverage-report.py` runs `gcov` and sums it — no lcov and no gcovr, since
`gcov` comes with the compiler that is already required and python3 is already a
test dependency. `tests/coverage.tiers` assigns every file under `src/` to a
risk tier and records what that tier owes; adding a source file without adding
it there is an error rather than a silent omission, because which tier it lands
in is what decides how much coverage it owes. The reasoning behind each tier
is in `tests/coverage.tiers` itself.

`make coverage-check` is a **ratchet against `tests/coverage.baseline`**, not a
gate against the tier targets — it was built when most tiers were well short of
target, and a check that is red from the first day is a check that gets ignored.
The figures are measured at `-O0` (see the flag-ordering note further
down; an optimised build reads about 2.3 points higher and is wrong).
**Every tier is at or over its target** — security 91.2 against 90,
transaction 86.5 against 85, plumbing 86.3 against 80, CLI 80.7 against a
60 cap — and 86.7% overall. **Every security-tier file is over its 85%
floor**, so all the floors are hard gates. The rule is unchanged: a file
or tier dropping more than two points below its recorded figure fails, and
so does a file slipping back under a floor it has reached.

Closing the last of that gap was not a coverage exercise. The tests that
did it assert behaviour nothing had checked: that a pin survives its
neighbours being pinned, that an edited conffile survives an upgrade the
package did not touch, that a conffile path climbing out of the root is
refused by name, that installing a virtual name marks its provider manual
rather than leaving it for the next autoremove, that a shared dependency
outlives one of its dependants, and that a damaged pin or auto-installed
file costs the unparseable line and nothing else. Each was confirmed by
breaking the code it covers and watching it fail.

Seven things about the measurement, each of which has cost a wrong number:

- **A coverage build needs its own build directory.** A `CFLAGS` change does not
  force a recompile, so pointing `--enable-coverage` at an existing tree leaves
  it uninstrumented and reports zeroes — or worse, something stale. Note the
  source directory must *not* itself be configured, or configure refuses the
  VPATH build ("source directory already configured"); `make distclean` first,
  or do the ordinary build out of tree as well.
- **A VPATH build finds what the source tree has and it does not.** Anything
  an in-tree build leaves under `tests/` or `src/` that the coverage tree has
  not built yet is resolved through VPATH *as if it were the coverage tree's
  own*. Three forms of it so far, each after a new file was added: `.log`/`.trs`
  results (the harness then "fails to create" them), a `.o` for a new module
  (`libtool: 'libaept_la-foo.lo' is not a valid libtool object`, or an
  undefined reference at link), and — the silent one — a new **test binary**:
  `make` says `'/…/aept/tests/test_foo' is up to date`, runs the uninstrumented
  in-tree binary, and the file it tests reports lines unreached that its test
  plainly covers. Before `make coverage-check`, remove from the source tree the
  logs, objects and binaries of anything added since the coverage tree last
  built, or run the coverage build *before* the first in-tree `make check` of
  a new file. Read `cov.out` for `is up to date` naming a path under the source
  tree; that is this.
- **`-O0` has to be forced, not merely requested.** Automake emits
  `$(target_CFLAGS) $(CFLAGS)`, so `CFLAGS` lands last and gcc takes the last
  `-O` it is given — and `AC_PROG_CC` defaults `CFLAGS` to `-g -O2`, while
  `dpkg-buildpackage` exports an `-O2` of its own. Every compile line therefore
  read `-O0 -g --coverage -g -O2` and the numbers were measured on an optimised
  build for as long as the target existed. configure.ac now strips the
  optimisation level out of `CFLAGS` when coverage is enabled. It moved the
  overall figure by 2.3 points and the per-file denominators as well, since
  merged and cloned basic blocks change which lines are countable at all.
- **A package build must not hand the coverage tree its own flags.**
  `dpkg-buildpackage` exports `-ffile-prefix-map=<srcdir>=.`, which rewrites the
  source path recorded in each profile so that no `.gcda` maps back to a file
  under `src/`. The report then merges every profile and attributes none of
  them: each entry reads `0/0` and nothing errors. `debian/rules` gives the
  coverage tree `CFLAGS="-O0 -g" CPPFLAGS= LDFLAGS=` for this reason.
- **`test_abi_symbols.sh` skips itself** under coverage, via `AEPT_COVERAGE=1`
  from `AM_TESTS_ENVIRONMENT`. libgcov's runtime (`__gcov_dump`, `__gcov_master`,
  …) and `mangle_path` come out of `libgcov.a`, which is not built with
  `-fvisibility=hidden`, so they reach the dynamic symbol table and the "exported
  set is exactly what `AEPT_API` marks" rule is genuinely broken. The rule is
  right and the violation is real, so the test skips rather than learning to
  ignore a class of symbol — an exception carried there would also hide a real
  internal that escaped. Every ordinary build still checks it.
- **libtool compiles every object twice** — non-PIC into `src/`, PIC into
  `src/.libs/` — and the two carry *different* counters: the PIC copy accumulates
  from the `aept` binary through the shared library, the non-PIC copy from the
  statically linked test harnesses. Both are real and both must be summed. Run
  naively, gcov overwrites one with the other and `remove.c` reports **0.0%**
  when it is at 70.0%. The aggregator gives each object its own output directory.
- **Anything downstream of a `fork()` that leaves by `_exit()` is invisible**,
  because the counters are never flushed. `util.c`'s child paths
  (`unshare_and_map_user`, `write_map_file`, `child_err`) read as unentered
  however hard `test_offline_root_tmp.sh` exercises them. Do not chase those
  lines, and **do not add a `__gcov_dump()` to production code** to make them
  appear.
- **The number is not bit-reproducible, and gcov counters accumulate.** The
  three targets clear `.gcda` before running, because without that a second run
  reports the union of both and the figure only ever climbs — which would let
  the baseline creep up until a single fresh run looked like a regression. What
  is left after that is honest jitter: `install.c` moves by a line and two
  branches between clean runs (0.15 points on the file, 0.05 on its tier),
  presumably a path whose execution depends on timing, since `test_threads.sh`
  drives five contexts at once. Both are far inside the two-point slack. Do not
  chase a one-line difference between two runs; do look again if a tier moves by
  more than it.

Branch coverage is reported beside lines and never gated. It runs below
lines (~10 points: 86.7 vs 76.4), and the gap sits where the error handling is — a tier whose lines climb while its
branches do not is a tier whose new tests assert success and nothing else.

## Architecture

**Opaque context handle** — `aept_ctx_t` (opaque in `aept.h`, defined in `internal.h`) owns all state: config, solver, lock fd, callbacks, cancellation flag. Created by `aept_init()`, destroyed by `aept_cleanup(ctx)`. All public API functions take `ctx` as the first argument. Different threads may operate on independent contexts concurrently (e.g. different offline roots); `aept_cancel()` is safe to call from any thread.

Downloading used to be the exception, because libfetch kept its state in process globals. That is no longer so: the connection cache, the client certificate and the network timeout live in the per-context `struct libfetch_ctx` (`ctx->http`, created by `aept_init()`), and the error state is `_Thread_local`. **Nothing at file scope in `src/libfetch/` is mutable any more.** The last two globals, `libfetch_timeout` and `libfetch_restart_calls`, are gone: the first became `ctx->timeout`, stamped onto each connection and refreshed from the context when one comes back out of the cache; the second was a knob nobody set, guarding branches that never ran.

**Getting out of a transfer that is going nowhere.** Every wait in libfetch — connect, the TLS handshake, reads, writes — goes through `libfetch_wait()`, and every one of them is a `poll()`. That is not incidental. `poll(2)` is never restarted after a signal whatever flags the handler carries, whereas `read(2)` *is* restarted under `SA_RESTART`, which glibc's `signal(3)` sets by default and which `signal.siginterrupt(sig, False)` sets in Python. Waiting anywhere else costs an embedder the ability to abandon a stalled transfer, and it costs the timeout its coverage. This is why `libfetch_ssl()` puts the socket into non-blocking mode for the life of a TLS connection and drives `SSL_connect()`/`SSL_write()` through `WANT_READ`/`WANT_WRITE` loops: with a blocking socket OpenSSL waits inside its own `read(2)`, where neither property holds. It is also why `libfetch_read()` keeps EINTR out of the `SSL_ERROR_SYSCALL` flattening to `EIO`: a signal must arrive at the caller as a signal. (With a non-blocking socket the wait is in `poll()` and OpenSSL should never see EINTR itself, so that guard is belt and braces — it is not covered by a test.)

**A signal is reported, never retried down there — and never treated as a stream failure either.** Those are two different rules and both matter. libfetch reports EINTR rather than looping on it so the decision belongs to the caller, which is what lets `download.c` check `aept_cancelled()` *before* it retries and what lets a signal end a handshake that would otherwise hang: before a body has begun there is no reader to decide, so an interruption there is final. But an interrupted wait consumed nothing, so the stream survives it, and `struct httpio` keeps a transient `intr` apart from the sticky `error` that condemns a connection. Latching the two together is what made `download.c`'s `if (errno == EINTR) continue;` **unable to succeed** — the retry it cost landed on a stream that had already given up, was restated as `EIO`, and the transfer died of somebody else's `SIGWINCH`. Resuming is state, not luck: a chunk's closing CRLF is read at the top of the *next* fill (`trailer`/`trailer_got`), and `libfetch_getln()` resumes a half-read line instead of restarting it (`conn->line_partial`) — restarting would re-read the tail of a line as if it were the next one, and in a chunked body the lines *are* the framing. A connection therefore goes back in the cache only when its stream **ended at the end of its response** (`io->end_of_body`), not merely when it did not fail: anything else leaves bytes of this response on the wire for the next request to be answered by. `tests/test_signal_resume.sh` drives both framings under a signal storm; `/abandon` in `tests/httpstub.py` covers the caching rule with leftovers built to *parse*, since binary ones only produce a protocol error and a protocol error on a cached connection is silently retried on a fresh one.

**Persistence is assumed, not waited for.** The other half of "goes back in the cache" is whether the connection is reusable at all, and libfetch inherited that backwards: `keep_alive` started at 0 and was turned on only by a `Connection: keep-alive` in the response. That is HTTP/1.0's rule. HTTP/1.1 is persistent by default (RFC 9112 §9.3) and a server says so by staying silent — nginx and Caddy send no `Connection` header at all — so against `archive.aeltra.eu` the cache never engaged **once**, and every index and every package paid a fresh `getaddrinfo()` and a fresh handshake. Measured over five downloads of one URL: 10 `connect()` calls (five of them the unreachable AAAA) and 5 DNS queries before, 2 and 1 after. The default now comes from the reply's version, which `http_get_reply()` records in `conn->http_minor` rather than merely validating, and a `Connection` header overrides it in either direction. The field is a **token list** — `keep-alive, TE` and `TE, close` are both legal — so `http_has_token()` parses it instead of comparing the whole value against one token, and `close` wins when a peer names both. The six cases in `test_http.sh`'s reuse section pin the whole decision; two of them (`/implicit-ka`, `/ka-list`) are the ones that were red, and the other four exist so the fix cannot overshoot into "always persistent" — `/close-list` and `/http10` have the stub hold the connection open on purpose, since a server that hangs up produces one connection per request whatever the client believed, and the count would prove nothing.

A knock-on worth knowing: the per-download `getaddrinfo()` was also a per-download IPv6 connect attempt on any host whose AAAA is unreachable. That is not fixed — `libfetch_connect()` still walks the address list with `option network_timeout` as its per-address bound, so a blackholed AAAA still costs the full timeout — but it is now paid once per run instead of once per file.

Two escapes, in order of importance: a caller *must not* have to send a signal to get control back, because a signal acts on the whole process — hence `option network_timeout` (default 120s, `0` disables), an **idle** timeout re-armed on every wait, so a slow transfer completes and only a silent one is cut off. It reports `AEPT_ERR_TIMEOUT` via `aept_last_error()`, which the Python bindings turn into `AeptTimeout`. And a signal *must still* work for the CLI's Ctrl-C. `tests/test_timeout.sh` and `tests/test_cancel.sh` hold both down, the latter covering `SA_RESTART` explicitly. One wait is beyond reach: `getaddrinfo(3)` retries internally on EINTR, so an unreachable nameserver blocks for as long as `resolv.conf` allows — about ten seconds by default — neither bounded nor interruptible.

**TLS verification is not configurable, by design.** Peer verification is `SSL_VERIFY_PEER` and the `X509_check_host()` hostname check is unconditional; upstream's `SSL_NO_VERIFY_HOSTNAME` escape hatch is gone. The client certificate comes only from `aept_config` via `libfetch_set_client_certificate()` — upstream's `SSL_CLIENT_{CERT,KEY}_FILE` fallback is gone too, so a stray environment variable cannot make aept authenticate as somebody else. The trust store is loaded by naming `X509_get_default_cert_file()` and `X509_get_default_cert_dir()` explicitly rather than by calling `SSL_CTX_set_default_verify_paths()`, **because the latter resolves the store through `$SSL_CERT_FILE`/`$SSL_CERT_DIR`** — one variable replaces every trusted CA with the attacker's own, and it returns success either way. Verified: with `SSL_CERT_FILE` pointed at a self-signed CA, `set_default_verify_paths()` yields a store containing exactly that CA and nothing else.
One seam exists, for the test suite and nothing else: `libfetch_set_ca_file()` replaces the trust store for a context, which is what lets `tests/test_tls_verify.sh` mint its own CA and reach the *verified* side of TLS — above all the `X509_check_host()` rejection, which needs a trusted chain for the wrong name that no test could otherwise produce. Nothing in aept calls it, no configuration option or environment variable leads to it, and the symbol is hidden from the shared object like the rest of the fork; only the statically linked harnesses (`tlsget -C`) can name it. Do not wire it to config or the environment — the test's own "without `-C` the same server is refused" assertion exists to catch exactly that.

`tests/test_threads.sh` drives five contexts at once — two listing, one downloading, two cycling a package through install and remove — so the solver, archive extraction, the status database, the owner index and triggers all run concurrently. The same harness is clean under ThreadSanitizer (below).

All three `fork()` sites are async-signal-safe in the child: `aept_system()` and `aept_verify_signature()` do nothing but `exec` + `_exit`, and `aept_system_offline_root()` was reworked to match — pre-formatted uid/gid maps, literal `/proc/self/` paths, and `child_err()` instead of logging. No `setenv()` remains anywhere in aept, so libfetch's `getenv()` reads are races only if the *embedding application* mutates the environment concurrently. `readdir()` is used on per-context `DIR *` streams, and `dirname()`/`basename()` on private copies.

Not verified: OpenSSL's self-initialisation, and libsolv/libarchive safety for independent objects. Both are relied upon; neither is tested here.

A consequence worth knowing: the cache limits (4 connections, 2 per host) are now *per context*, not per process, so N contexts can hold up to 4N idle sockets.

**The out-of-memory escape.** The allocators cannot return NULL: 182 call
sites do not check, and threading a failure through all of them is a rewrite
rather than a change. But a library must not end its embedder's process
either, so a failure **unwinds to the public entry point**, which reports
`AEPT_ERR_NOMEM` through the failure channel it already had. They find the
context through **the same thread-local pointer the log macros read**, so no
signature changed. `aept_init()` is the exception and needs no mechanism: it
creates the context, so there is nothing to unwind to, and its `NULL` return
was always part of the API.

`aept_set_offline_root()` and `aept_set_cache_dir()` **return `int`** — the
only setters that do, being the only ones that allocate. `aept_last_error()`
alone does not serve here: the header documents that field for a call that
*returned non-zero*, which a `void` function never does. A failure keeps
the previous value, so a caller that ignores the result carries on with
the path it had.

**`last_error` is cleared exactly once, by the public entry point**
(`AEPT_OOM_ENTER`), and nothing clears it again once a call has begun:
failures set it, successes leave it alone. `download.c` used to reset it
per transfer, which let a success erase an earlier failure — an
`aept_update()` that lost one source to a timeout and then fetched the
next reported nothing in particular. `aept_download()` is not exported and
every production caller is inside an armed entry point, so the reset is
gone rather than guarded.

Only the outermost entry point arms the jump (`AEPT_OOM_ENTER` /
`AEPT_OOM_LEAVE`), so a nested call cannot overwrite a live `jmp_buf`, and
the flag is cleared before returning so an allocation outside any API call —
the CLI's own three in `main.c` — finds nothing armed and stays fatal. It
**does not unwind** (`longjmp()` runs no cleanup, so the abandoned call
leaks) and **does not roll back** (a mid-transaction failure leaves the
partial state `exit()` left, only the process survives to run recovery).

This is why **nothing in `msg.c` may allocate** — it is the path the failure
is reported along. `tests/test_oom.c` holds the contract down by wrapping the
allocators (`-Wl,--wrap`) and failing the *n*-th allocation for every *n*
across **all 23 public entry points that arm the escape** — driving only
one of them left the other twenty with their `AEPT_OOM_ENTER`/`LEAVE`
pair half-covered, the arming side exercised and the returning side never
reached.

The wrapper catches every allocation in aept's own objects, not only
the `aept_*()` allocators, and a site calling `malloc()` directly may
handle the failure itself or report its own error. So the sweep does not
demand `AEPT_ERR_NOMEM` from every injected failure. What it does refuse
is a `-1` beside `AEPT_ERR_NONE` **after an injected allocation
failure** — not because that pairing is wrong in general (see
`last_error` under Coding Conventions: it is the documented answer for a
failure with no classification), but because `api.c` uses the `aept_*()`
allocators throughout, so any allocation failure there reaches the escape
and sets `NOMEM`. A `-1`/`NONE` from this sweep therefore means a plain
`malloc()` has crept back in. That is how `api_architectures()` was
found returning `-1` with no error set, with an unchecked `strdup()`
beside it putting a NULL into the array it handed back — a failure in
the caller, which is worse than one in the callee. The one plain
`malloc()` left is `aept_init()`'s own context, whose NULL return is the
documented API. Wrap `calloc` too: gcc rewrites `malloc()`+`memset(0)`
into `calloc()` at `-O2`, and `aept_init()` is that shape. And the injector's state is `volatile`
behind a compiler barrier in `arm()`/`disarm()`: under LTO, which
Ubuntu's build flags turn on, a call under test is inlined into the
caller that armed it, and gcc knows `malloc()` and `calloc()` as
builtins that read no global memory, so the store arming the injection
was dead code and `aept_init()` returned a context with nothing ever
injected. Only the direct calls were exposed; the sweeps call through
a pointer. `_FORTIFY_SOURCE` is the other flag that changes the count:
it routes `vasprintf()` and `asprintf()` to their `_chk` variants,
which are wrapped as well, so a packaged build sweeps what the
development build does.

The sweeps are shallow for the transaction calls — that fixture has no
packages, so install and remove bail out after a handful of allocations.
What they still prove is the contract at the entry point. The sources do
answer, though: they point at a loopback responder inside the test that
says 404 to everything, so the stretch between connect and reply — the
request line, each header, the status line — is swept on every machine.
A name that does not resolve ended the download before it, and a builder
with a proxy configured was the first to reach `http_cmd()` under
injection and find it freeing an uninitialised pointer.

**Logging** uses a thread-local pointer (`_Thread_local` in msg.c) set by `aept_init()`. Log macros (`aept_log_error`, etc.) take no context parameter — they read from the thread-local pointer. Display/confirm callbacks and `aept_cancelled()` also read from it.

**Context parameter conventions:** public API and orchestrators take `aept_ctx_t *ctx`; pure config functions take `struct aept_config *cfg`; pure solver accessors take `aept_solver_t *s`; pure utilities take no context.

**Command flow** (main.c): parse CLI opts → `aept_init()` → `aept_load_config(ctx, path)` → dispatch to `aept_update(ctx)`, `aept_install(ctx, ...)`, etc. → `aept_cleanup(ctx)`.

**The CLI is five files.** `main.c` keeps the process-level concerns —
the global options, the signal handling, `init_aept()`, `cli_cleanup()`,
`transaction_exit()` and the dispatch on the command word — and each
group of commands has its own file:

| file | commands |
|------|----------|
| `cmd_transact.c` | install, remove, upgrade, autoremove |
| `cmd_query.c` | list, show, files, owns, print-architecture |
| `cmd_state.c` | mark, pin, unpin |
| `cmd_maint.c` | update, clean, triggers, configure |

`include/aept/cli.h` is the seam: the `OPTS_DISPATCH`/`OPTS_LEAF` macros
and the four shared functions. Each command's **usage text, option table
and handler live together** in one file — splitting the help text away
from the `getopt_long` table that implements it is how the two drift
apart. main.c's file-scope state stays private to it; only `init_aept()`
and `resolve_conf()` read it, so nothing else needed exporting.

It was one 1488-line file. The split moved no logic: the CLI tier came
out at 622/771 lines and 266/368 branches, identical on both sides. What
it bought is per-file visibility — `cmd_transact.c` at 76.3% is the
weakest part of the CLI, which a single 80.7% figure hid.

**Key subsystems:**

- **solver.c** — Wraps libsolv pool/repo/solver/transaction. **Recommends are not installed**: `SOLVER_FLAG_IGNORE_RECOMMENDED` is set unless `option install_recommends 1`. libsolv satisfies them by default — apt's behaviour — so before this `aept install` pulled in whatever a package recommended, transitively, with nothing having chosen that and no way to turn it off; a small root rarely wants it. `Suggests` is never followed either way. `tests/test_weak_deps.sh` pins both settings. `aept_solver_init()` calls **`pool_setdisttype(pool, DISTTYPE_DEB)` and fails if it cannot**. That is not cosmetic: `pool->disttype` selects the version comparison function, and the Debian and RPM ones disagree on **726 of the 23,259** adjacent pairs in Debian trixie's version strings — about 3% — with `+` the usual culprit (`1.0.1-1` against `1.0+2-1` is an upgrade to Debian and a downgrade to RPM). libsolv's default follows how *it* was built: Debian's package chooses DEB, an upstream cmake build defaults to RPM, so aept must not inherit it. A `-1` return means the library was compiled for a single, different disttype and every later comparison would be wrong, so init refuses. `tests/test_version_order.sh` pins it, and only bites on a non-Debian-default libsolv — which is what `scripts/musl-build.sh` provides, and how this was found. A test harness that builds its own pool (`test_deb.c`) must set it too; `pool_dep2str()` renders `|` and `<<` under DEB and ` or ` and `<` under RPM. Loads indexes via `aept_deb_add_packages()` (deb.c), not libsolv's own `repo_add_debpackages()`. Retrieves download filenames via `solvable_lookup_location()`. Max 64 repos. `order_takeovers()` runs last on the step list — after `transaction_order()` and after `reorder_transaction()`, which rebuilds it — and moves the removal of a package that another package in the same transaction replaces to after that package's installation. libsolv orders a conflict's removal first and cannot be asked for the other order: its only primitive for "installs over, then removes" is obsoletes, which also confers update candidacy. `tests/test_takeover_order.sh` pins both directions, including that a *bare* conflict still removes first. `aept_solver_resolve_install()` creates the whatprovides index *before* building the job, not only in `do_solve()`: the pin branch walks `FOR_PROVIDES` during job construction, and without the index that lookup segfaults — which it did, undetected, until the first test ever pinned a version and installed by name. Local files are also gated here against downgrades (see `--allow-downgrade`): an explicit solvable job is carried out by libsolv regardless of `SOLVER_FLAG_ALLOW_DOWNGRADE`, so the flag has to be enforced before the job exists. **The libc variants.** `libc_pairs[]` names the two pairs, `musl-libc`/`musl-libc-bbox` and `libc6`/`libc6-bbox`: the variant is the libc for build-box targets (exec redirected to the tools folder), provides the clean name at its own version, and conflicts with and replaces the clean package. `consider_matching_libc()` fills `pool->considered` before every whatprovides index, which is why all of them are built through `aept_solver_createwhatprovides()` — the map has to cover the pool it is used with. Outside a target every variant from a repository is left out; on a target a clean package is left out only where a variant of the same version and architecture is there, so repositories from before the variants still give a libc instead of none. Installed packages and command-line files are always considered: the rule is about candidates, so a root with the other kind keeps it through an upgrade (Replaces is kept under aept's own key, not as obsoletes, see deb.h, so neither package is an update of the other). `libc_request()` turns `install <clean name>` into a job by the *name* of the package that belongs in the root, since by provide the installed one of the other kind would already satisfy it and nothing would be swapped; `install <variant>` outside a target is refused in words when the repositories have the variant. `tests/test_libc_variant.sh` covers both kinds of root, each section shown red with its part of the rule taken out.
- **archive.c** — Two-level extraction (outer AR → inner tar), the `.deb` container layout. Handles nested decompression with libarchive callbacks. Originally adapted from opkg and GPL-licensed; **rewritten from scratch and relicensed MIT in `4f0989d`** — do not reintroduce opkg code here. Compression support (gzip always; xz/bzip2/lz4/zstd compile-time via `HAVE_*`).

  **Every file is written aside and renamed into place.** A regular file, symlink or hard link is extracted as `<path>.aept-new` and `rename()`d over its path, so the path holds the old object or the whole new one and never part of either — a write that fails half-way, for want of space or by a kill, leaves the old file where it was and the partial copy is removed (`tests/test_atomic_unpack.sh` proves it with a tmpfs that runs out). That is dpkg's per-file atomicity; not yet its per-package unwind, which would keep the displaced originals as `.aept-tmp` until the package is done and restore them on failure. A conffile stays at its aside name for conffile.c to decide. Directories are made in place. **Regular-file data is written by `write_regular()`, not `archive_read_extract2()`**: libarchive reports a `write()` that fails — `ENOSPC`, `EIO` — as `ARCHIVE_WARN`, the same code as "could not restore the mtime", and then `ftruncate()`s the file to the entry's full size, so a package that did not fit came out as a file of the right length with a hole where the data should be, and no error. Directories, symlinks and hard links have no data and stay with libarchive, with an `lstat()` after any `ARCHIVE_WARN` because the same code also covers an object it could not create. **libarchive's own knobs do not help here, and this was measured before deciding**: with `ARCHIVE_EXTRACT_SAFE_WRITES` (its aside-and-rename mode) and the disk writer driven directly — `archive_write_header()` / `archive_write_data()` / `archive_write_finish_entry()`, no `archive_read_extract2()` in the way — an `ENOSPC` on libarchive 3.7.4 came back as `ARCHIVE_WARN` (-20) from the data call, `ARCHIVE_OK` from the finish call with the error string cleared, and the temporary was renamed over the original regardless: a 400 KB file of the right length on a 128 KB filesystem, old content gone. The disk writer's error model is bsdtar's "warn and carry on", and no flag changes it.

  Two things libarchive did on its own that aept now refuses, each with a unit case in `tests/test_archive_open.c`: `rmdir` an empty directory to put a file in its place (the rename refuses that by itself), and keep a regular file found where a directory entry lands, under `ARCHIVE_EXTRACT_NO_OVERWRITE`, and report success (the directory is checked to be one afterwards). A third is kept deliberately: a missing parent directory is made on the way, as libarchive made it. A package ships an entry for every directory it writes into, and one made this way is in nobody's `.list` and outlives its package — but refusing the package for it would be the larger harm. Device nodes, FIFOs and sockets are refused at listing time, where the clash check reads the package before any script has run, and again at extraction; a hard link's header carries no file type of its own and must not be mistaken for one.
- **install.c** — Orchestrates: load repos → solve → download → then, per step, **unpack** (`do_install_package()` / `do_upgrade_package()`) and **configure** (`configure_package()`), with `remove_superseded()` between them. The maintainer-script sequence is dpkg's, and `tests/test_script_order.sh` asserts every line of it by having each script log its name and arguments:

  | | |
  |---|---|
  | install | clash check → `preinst install` → unpack → *(disappear, supersede)* → recorded `unpacked` → `postinst configure` → `installed` |
  | upgrade | clash check → `old-prerm upgrade new` → `new-preinst upgrade old new` → unpack → `old-postrm upgrade new` → delete files the new version dropped → replace scripts and list → *(disappear, supersede)* → `unpacked` → `new-postinst configure old` → `installed` |
  | remove | `prerm remove` → delete files → `postrm remove` → clean info dir |

  **`aept configure`** (`aept_op_configure()`) is the configure step on its own, for a package already installed: `postinst configure <installed version>` — what a reinstall passes — with no package file, no unpack and therefore no trigger. Only an `unpacked` package changes state, to `installed`, or to `triggers-pending` when its `{name}.triggers-pending` record exists, since the trigger machinery leaves an unpacked package's Status line alone. An unpacked package still beside one it conflicts with is refused — the supersede whose removal failed, which `remove_superseded()` already refused to configure — and a failed postinst leaves the state as it was. `tests/test_configure.sh` covers it, the refusal is a section of `test_script_order.sh`.

  Three things in that table were each got wrong once. **The clash check runs before any script**: it needs only the archive listing and the owner index, and a refusal is ordinary, so it must not come after a prerm that has already stopped a daemon. **The old postrm runs before the old files are deleted**, not after: it may need them. And **the failed step is unwound** — `preinst` or unpack failing runs `new-postrm abort-install` (or `abort-upgrade old new` followed by `old-postinst abort-upgrade new`, which is what restarts what the old prerm stopped); an old `prerm upgrade` failing gives the new version's `prerm failed-upgrade old new` a chance, and only if that fails too does the upgrade abort with `old-postinst abort-upgrade`; an old `postrm upgrade` failing tries `new-postrm failed-upgrade old new` and carries on either way; a `prerm remove` failing runs `postinst abort-remove`. There are no file backups, so an unwind after a failed unpack cannot put the old files back — the old postinst is still the only script that can restart the service.

  **Unpack and configure are separate steps** so that what a package supersedes (Conflicts + Replaces) can be removed in between: the old package must still be there when the new one is unpacked, so its files are taken over rather than vacated and refilled, and gone before the new one is configured, whose postinst would otherwise start a daemon on a port the old one still holds. That is the order dpkg keeps by removing a conflictor inside the unpack of the package replacing it. `remove_superseded()` pulls those ERASE steps forward and marks them in `done[]`; solver.c's `order_takeovers()` still guarantees they come *after* the install in the step list, which is what the clash check relies on. If the superseded package will not go — its prerm fails — the new one stays `unpacked` and is not configured, since configuring it beside the package it conflicts with is what the order exists to prevent. Everything else is still one step per package with the dependency fully configured before its dependant is unpacked, which is stricter than Policy asks and makes `Pre-Depends` trivially satisfied; a dependency cycle is the one place a postinst can run before its dependency is even unpacked.
- **remove.c** — Orchestrates: solve removal → prerm → delete files from .list → postrm → clean info dir → update status. There is no purge: `--purge` extends the deletion to modified conffiles but the postrm is still called with `remove`, and the postrm goes with the other info files, so a package removed without `--purge` cannot be purged later.
- **status.c** — Reads/writes the installed-packages database (Debian control format). Loaded into libsolv as the "@installed" repo.
- **update.c** — Fetches package lists. Carries on past a source that fails and returns `-1` at the end, so what it reports is an **aggregate**, and it sets `AEPT_ERR_GENERAL` regardless of what any one source hit. A per-source `AEPT_ERR_TIMEOUT` must not be passed up: it says "momentary, just now, try again", and may have happened a successful source ago — and which failure came *last* depends on the order the sources are configured in, so the same failures would report differently from one config to the next. The rule that falls out: **`AEPT_ERR_TIMEOUT` is reported only by operations that stop at it** — install, upgrade and remove abort at the first failed download, so there it always means "this is why we stopped". `tests/test_update_error.sh` drives `tests/updateerr.c` (the CLI folds the classification into an exit status, so a harness prints it) against a stalled source and a good one in both orders. With `check_signature` on (the default) it fetches **`InPackages.gz`** — index and signature in one object — and there is deliberately **no** fallback to `Packages` + `Packages.sig`, so blocking one request cannot push a client onto the two-object path. Decompression is capped at `MAX_INDEX_SIZE`, since the stream is chosen by the remote side. **The signature is checked here and nowhere else** — `aept_verify_signature()` has exactly one caller — so the stored index is trusted thereafter because it was verified once, when written. The `.sig` written beside it is never read again. The new index is written *aside*, verified there, and renamed into place only on success: verifying in place cost the client its last good index on every rejected update, which turned "freeze the client" — the strongest attack a bad signature affords — into "break the client". A refusal leaves the old index, its `.sig` and its validator exactly as they were; `tests/test_signature_reject.sh` holds this down.

  **Conditional GET.** The index request carries `If-None-Match` and `If-Modified-Since` when both are known, per RFC 9110 §13.1.3, and a `304` means keep what is on disk — no download, no re-verification, since it was verified when it was written. Packages are never revalidated: they are immutable and already checksummed. The validators live in `<lists_dir>/<name>.validator` (`validator.c`), the **first** per-source state file in the tree, as **opaque tokens echoed verbatim** — an ETag and an HTTP-date are equally unparsed, so there is no date parser anywhere in aept. That is the whole reason for a side file: apt keeps the validator in the cached file's mtime and is therefore forced through `time_t`, needing a parser *and* a generator, in a store any `cp` without `-a` resets. The record names the URL it was written for and is only sent back to that URL, or the same source fetched as `Packages.gz` instead of `InPackages.gz` would revalidate against the wrong document. It is written **last**, after the index has been verified and stored — a validator recorded for an index that was then rejected would earn a `304` and freeze the client on a document it never accepted. An **unsolicited `304` is a protocol error** in libfetch, on the same grounds as an unsolicited `206`: a request that asked no question gets no answer. **None of this is a freshness mechanism** — `ETag`, `Last-Modified` and `304` are all unsigned, a mirror answering "not modified" forever *is* the freeze attack, and only index.c's signed `Valid-Until` bounds it. `tests/test_update_conditional.sh` and `tests/test_validator.c` cover it.
- **index.c** — the repository metadata stanza an index opens with (`Origin`, `Date`, `Valid-Until`) instead of a package. Timestamps are UTC and fixed width, so comparing two is `strcmp` and needs no date parsing. `aept_index_check_expiry()` runs at **index load time** (`install.c` and `api.c`), not at update time, and that placement is the point: the client this catches is one whose updates never arrive, and an attacker who simply drops the request leaves a client on a stale index forever where nothing on the update path can see it. `option check_index_expiry` decides whether expiry is fatal — default `0` (warn and use it anyway), because enforcing needs a re-signing job republishing on a timer, and without one every archive that stops receiving uploads expires and every client stops working. A deployment that runs such a job sets it to `1`; `install` then fails and `api.c` skips the source rather than aborting the whole query. An index carrying no `Valid-Until` is never refused, or repositories indexed before the field existed would break. **Rollback is not defended against**: `Date` is emitted and signed, but nothing compares it to the index already held. `tests/test_index_freshness.sh` covers the rest.
- **deb.c** — control stanzas into libsolv solvables. aept builds
  solvables itself rather than calling `repo_add_debpackages()`, because
  that reader files `Replaces` under `SOLVABLE_OBSOLETES` and obsoletes
  is not what `Replaces` means. To libsolv an obsoletes is a *supersede*:
  the obsoleting package becomes an update candidate for the obsoleted
  one, so a plain `upgrade` swaps them. **No Debian field says that.**
  `Conflicts: X` with `Replaces: X` says X must go for this package to be
  installed, and that this package may overwrite X's files on the way —
  how a removal is carried out, not a reason to start one. Read as
  obsoletes, every mail transport agent is an upgrade path for every
  other. So `Replaces` is kept under a repodata key of aept's own
  (`aept_deb_replaces_key()`), which the solver never reads — and so is
  `Conflicts`, because `Breaks` is folded into `s->conflicts` as well
  and after that the solvable cannot say which names came from which
  field.

  `aept_deb_takeover()` is the single definition, and it implements
  **Policy 7.6's two disjoint readings**, chosen by whether the two
  packages conflict:

  - **7.6.2** (`AEPT_TAKEOVER_SUPERSEDE`) — "only takes effect when the
    two packages *do* conflict". The other package is being removed for
    this one to be installed and its files may be taken on the way. The
    replaced package **may be virtual** here; Policy's own example is
    every MTA declaring `Provides`/`Conflicts`/`Replaces` on
    `mail-transport-agent`, so the match resolves through `Provides`.
  - **7.6.1** (`AEPT_TAKEOVER_OVERWRITE`) — "only takes effect when both
    packages are at least partially on the system at once… not relevant
    if the packages conflict". Both stay installed and the field decides
    only who owns the overlapping files. Virtual names **do not** count
    here, by the same section: "must be mentioned by their real names".

  `Breaks` is deliberately not a `Conflicts` for this (Policy 7.3 against
  7.4). The documented 7.6.1 idiom is `Breaks` + `Replaces` on a package
  split, and reading it as a conflict would route it to 7.6.2 and remove
  a package Debian keeps. For *solving*, `Breaks` still becomes a
  versioned conflict — which libsolv can satisfy by upgrading the other
  package, which is what the field asks for. Where no such version
  exists a versioned conflict has only removal left; dpkg would refuse to
  configure instead. `tests/test_replaces_overwrite.sh` covers both.

  The grammar accepted is the **binary package** one: `name`,
  `name (>= 1.0)`, alternatives joined by `|`, entries separated by `,`.
  Architecture lists, build profiles and multiarch qualifiers belong to
  source packages and are refused — `.aeltra` is the only format aept
  consumes, and the real archive index uses none of them. Bare `<` and
  `>` mean `<=` and `>=` per Policy 7.1, which is the one place the
  parser deliberately differs from libsolv's (it reads them as strict).
  Version *comparison* is still libsolv's `pool_evrcmp`; only the text is
  parsed here.

  **The parser refuses what it cannot represent**, and drops the whole
  package rather than the offending field. A dependency that parses into
  something weaker than it says — a relation silently dropped — installs
  a package against a version it was never built for, and nothing
  downstream can notice. Losing one package is visible; that is the
  trade. `tests/test_deb.c` pins the grammar and every refusal.

  `add_stanza()` makes **one pass** over the stanza, dispatching each
  field by name, and `aept_stanza_next_field()` is zero-copy — it points
  into the stanza — with `aept_stanza_value()` the only allocation,
  made for the fields worth keeping. Each of those was a measured
  change: the first version scanned the stanza once per field (seventeen
  times, and absent fields cost a full scan each), and the first iterator
  copied every name and value, 61 mallocs per stanza against libsolv's
  2. With the block reader above, against libsolv per index load:

  |                     | glibc | musl  |
  |---------------------|-------|-------|
  | Aeltra, 502 pkgs    | 1.31x | 1.09x |
  | Debian, 68,825 pkgs | 1.11x | 0.80x |

  **Measure before optimising here** — the intuitive diagnoses were each
  wrong: the seventeen scans were nearly free, a 28% cut in allocations
  bought ~10% on the small index and nothing at scale, and a bump
  allocator showed allocation costs aept and libsolv *the same*. The gap
  was the extra copy of the index, which no allocation figure pointed
  to.

  Equivalence with libsolv's reader was established against the real
  archive index (502 packages, 354 versioned relations, 3 alternatives):
  every `requires`, `provides`, `conflicts`, `recommends`, `suggests`,
  plus arch, summary, description, install-size and location match
  exactly. The only difference is `SOLVABLE_DOWNLOADSIZE`, which libsolv
  sets only when stat'ing a `.deb` and never reads from the index's
  `Size:` field. `Source` is deliberately not stored — nothing reads it
  from the pool; `show` takes it from the stanza.

  That comparison was a **one-off**, and the harness for it is gone —
  `git log -- tests/debdiff.c` has it. It proved the takeover and then
  stayed green through four rewrites of the parser without ever finding
  anything, while the reasons not to keep it accumulated: it needed
  libsolvext, the dependency aept had just dropped; the list of
  deliberate differences to ignore kept growing; and it compared
  `pool_dep2str()` *text* rather than resolved providers, so a
  multiarch-qualified `libfoo:any` — a `REL_MULTIARCH` relation to
  libsolv, a literal package name to us, both rendering as the same
  string — read as identical when it is not.

  If a Debian-index comparison is ever wanted again, that last point is
  the thing to fix first: compare what each dependency *resolves to*,
  not how it prints, or the harness will certify a parser that is
  quietly wrong.

- **sums.c** — a package's shipped `sha256sums` (the control-archive member the Aeltra build tool writes: `<hex>  <path>`, `sha256sum(1)`'s format, regular files only, a hard link's second name with its own line). Read whole and refused whole: a list that is there and wrong — a bad line, a duplicate, an empty file — refuses the *package*, since a digest list that cannot be read is not one to trust half of. Sorted for `bsearch`; leading `./` and `/` ignored on both sides. **What it buys is a check at the only point in the chain that reaches the file itself**: signed index → package sha256 → gzip CRC → nothing, until now. `write_regular()` hashes every regular file as the bytes go by (OpenSSL `EVP`, not libsolv's `solv_chksum` that download.c uses for package checksums: measured on an x86_64 without SHA extensions, libsolv's portable C does 210 MB/s and OpenSSL 453, and with SHA-NI or ARMv8 crypto OpenSSL is several times faster again — hashing 100 MiB of files cost 0.50 s on top of a 0.12 s install with libsolv and 0.25 s with OpenSSL, so this is the one place in the tree where the digest library is the install's dominant cost; the holes of a sparse entry are fed to it as zeros, since they are zeros to a reader), and with a shipped list the digest is compared **before the rename** — a file that does not match never goes into place, an archive file the list lacks and a listed file the archive lacks both refuse the package, and the counts are checked at the end so the two sides must agree exactly. A package without the member (every one in the current archive) records aept's own digest. Both are `tests/test_sha256sums.sh`; the unit cases are in `test_archive_open.c`, including the one where the counts balance so only the per-file check can catch an unlisted file, and the sparse one. What is recorded beside the digest is **what is on disk after extraction** — owner and group from `fstat()` after the `fchown()`, so an `ignore_ownership` root does not verify every file as wrong-owner; a hard link's mode from `lstat()`, its header carrying none. **Ownership needs telling when it may fail.** `option ignore_ownership 1` (`AEPT_FLAG_IGNORE_OWNERSHIP`) says a failed `chown` is expected: aept still *tries* — so inside a user namespace the ids that are mapped, like 0, do get set — and a file it could not give to its owner stays whoever's it is, minus its setuid and setgid bits, since they would grant an identity the package did not mean. Without the option a failed `chown` is an error, and the message names the option. Two environments need it, both build-box's: an unprivileged install (the target root is assembled as a user, for compiling in and not for running), and **root inside a user namespace**, where aept is uid 0, `chown` to a mapped id works, and `chown` to an id the namespace does not map (`www-data`'s 33) fails with `EINVAL` however root it looks — `test_atomic_unpack.sh` found that one, since it runs aept under `unshare -Urm`. A uid-map sniffing variant that decided this without configuration was tried and rejected: whether a failed `chown` is acceptable is a property of the root, not of the process. `tests/test_unprivileged_owner.sh` has both environments, with and without the option, skipped as root. Two consequences for fixtures: **every test package's tar carries `--owner=0 --group=0`**, as real packages do — a fixture owned by the test user is unmapped inside a namespace and refuses to install there — and `new_root` sets the option, since the suite runs as a user. One thing to keep: the entry's name is copied once (`entry_name`) because `rewrite_all_paths()` and the aside rename replace libarchive's pathname, and a pointer into it named garbage in every message after that point — it did, in the device refusal, until the sums lookup made it visible.
- **integrity.c** — `aept verify`: every line of a package's `.list` held against the object at that path, one `aept_verify_entry_t` per difference. What is *recorded* decides what is *checked* — a column an older list lacks is not held against anything, and a regular file with no digest at all is reported `unverifiable` rather than passed, so a root from before digests were recorded is not silently "clean". A directory with a filesystem mounted on it (its `st_dev` differs from its parent's) is skipped whole — on a live root `/proc` and `/sys` are kernel-owned 0555 whatever `base-files` shipped, and the first run against a real build-box target reported exactly those two; note the `.list` records directories with a trailing slash, so the parent lookup trims it first. The kinds are ordered from "nothing there" inward: `missing`, `type` (and nothing further — comparing a directory's size to a file's is noise), `mode`, `owner` (only without `ignore_ownership`, since ownership was never applied there; `--ignore-ownership` sets the same flag for one call), `link`, then for a regular file `size` *or* `digest`, not both. A conffile is compared against the md5 the conffile record keeps and reported as `conffile`, which is not damage: the admin's edit is the expected state. The CLI exits 0 for nothing damaged, 1 for damage, 2 for an error — `conffile` and `unverifiable` are reported and do not fail, which is what lets `aept verify` gate a health check on a real device. Repair is `aept install --reinstall`, and the test proves it restores every case but the conffile, which a reinstall rightly leaves alone. Digests are OpenSSL `EVP`, like `write_regular()`'s; whole-file reads, so `verify` of a root costs one pass over its files. `tests/test_integrity.sh` produces each kind of damage one at a time and compares the *whole* output line and the exit status — those lines are the contract a script would parse. A libc of the other kind than the root (see solver.c) is not damage: `note_libc_mismatch()` warns on stderr, with the way back, and the exit status stays what the files say.
- **listfile.c** — the per-package file list, `{info_dir}/{name}.list`, and the **only** code that parses or writes one. Seven readers used to split the line by hand (`remove.c`, `install.c`'s old-file read, `clash.c`'s takeover rewrite, `owner_index.c`, `api.c`'s `files` and `owns`, `trigger.c`), each with its own over-long-line handling; they all take `aept_list_next()` now, so a column is added in one place. The line is `path mode uid gid size sha256 [link]`, tab-separated, `-` for a column that does not apply; the two older shapes `path mode` and `path mode link` still read, a missing column reading as unknown (uid/gid/size −1, sha256 NULL) rather than zero. `entry.raw` is the whole line for a rewrite that keeps lines it does not touch. Nothing reads the link column: the clash check compares the *new* package's target against the symlink on disk, not against the list — which is why the column could move from third to seventh. `tests/test_listfile.c` pins every form; breaking the parser was shown to fail both it and the callers' tests. The uid, gid, size and sha256 columns are filled by archive.c since the digests landed (see sums.c); a list written before that has `-` there and reads as unknown.
- **stanza.c** — reading fields back out of a control stanza. Two
  callers. deb.c parses an index with these, so this is where the format
  is actually read: `aept_stanza_foreach()` splits an index into stanzas
  and `aept_stanza_field()` answers one field. `aept show` uses them
  again on a single stanza, because the pool is a *solving*
  representation and not a record of what the packager wrote — it
  re-renders `libx (>= 1.0)` as `libx >= 1.0`, appends every package's
  implicit `name = evr` to `Provides`, and scales `Installed-Size` from
  kB into bytes. So display reads the stanza the pool was built from:
  `{info_dir}/{name}.control` for an installed version, `{lists_dir}/{repo}`
  for one a source offers, since `query_load_repos()` names each repo
  after its source and that name is the index's filename. Only `show` may
  do that — it is a linear scan per package, the wrong shape for `list`,
  which must keep asking the pool. The solver is still the right thing to
  *find* a package with; it is only the wrong thing to *describe* one
  with. `aept_stanza_field_lines()` is the variant that keeps a value's
  lines apart, for `Description`, whose first line is the summary and
  whose body is laid out by its author; every other field is one logical
  value and folds onto a single line. An over-long line is dropped whole
  rather than read in pieces, which would invent a field out of the
  middle of somebody's `Description`.
- **clearsign.c** — Splits a signify clearsigned envelope into message and signature. Splits at the **last** signature marker, because the envelope has no escaping and a package `Description` can contain a line that looks like one. The signature covers the index bytes exactly, trailing newline included.
- **verify.c** — Invokes usign via the absolute `AEPT_USIGN_BIN`. usign has no clearsign verify mode, only detached `-m message -x sigfile`, which is why clearsign.c splits first. `usign -V -P <dir>` looks the key up by the fingerprint embedded in the signature, expecting `<dir>/<fingerprint>`. Note `aept_config_apply_offline_root()` does not prefix `usign_keydir`, by design — verification always uses the host trust store.
- **conffile.c** — Conffile hashes in `{info_dir}/{name}.conffiles`. On upgrade, `aept_conffile_resolve_upgrade()` rewrites the file from the *new* set and runs *before* install.c's `remove_info_files()` — which is why that function's extension list deliberately omits `conffiles`.
- **owner_index.c / clash.c** — In-memory path → owning-package index, built once per transaction and threaded through install/upgrade/remove so later clash checks see earlier steps. The takeover rule is `aept_deb_takeover()` (deb.c), and the two Policy 7.6 readings are handled differently:
  a **supersede** needs nothing extra — the other package is being removed anyway, solver.c orders that removal after this install, and the fileset threaded into it stops the removal deleting what it handed over.
  An **overwrite** leaves the other package installed, so it must stop claiming the path: `aept_clash_check()` records `(owner, path)` into an `aept_takeover_list_t` and `aept_clash_commit_takeovers()` rewrites that owner's `.list` **as soon as the new package's files are on disk** — after the unpack, before the postinst. The files are the new package's from that moment whatever its configure step does, and gating the rewrite on the postinst is how a failed one left the old owner still claiming a path whose later removal deleted the new package's file. Only non-directories can be taken over, since `aept_ar_list_data_paths()` skips directories, so a shared directory is never struck from anyone's list. An owner left owning no files at all has **disappeared**: `aept_do_disappear()` (remove.c) runs its `postrm` with `disappear <overwriter> <overwriter-version>` and clears its info files — before the overwriter's postinst, as dpkg does it — unless another installed package still depends on it (`still_depended_on()`, Depends and Recommends, through any name it provides), in which case it stays installed owning nothing, as it would under dpkg. Deliberately *not* routed through `aept_do_remove()` — no `prerm`, because nothing knew in advance; no file deletion, because every file it had is now somebody else's; and its conffile *records* go with its other info files while the conffiles themselves stay, having been taken over too. Only non-directory entries count towards "owns no files", since directories are shared by everyone who ships into them. `aept_run_script_args()` exists for this one call, the only maintainer-script invocation in the contract carrying more than an action and a version.

- **trigger.c** — Directory-watch triggers from `{info_dir}/{name}.triggers`, matched via `fnmatch` against directories touched by the transaction. **A failing trigger script never fails the completed transaction, but it never vanishes either**: the matched directories are written to `{name}.triggers-pending` *before* the script runs — so a failure, a crash and a Ctrl-C all leave the same record — and the package's `Status:` is set to `triggers-pending` (restored, and the record removed, on success; the side file is authoritative, the Status line derived from it). Every later transaction retries the record merged with anything newly matched, and `aept triggers` retries on demand. The status feed for libsolv normalizes `triggers-pending` to `installed`, like `unpacked`: the files are on disk and clash detection must see them. The CLI reports the state as **exit 2** ("transaction succeeded, a trigger is owed") via `AEPT_ERR_TRIGGER` in `aept_last_error()`; embedders and the Python bindings read the same channel. The pending scan collects names before running anything — the scripts rewrite files in `info_dir`, and mutating a directory mid-`readdir()` can hand entries back forever. Removal deletes the record with the other info files; the upgrade-side `remove_info_files` deliberately keeps it, so the retry runs the *new* version's script.
- **authfile.c** — source credentials from an apt-style `auth.conf`. Reads **exactly one file**, the first that exists of `--auth-file` (`aept_set_auth_file()`, a host path, literal like `--cache-dir`), `<home>/RealHome/.aeltra/auth.conf` inside a build-box target when euid is not 0 (home from `getpwuid()`, not `$HOME`, which `sudo` and friends leave pointing elsewhere), and `/etc/aept/auth.conf`; the last two under the offline root. No overlay: a merge would make "which token was sent" depend on two files and a precedence rule, and a target's own file is more often an accident than a wish. An entry applies **only to https** sources, at a path-segment boundary, first match wins, and never to a source whose URL carries credentials. It fills `src->user`/`src->password` and sets `src->file_credentials`, so `aept_set_auth_file()` after the config is loaded can drop exactly what a file gave and apply another. **Nothing read from the file is logged**: a malformed entry is reported by file and line, never by token, since the token at fault may be a password. The file used is kept in `cfg->auth_file_used` and named per source by `aept update` at debug level — not at load time, because the CLI sets the verbosity only after `aept_load_config()`. `tests/test_authfile.c` covers parsing, matching and the lookup order; `tests/test_auth_file.sh` the CLI and, through condserver's `AUTH` line, that plain http gets nothing. There is no positive wire test: the CLI cannot be told to trust a test CA, and `test_redact_credentials.sh` already holds the path from `src->user` to the wire.
- **download.c** — wraps `src/libfetch/` for HTTP/HTTPS retrieval of indexes and packages. The only caller of the fork outside `api.c`, which sets up and tears down its connection cache. A body that ends before its `Content-Length`, or a chunked body that ends mid-chunk or without its CRLF framing, is an **error**, not a short read: `struct httpio` sets `error`, so the stream fails and its connection is dropped rather than returned to the cache. An interrupted read is not one of those — it is retried here, and only here, because this is the level that knows whether the interruption was a cancellation. Only the checksum saves a truncated package; nothing saves a truncated unsigned index. `aept_download_cond()` adds the conditional form: it hands libfetch the validators to send and reports back the ones the server offered, and turns the `304` — which libfetch reports as a NULL return with `LIBFETCH_HTTP_NOT_MODIFIED` in `libfetch_last_error`, the way every other status arrives — into an `*unchanged` of 1 with nothing written. `aept_download()` is the unconditional wrapper. A failure is logged with its reason from `libfetch_last_error` (`describe_failure()`): the HTTP status in words, the TLS failure kind, `strerror()`/`gai_strerror()` for the errno and netdb categories. A 401 is told apart by whether the request carried credentials, and for an `http://` url gets the hint that auth file credentials only go to https -- the case of a server redirecting http to https behind a token, which otherwise reads as a bare "failed to download". libfetch never clears `libfetch_last_error`, so it is reset before each transfer; a body that fails to read may set nothing, and the reason would otherwise be an earlier transfer's. `tests/test_download_errors.sh` drives `httpstub.py`'s `/auth401/` and `/status/<code>/` paths.
- **api.c** — Public API implementation behind `aept.h`; **pin.c** version pinning, **autoremove.c** unneeded auto-installed packages, **clean.c** cache cleanup, **validator.c** the cache-validator record beside each index.

  **The three marks.** An installed package is auto, manual or protected — one of the three, never two — and the file makes that structural: `{marks_file}` (default `/var/lib/aept/marks`) holds one `name mark` line per package that is auto or protected, **manual is the absence of a line**, and every write (`marks_rewrite()` in status.c) drops the name's line before appending the new one, so a name has one line by construction. It replaced two separate name lists (`auto-installed` and a protected file), which were independent sets that a hand edit could put a package in both of — and a package in both was removable by autoremove, which takes its candidates from the auto set and calls `aept_do_remove()` without the solver. The API is `aept_status_get_mark()` / `set_mark()` / `load_marked()`; `aept_mark_auto/manual/protected()` are one `set_mark` each. **The file is read once per API call** into `ctx->marks` (`marks_load()`), every lookup is answered from that copy, every write keeps it in step, and `AEPT_OOM_ENTER` drops it so no call trusts what an earlier one saw — safe because the transaction lock keeps anything else from editing the file under a call. Without the copy a transaction that marks each of its N packages as it goes re-read the file N times, O(N²): 2000 marks cost 409 ms as rewrite-everything, 80 ms with append, 27 ms with the copy, and the per-mark cost is now flat. `set_mark()` writes only on a *change* of mark: a mark already held and manual on a name with no line (every removal asks for that) cost nothing, a new mark for a name with no line is an O(1) append (after checking the file ends in a newline — a hand-edited one that does not would fuse the new line onto the last and cost both marks), and only a change or a drop rewrites. A test harness that edits the file behind a context's back must call `aept_marks_reset()` as a new API call would (`test_marks.c`'s `write_file()`). `test_mark.sh` refuses each write path separately: a read-only *file* stops the append, a read-only *directory* stops the rewrite's temporary — the file alone being read-only would just be renamed over. A line that does not parse is ignored on read and dropped on the next write, like a damaged pin line; a hand-made duplicate reads by its first line. Autoremove needs no protected check of its own: its candidates are the auto set. **Protected is enforced in the solver**, not per command: `keep_protected()` (solver.c) adds `SOLVER_INSTALL | SOLVER_SOLVABLE_NAME` for every protected name that is installed to *every* job list, so a removal by name, a dependant of a removal, a conflict, and an upgrade that would have to drop it all come back as solver problems, and any version still satisfies the job so upgrades go through. `aept_op_remove()` refuses a typed name (resolved through Provides, like the removal job) up front in words, naming `mark manual` as the way out; the disappear gate in clash.c keeps a protected package that has lost all its files. The mark is on a package, not on a virtual name — "keep a provider of init" is a dependency, and the documented answer is to protect a package that depends on `init`. `aept install <name>` of a protected package leaves it protected; only `mark` changes the mark. There is no force flag: the config-free override is `mark manual`, which is what makes "protected" mean what the image said rather than what the last operator typed. `tests/test_protected.sh` covers every row of that, each shown red with its enforcement point disabled.
- **util.c** — `aept_system()` / `aept_system_offline_root()` for subprocess execution. Offline root uses `unshare(CLONE_NEWUSER)` + uid/gid mapping + chroot for non-root installs. Also the `aept_fgets_is_truncated()` / `aept_fgets_drain_line()` pair every line reader in the tree uses to drop over-long lines rather than parse them in pieces.
- **script.c** — Runs maintainer scripts (preinst/postinst/prerm/postrm) through `aept_system_offline_root()`, **with the interpreter the script names in its first line** (`aept_script_interpreter()` in util.c, which trigger.c uses as well): the path, and what follows it as one argument, as the kernel reads a `#!` line; `/bin/sh` for a script without one. aept starts that interpreter on the script itself rather than executing the file — a preinst runs from `tmp_dir`, which is commonly mounted `noexec`, and the file then needs no execute bit either. Before this every script was run as `/bin/sh <script>`, which made the first line a comment: the `-e` the build tool writes there was never in effect, and no package could have a script that works without the system's `/bin/sh` — busybox needs exactly that (`#!/bin/busybox sh`), to remove its applet links when the package providing the `/bin/sh` link has already gone. Which interpreters a package may name is the build tool's policy (aeltra-pack allows two), not aept's. `tests/test_script.c` pins the reading of the line and all three properties; `tests/test_triggers.sh` the trigger side. No environment is set for them: with an offline root the script runs chrooted, so it already sees that root as `/` and needs no prefix variable (unlike opkg, which does not chroot and passes `$PKG_ROOT` instead).
