<!-- Generated from aept.1.scd by scripts/render-manual.sh.
     Do not edit: run "make docs" instead. -->

# NAME

aept - Aeltra Package Tool

# SYNOPSIS

**aept** \[-c \<file\>\] \[-o \<dir\>\] \[-C \<dir\>\] \[-v\]
\<command\> \[options\] \[args...\]

# DESCRIPTION

**aept** is a minimal package manager for .aeltra packages with
dependency resolution. It uses libsolv for dependency solving,
libarchive for archive extraction, and libfetch for HTTP downloads.
Signature verification is performed by usign.

# GLOBAL OPTIONS

**-c**, **--conf** \<file\>

> Use *file* as the configuration file instead of the default
> */etc/aept/aept.conf*.

**-o**, **--offline-root** \<dir\>

> Use *dir* as the package root directory. See **OFFLINE ROOT**.

**-C**, **--cache-dir** \<dir\>

> Override the cache directory, replacing whatever the config file
> specified. Unlike **option cache_dir** in the config file, this value
> is treated as a host path and is **not** prefixed with the offline
> root. This is the "CLI is literal" rule: paths that come from the
> caller are host-absolute; paths that come from a config file living
> inside a target are relative to that target.
>
> If **--cache-dir** is not given on the command line, the environment
> variable **AEPT_CACHE_DIR** is consulted. This lets a wrapper set the
> override once and have it apply to indirectly invoked aept calls
> (bootstrap or maintainer scripts) whose command lines it does not
> control. Precedence: **--cache-dir** \> **AEPT_CACHE_DIR** \>
> **option** cache_dir \> default.

**--auth-file** \<file\>

> Read source credentials from *file* instead of looking an auth file
> up. Like **--cache-dir**, this is a host path and is **not** prefixed
> with the offline root. A file that cannot be read is an error. See
> **CREDENTIALS**.

**-v**, **--verbose**

> Increase verbosity. Can be specified multiple times.

**-h**, **--help**

> Show usage summary and exit.

# COMMANDS

## update \[options\]

Fetch package lists from all configured repositories. Package lists are
stored in the lists directory (see **FILES**).

When signature checking is enabled, the list is fetched as
*InPackages.gz*: a single object carrying both the index and its
signature. Fetching one object rather than an index and a detached
signature separately removes the window in which a repository
republished mid-update can serve two files that do not belong together.
A repository that is signed must publish *InPackages.gz*; there is
deliberately no fallback to *Packages.sig*, so that blocking a single
request cannot push a client back onto the two-object path.

When signature checking is disabled, *Packages* or *Packages.gz* is
fetched directly and nothing is verified.

## install \[options\] \<packages...\>

Install one or more packages by name. Dependencies are resolved
automatically. Packages that are already installed at the requested
version are skipped. The solver may also schedule removals if a package
conflicts with or replaces an installed package.

**-f**, **--force-depends**

> Install a package even if one of its dependencies cannot be met. The
> dependency is ignored with a warning, and the others are still
> resolved. A conflict remains an error.

**-d**, **--download-only**

> Download packages to the cache directory but do not install them.

**-n**, **--noaction**

> Dry run. Show which packages would be installed or removed, but do not
> actually perform any changes.

**--non-interactive**

> Do not prompt. Implies **--force-confold**, which can be overridden by
> also passing **--force-confnew**. Automatically enabled when standard
> input is not a terminal.

**--allow-downgrade**

> Allow installed packages to be downgraded. Without it a downgrade is
> refused, whether the older version was resolved from a repository or
> handed over as a local package file.

**--no-cache**

> Download, install, and immediately delete each package instead of
> downloading all packages first. Useful on devices with limited
> storage. Ignored when **--download-only** is also specified.

**--reinstall**

> Reinstall packages that are already installed at the requested
> version.

**--force-confnew**

> During upgrades, always install the package maintainer's version of
> conffiles without prompting, even if the file has been locally
> modified.

**--force-confold**

> During upgrades, always keep the currently installed version of
> conffiles without prompting, even if the package ships a new version.

**--keep-going**

> Continue past per-package errors (such as failing maintainer scripts)
> instead of aborting the transaction. Useful for bringing a partially
> broken system back into a usable state. **aept** still exits with a
> non-zero status if any package failed.

## remove \[options\] \<packages...\>

Remove one or more installed packages. Reverse dependencies are resolved
automatically, and any packages that depend on the removed packages will
also be removed unless **--force-depends** is given.

**-f**, **--force-depends**

> Ignore dependency errors from the solver and proceed anyway.

**-n**, **--noaction**

> Dry run. Show which packages would be removed, but do not actually
> perform any changes.

**--non-interactive**

> Do not prompt. Automatically enabled when standard input is not a
> terminal.

**--purge**

> Also remove conffiles that have been modified since installation.
> Without this option, modified conffiles are preserved on disk.

**--keep-going**

> Continue past per-package errors (such as failing maintainer scripts)
> instead of aborting the transaction. **aept** still exits with a
> non-zero status if any package failed.

## autoremove \[options\]

Remove auto-installed packages that are no longer needed. A package is
considered unneeded if it was automatically installed as a dependency
and no manually installed package depends on it.

**-f**, **--force-depends**

> Ignore dependency errors and proceed anyway.

**-n**, **--noaction**

> Dry run. Show which packages would be removed, but do not actually
> perform any changes.

**--non-interactive**

> Do not prompt. Automatically enabled when standard input is not a
> terminal.

**--purge**

> Also remove conffiles that have been modified since installation.

**--keep-going**

> Continue past per-package errors (such as failing maintainer scripts)
> instead of aborting the transaction. **aept** still exits with a
> non-zero status if any package failed.

## upgrade \[options\]

Upgrade all installed packages to the latest available version. Packages
that have been pinned (see **pin**) are held back and not upgraded.

**-f**, **--force-depends**

> Install a package even if one of its dependencies cannot be met. The
> dependency is ignored with a warning, and the others are still
> resolved. A conflict remains an error.

**-d**, **--download-only**

> Download packages to the cache directory but do not install them.

**-n**, **--noaction**

> Dry run. Show which packages would be installed or removed, but do not
> actually perform any changes.

**--non-interactive**

> Do not prompt. Implies **--force-confold**, which can be overridden by
> also passing **--force-confnew**. Automatically enabled when standard
> input is not a terminal.

**--allow-downgrade**

> Allow the solver to downgrade installed packages.

**--no-cache**

> Download, install, and immediately delete each package instead of
> downloading all packages first. Useful on devices with limited
> storage. Ignored when **--download-only** is also specified.

**--force-confnew**

> Always install the package maintainer's version of conffiles without
> prompting, even if the file has been locally modified.

**--force-confold**

> Always keep the currently installed version of conffiles without
> prompting, even if the package ships a new version.

**--keep-going**

> Continue past per-package errors (such as failing maintainer scripts)
> instead of aborting the transaction. **aept** still exits with a
> non-zero status if any package failed.

## mark manual \[--all\] \<packages...\>

Mark one or more installed packages as manually installed. Manually
installed packages are never candidates for removal by **autoremove**. A
protected package marked manual loses its protection.

**--all**

> Mark all auto-installed packages as manually installed. Protected
> packages are left as they are.

## mark auto \<packages...\>

Mark one or more installed packages as automatically installed.
Auto-installed packages become candidates for removal by **autoremove**
once no manually installed package depends on them.

## mark protected \<packages...\>

Mark one or more installed packages as protected. A protected package
cannot be removed: not by name, not to satisfy a conflict, and not by an
**upgrade** that would have to drop it -- such a transaction is refused
as a whole. It can still be upgraded. The protection is lifted with
**mark manual**.

An installed package carries exactly one of the three marks; a package
the solver installed to satisfy a dependency starts out auto, one named
on the command line starts out manual. Installing a protected package
again by name does not change its mark.

To protect a set of packages by what they provide rather than by name,
protect a package that depends on them: with *base* depending on *init*,
protecting *base* keeps some provider of *init* installed while still
allowing one provider to replace another.

## pin \<packages...\>

Pin one or more packages to their currently installed version. Pinned
packages are held back during **upgrade**. To pin to a specific version,
use the *name*=*version* syntax:

> aept pin mypackage=1.2.3

## unpin \<packages...\>

Remove version pins for one or more packages.

## show \[options\] \<package\>

Show information about a package: name, version, architecture, section,
source package, maintainer, installed size, dependencies, homepage,
download size, filename and description. A field the package does not
declare is not printed; **Download-Size** and **Filename** come from an
index, so neither appears for a version that is merely installed.

By default this is the **candidate**: the version an **install** would
take. That is the best version any configured source offers for an
architecture this machine accepts -- or the version it is pinned to, if
it is pinned -- falling back to the installed one when no source offers
it. The **Status** line appears only when the version in the stanza is
the one on disk, so a candidate newer than what is installed is not
reported as installed.

**-a, --all**

> Print every version, newest first, one stanza each, separated by blank
> lines as in a *Packages* file. A version both installed and offered by
> a source appears once, as the installed one. Builds for architectures
> this machine does not accept are not listed, since no install would
> take them.

Returns exit code 1 if the package is not found.

## list \[options\] \[pattern\]

List packages. With no arguments, all available packages are shown. An
optional glob pattern filters by package name.

A package reads as upgradable when an **upgrade** would move it, which
is the same judgement **show** makes about the candidate: a package
pinned to the version it already has is not upgradable however much
newer the archive is, and a build for an architecture this machine does
not accept does not make anything upgradable.

**--installed**

> Only show installed packages.

**--upgradable**

> Only show packages for which a newer version is available.

## clean \[options\]

Remove all cached package files from the cache directory.

## triggers

Retry trigger scripts whose earlier run failed. A failed trigger is
recorded per package (see **TRIGGERS**) and normally retried at the end
of the next transaction; this command runs the pending scripts on their
own. Exits **0** when every pending script ran clean or none was
pending, **1** when any failed again.

## configure \[options\] \<packages...\>

Run the *postinst* of installed packages again, as **configure**
\<installed-version\> — what **install --reinstall** passes — without
needing their package files. No other script runs and no file is
unpacked, so no trigger fires. Packages are taken in the order given and
by their own names, not by names they provide.

A package left *unpacked* by a failed *postinst* is recorded as
*installed* when the script succeeds now, or as *triggers-pending* if a
trigger it owes is still on record. One that is still installed beside a
package it conflicts with — a superseded package whose removal failed —
is refused, as the install that left it did. A failed *postinst* leaves
the recorded state as it was.

Exits **0** when every *postinst* ran clean, **1** otherwise.

**--keep-going**

> Continue with the next package after one fails. The exit status is
> still **1**.

## owns \[options\] \<path\>

Find which installed package owns a file. Searches the *.list* files in
the info directory for a matching path. Returns exit code 1 if no
package owns the file.

## files \[options\] \<package\>

List files belonging to an installed package. Prints file paths to
stdout. Returns exit code 1 if the package is not installed.

## verify \[options\] \[packages...\]

Check the files of the named packages -- of every installed package when
none is named -- against what was recorded when they were installed:
presence, type, permission bits, owner and group, a symlink's target,
and a regular file's size and SHA-256. One line per difference, naming
the kind, the path, the package and, where it applies, what was recorded
and what was found:

    digest       /usr/bin/foo  (foo)  5891b5…  -> c9c354…
    missing      /usr/lib/libbar.so.1  (libbar)  was regular file

Two kinds are reported without being counted as damage: *conffile*, a
configuration file the administrator has changed, compared against the
hash the conffile record keeps; and *unverifiable*, a regular file whose
record carries no digest because it was installed before digests were
recorded. Owner and group are not checked when **ignore_ownership** is
set.

Exit status is 0 when nothing is damaged, 1 when something is, and 2 on
an error, including a named package that is not installed.

**--ignore-ownership**

> Do not check owner and group for this run.

## print-architecture

Print the configured architectures, one per line. The first architecture
is the native (most preferred) one.

# CONFIGURATION

The configuration file is a simple line-oriented format. Blank lines and
lines starting with **\#** are ignored. Each directive occupies a single
line.

## Source directives

**src/gz** \<name\> \<url\>

> Add a repository that provides a gzip-compressed package list. During
> **aept update**, *Packages.gz* is fetched from *url*, decompressed,
> and stored as *name* in the lists directory.

**src** \<name\> \<url\>

> Add a repository that provides an uncompressed package list. During
> **aept update**, *Packages* is fetched from *url* directly.

## Architecture directive

**arch** \<architecture\>

> Declare a supported architecture. Can be specified multiple times. The
> first **arch** directive sets the native (most preferred)
> architecture. Subsequent entries are accepted at lower priority. If no
> **arch** is configured, only architecture-independent packages are
> considered.

## Options

Options are set with the **option** directive:

> option \<key\> \<value\>

The following keys are recognized:

|                    |                               |                                                                                                                                                                                                                                                                                      |
|:-------------------|:------------------------------|:-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Key**            | **Default**                   | **Description**                                                                                                                                                                                                                                                                      |
| offline_root       | (none)                        | Offline root directory (see **OFFLINE ROOT**)                                                                                                                                                                                                                                        |
| info_dir           | /var/lib/aept/info            | Directory for installed package metadata                                                                                                                                                                                                                                             |
| lists_dir          | /var/lib/aept/lists           | Directory for downloaded package lists                                                                                                                                                                                                                                               |
| status_file        | /var/lib/aept/status          | Path to the installed-packages database                                                                                                                                                                                                                                              |
| cache_dir          | /var/cache/aept               | Directory for downloaded .aeltra files                                                                                                                                                                                                                                               |
| tmp_dir            | /tmp                          | Temporary directory                                                                                                                                                                                                                                                                  |
| lock_file          | /var/lib/aept/lock            | Path to the lock file                                                                                                                                                                                                                                                                |
| usign_keydir       | /etc/aept/usign/trustdb       | Directory containing trusted public keys                                                                                                                                                                                                                                             |
| pin_file           | /var/lib/aept/pinned-packages | Path to the version pins file                                                                                                                                                                                                                                                        |
| marks_file         | /var/lib/aept/marks           | Path to the package marks file                                                                                                                                                                                                                                                       |
| check_signature    | 1                             | Set to 0 to disable signature verification                                                                                                                                                                                                                                           |
| ignore_ownership   | 0                             | Set to 1 when the root is not installed as root: a file that cannot be given to the owner the package names is kept as it is, minus its setuid and setgid bits, instead of failing the install.                                                                                      |
| ssl_client_cert    | (none)                        | Path to a PEM client certificate for HTTPS                                                                                                                                                                                                                                           |
| ssl_client_key     | (none)                        | Path to the corresponding PEM private key                                                                                                                                                                                                                                            |
| allow_downgrade    | 0                             | Set to 1 to allow package downgrades                                                                                                                                                                                                                                                 |
| install_recommends | 0                             | Set to 1 to install a package's **Recommends** along with it, as **apt**(8) does. Off by default: a recommendation is not a requirement, and following it pulls in packages nobody named -- transitively -- which is rarely what a small root wants. **Suggests** is never followed. |
| clean_cache        | 1                             | Set to 0 to make **clean** leave the cache directory alone. For a cache shared with something outside this root -- a build-box target reaches a host-side cache through */.pkg-cache* -- emptying it would discard packages other roots are still using.                             |
| network_timeout    | 120                           | Seconds a single network wait may take before a transfer is abandoned; 0 waits indefinitely. This is an idle timeout, so a slow download runs to completion and only one where nothing arrives at all is cut off. Name resolution is not covered by it.                              |

## Example configuration

    # Repositories
    src/gz base https://repo.example.com/packages/base
    src/gz extra https://repo.example.com/packages/extra

    # Architectures
    arch aarch64
    arch all

    # Options
    option cache_dir /var/cache/aept
    option check_signature 1

# CREDENTIALS

A source that needs authentication gets HTTP basic credentials in one of
two ways. Either its url carries them, as in
*https://user:password@example.org/repo*, or an auth file supplies them.
Credentials in the url take precedence. Either way they reach the
request and nothing else: aept strips them from everything it prints or
stores.

The auth file uses the format of apt's *auth.conf*: **machine**,
**login** and **password** tokens, separated by blanks or newlines, one
**machine** per entry. A token starting with **\#** begins a comment,
except where a value is expected, so a password may start with **\#**; a
value cannot contain blanks.

    # archive.aeltra.eu needs an API token
    machine archive.aeltra.eu login token password aeltra_api_...
    machine example.org/private login alice password s3cret

A **machine** names a host, optionally with a port and a path prefix,
and optionally with an *https://* scheme. It applies to a source whose
url is on that host and port and whose path is the prefix or lies below
it, at a path segment boundary. The default port 443 may be given or
left out on either side. The first matching entry is used.

Credentials from the file are only ever sent over https: an entry never
applies to a plain-http source, and an entry naming another scheme is
ignored. A source keeps the credentials of its own url.

Exactly one auth file is read, the first that exists of:

1.  the file given with **--auth-file**;

2.  inside a build-box target (*/etc/target* exists) and when not
    running as root, *~/RealHome/.aeltra/auth.conf* of the user, where
    *~* is the home directory from the password database rather than
    **\$HOME**;

3.  */etc/aept/auth.conf*.

The last two are resolved under the offline root. A file other users can
read is warned about; the file should be readable by its owner only.
With **-v**, **aept update** names the auth file each source's
credentials came from. Malformed entries are reported by file and line,
never by content.

# OFFLINE ROOT

When an offline root is set (via **--offline-root** or the
**offline_root** config option), the configuration file is read from
*\<dir\>/etc/aept/aept.conf* (unless **--conf** is given explicitly) and
all state directories (lists, cache, info, status, tmp, lock, marks,
pinned-packages) are automatically prefixed with the offline root path.

File ownership is restored as the package records it, and a failure to
do so is an error unless **ignore_ownership** is set: a root assembled
by an unprivileged user, or by root inside a user namespace that does
not map the owner a package names, sets that option and keeps such files
as they are, minus their setuid and setgid bits. The recorded owner is
always the one on disk.

The exception is **--cache-dir** on the command line (or
**AEPT_CACHE_DIR** in the environment): an override given there is used
verbatim, as a host path, and skips the offline-root prefixing that
**option cache_dir** in the config file would receive. **--auth-file**
is literal in the same way, while the auth files aept looks up itself
are found under the offline root. See the "CLI is literal" note on
**--cache-dir** under **GLOBAL OPTIONS**.

Prefixing *tmp_dir* is required, not merely tidy: control archives are
unpacked into it and their maintainer scripts are then run after
chroot()ing into the offline root, so a temporary directory outside the
root would be unreachable by the script interpreter. The directory is
created if it does not exist yet. The signature trust directory
(*usign_keydir*) is **not** prefixed — signature verification always
uses the host's trusted keys.

Maintainer scripts are executed inside the offline root using
**unshare**(2) with **CLONE_NEWUSER** to set up a user namespace. UID
and GID mappings are written to */proc/self/uid_map* and
*/proc/self/gid_map* so that the current user appears as root inside the
namespace. The script then chroots into the offline root directory.

A chroot alone does not keep a script inside the offline root, so
**aept** confines it further before running it. In every offline root it
closes the directory file descriptors it inherited: one would still lead
to the host's tree after the chroot. Run unprivileged, it also drops
**CAP_SYS_CHROOT** and **CAP_SYS_ADMIN** from the script's bounding set,
so that the script, root in its user namespace, can neither chroot out
of the offline root nor create namespaces of its own. Run as real root,
**aept** leaves the capabilities alone: real root is not held by a
chroot anyway.

This allows non-root users to build root filesystems or install packages
into an alternate directory tree. This functionality is required by the
build-box tool.

# BUILD-BOX TARGETS

A root is a build-box target if the file */etc/target* exists in it,
under the offline root when one is set. The build-box tool writes that
file when it creates a target; **aept** only tests that it is there and
does not read it. Whoever creates the file in another root makes that
root a build-box target as far as **aept** is concerned.

Three things differ in such a root, and nothing else:

1.  **clean** says nothing when **clean_cache** is 0. Elsewhere it
    reports that cache cleaning is disabled and names the directory it
    keeps. In a target the kept cache is the arrangement working as
    intended, since the cache is shared with the host. No file is kept
    or removed that would not be otherwise.

2.  A user who is not root gets source credentials from
    *~/RealHome/.aeltra/auth.conf* if that file exists, see
    **CREDENTIALS**. build-box makes the user's own home directory
    available at *~/RealHome*, so the credentials stay outside the
    target. In a root without that file the lookup goes on to
    */etc/aept/auth.conf*, as it does everywhere else.

3.  The C library comes in two variants: the clean package, such as
    *musl-libc*, and one for build-box targets, such as
    *musl-libc-bbox*, which provides the clean name, conflicts with and
    replaces the clean package and ships the same files. From the
    repositories a target takes the variant and any other root the clean
    package; the other one does not exist for the solver, whatever asks
    for it. **install** of the clean name gives the one that belongs in
    the root, and replaces the other one if it is installed. **install**
    of the variant's name outside a target is refused. A package file
    given on the command line goes in as it is, of either kind; it stays
    through **upgrade**, and **verify** says so. On a target whose
    repositories have no variant of a version, the clean package of that
    version is taken, so that repositories from before the variants keep
    working.

# MAINTAINER SCRIPTS

A maintainer script is run by the interpreter named in its first line,
read as the kernel reads it: the path after **\#!**, and whatever
follows the path as a single argument. A script without such a line is
run by */bin/sh*. **aept** starts the interpreter itself and passes it
the script, so the script needs neither execute permission nor a
filesystem that allows execution; a *preinst* is run from *tmp_dir*,
which may be mounted *noexec*. The same holds for trigger scripts.

Maintainer scripts receive Debian-style arguments indicating the action
being performed:

**preinst** install  
**postinst** configure

> Fresh installation.

**preinst** upgrade \<old-version\>  
**postinst** configure \<old-version\>

> Upgrade from *old-version*.

**postinst** configure \<installed-version\>

> The installed version configured again, by **install --reinstall** or
> **configure**.

**prerm** remove  
**postrm** remove

> Pure removal.

**prerm** upgrade \<new-version\>  
**postrm** upgrade \<new-version\>

> Removal of old version during upgrade to *new-version*.

# TRIGGERS

Triggers allow a package to run a script when other packages install or
remove files in directories of interest. A common use case is rebuilding
a cache or index after any package places files into a particular
directory.

## Declaring trigger interest

A package declares trigger interest by shipping a *triggers* file in its
control archive. Each line names a directory pattern:

    /usr/lib/modules
    /usr/share/icons/*

Patterns are matched with **fnmatch**(3) using **FNM_PATHNAME**. The
wildcards **\***, **?**, and **\[...\]** are supported.

A pattern may be prefixed with **+** to mark it as modify-only:

    +/usr/share/mime/packages

A modify-only pattern fires the trigger only when a file in the matching
directory was actually installed or removed during the transaction.
Without the prefix, the trigger also fires for freshly installed
packages whose concrete (non-glob) patterns match an existing directory
on disk, even if no file in that directory changed.

## Trigger script

The package must also ship a *trigger* file in its control archive. This
is a script (run by the interpreter its first line names, see
**MAINTAINER SCRIPTS**) that receives the matched directory paths as
positional arguments:

    #!/bin/sh
    for dir in "$@"; do
        update-icon-caches "$dir"
    done

## Execution order

Triggers are deferred: they do not run during individual package
operations. Instead, all directories touched by installs, upgrades, and
removals are collected throughout the transaction. After every package
operation has completed (including maintainer scripts), **aept** matches
the collected directories against the declared trigger interests and
runs each matching trigger script once.

A failing trigger script does not undo or fail the transaction: the
packages are already installed or removed, and the status database
already records that truthfully. Instead the failure is persisted -- the
directories the script was called with are written to
*pkg.triggers-pending* in the info directory **before** the script runs
(so a crash leaves the same record a failure does), and the package's
status is set to *triggers-pending*. The record is retried, merged with
any newly touched directories, at the end of every following transaction
and by **aept triggers**; it is removed when the script succeeds, and
the status returns to *installed*. The transaction's exit status is
**2** in this case (see **EXIT STATUS**).

## Trigger interests

Trigger interests are read directly from the *pkg.triggers* files in the
info directory at the end of each transaction; there is no aggregated
index file on disk.

The index is an implementation detail and should not be edited by hand.

# PACKAGE FORMAT

Aeltra packages (.aeltra) use the same structure as Debian binary
packages: an AR archive containing a *control.tar* and a *data.tar*
member, each with a compression suffix (.gz, .xz, .bz2, .lz4, or .zst).
The control archive holds package metadata and maintainer scripts; the
data archive holds the installable file tree.

Because the format is compatible, standard Debian tools can be used to
inspect packages:

    dpkg -c package.aeltra   # list data archive contents
    dpkg -I package.aeltra   # show control information

# FILES

*/etc/aept/aept.conf*

> Default configuration file.

*/etc/aept/usign/trustdb/*

> Default directory for trusted usign public keys.

*/etc/aept/auth.conf*

> Source credentials. See **CREDENTIALS**.

*~/RealHome/.aeltra/auth.conf*

> Source credentials inside a build-box target, read instead of
> */etc/aept/auth.conf* when present. See **CREDENTIALS**.

*/var/lib/aept/status*

> Installed-packages database (Debian control file format).

*/var/lib/aept/info/*

> Per-package metadata directory. For each installed package *pkg*, the
> following files may exist:
>
> - *pkg.control* — control metadata
>
> - *pkg.list* — the files the package installed, one per line: path,
>   mode, uid, gid, size, sha256 and, for a symlink, its target, tab
>   separated; size and sha256 are recorded for regular files and are
>   "-" otherwise. The digest is the one the package shipped in its
>   *sha256sums*, or the digest of what was written when it shipped
>   none.
>
> - *pkg.conffiles* — conffile paths and MD5 checksums
>
> - *pkg.preinst*, *pkg.postinst*, *pkg.prerm*, *pkg.postrm* —
>   maintainer scripts
>
> - *pkg.triggers* — trigger interest declarations (directory patterns)
>
> - *pkg.trigger* — trigger script
>
> - *pkg.triggers-pending* — directories owed to a trigger script whose
>   last run failed; retried on the next transaction or by **aept
>   triggers**

*/var/lib/aept/lists/*

> Downloaded package lists, one file per source.

*/var/lib/aept/marks*

> The mark each package carries, one *name mark* line per package that
> is **auto** or **protected**; a package with no line is manual. Read
> by **autoremove** for its candidates and by every transaction for what
> may not be removed. Managed by the **mark** command.

*/var/lib/aept/pinned-packages*

> Version pins, one *name version* pair per line. Pinned packages are
> held back during **upgrade**. Managed by the **pin** and **unpin**
> commands.

*/var/cache/aept/*

> Downloaded .aeltra package files.

*/var/lib/aept/lock*

> Lock file to prevent concurrent operations.

# EXIT STATUS

**0** on success, **1** on error. **2** when the transaction itself
succeeded but one or more trigger scripts failed -- the failure is
recorded and retried on the next transaction or by **aept triggers**.
When **aept** is terminated by a signal (such as **SIGINT** from
Ctrl-C), it re-raises the signal under the default disposition so the
parent process sees the conventional **128+N** exit status.

# AUTHORS

Tobias Koch
