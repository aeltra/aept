/* aept.h - public API for libaept
 *
 * Copyright (C) 2026 Tobias Koch
 * SPDX-License-Identifier: MIT
 */

#ifndef AEPT_H_7BF97F
#define AEPT_H_7BF97F

/* --- Visibility ---------------------------------------------------------- */

/* libaept is compiled with -fvisibility=hidden, so nothing leaves the
 * shared object unless it is marked AEPT_API.  The ABI is therefore
 * what these markings say it is, rather than whatever happened to be
 * named aept_* -- which used to export 139 symbols for a header that
 * declares 29.
 *
 * Everything in this header is exported.  Three utilities outside it
 * are too, because a C caller linking against libaept needs them and
 * the aept CLI is exactly that caller: aept_log() (backing the
 * aept_log_*() macros in msg.h) and aept_malloc()/aept_asprintf() from
 * util.h.  Nothing else is: the library's own modules call each other
 * through the unmarked headers in include/aept/.
 *
 * Tests reaching internals link the static archive (-static in
 * tests/Makefile.am), where hidden visibility does not apply. */
#ifndef AEPT_API
#if defined(__GNUC__) || defined(__clang__)
#define AEPT_API __attribute__((visibility("default")))
#else
#define AEPT_API
#endif
#endif

/* --- Opaque context handle ----------------------------------------------- */

/* An aept_ctx_t is not thread-safe: all calls on a given context must be
 * serialized by the caller.  aept_cancel() is the sole exception (safe to
 * call from any thread or signal handler).  Different threads may operate
 * on independent contexts concurrently (e.g. different offline roots). */
typedef struct aept_ctx aept_ctx_t;

/* --- Lifecycle ----------------------------------------------------------- */

AEPT_API aept_ctx_t *aept_init(void);
AEPT_API void aept_cleanup(aept_ctx_t *ctx);

/* --- Configuration ------------------------------------------------------- */

AEPT_API int aept_load_config(aept_ctx_t *ctx, const char *path);
/* 0, or -1 when the copy could not be allocated -- the only failure,
 * and the reason these two setters return a value where the others do
 * not.  The previous value is kept on failure, not cleared. */
AEPT_API int aept_set_offline_root(aept_ctx_t *ctx, const char *path);
AEPT_API void aept_set_verbosity(aept_ctx_t *ctx, int level);

/*
 * Override the cache directory verbatim, replacing whatever the config
 * file (or its default) specified.  Unlike the *option cache_dir*
 * directive in the config file, the value passed here is *not*
 * prefixed with the offline root -- this is the "CLI is literal" rule:
 * paths that come from the caller are host-absolute, paths that come
 * from a config file living inside a target are relative to that
 * target.  Pass NULL to clear a prior override.
 */
AEPT_API int aept_set_cache_dir(aept_ctx_t *ctx, const char *path);

/*
 * Read source credentials from this auth.conf instead of looking one up.
 * Like aept_set_cache_dir(), the path is a host path and is not
 * prefixed with the offline root.  Without one, the first that exists
 * of <home>/RealHome/.aeltra/auth.conf (inside a build-box target, when
 * not running as root) and /etc/aept/auth.conf is read, both under the
 * offline root.  Only https sources whose url carries no credentials
 * take any from the file.  Pass NULL to return to the lookup.
 *
 * Takes effect when the config is loaded, or at once if it already is.
 * Returns 0, or -1 when the file was applied at once and cannot be
 * read, or the copy could not be allocated; a file that cannot be read
 * makes the next aept_load_config() fail in the same way.
 */
AEPT_API int aept_set_auth_file(aept_ctx_t *ctx, const char *path);

/*
 * Seconds a single network wait may take before the transfer is
 * abandoned; 0 waits indefinitely.  Defaults to 120, and to whatever
 * `option network_timeout` says once a config file is loaded.
 *
 * This is an idle timeout: the clock restarts whenever the peer sends
 * something, so a slow transfer runs to completion and only a silent
 * one is cut off.  It exists so that an embedding application gets
 * control back from a peer that stops responding without having to
 * arrange a signal, which would act on the whole process rather than on
 * this call.  A cut-off call reports AEPT_ERR_TIMEOUT.
 *
 * Name resolution is not covered: getaddrinfo(3) cannot be interrupted
 * or bounded from here, and is limited only by the resolver's own
 * configuration.
 */
AEPT_API void aept_set_network_timeout(aept_ctx_t *ctx, int seconds);

/* --- Error reporting ----------------------------------------------------- */

enum {
    AEPT_ERR_NONE = 0,
    /* A download failed and there is nothing to be gained by trying
     * again this instant: the peer refused, the body was short, the
     * name did not resolve -- or an update lost one or more sources for
     * any mix of reasons, the detail being in the log.  Despite the
     * name this is not a catch-all: a failure with no more specific
     * classification leaves AEPT_ERR_NONE, because "it failed" is
     * already what the non-zero return said. */
    AEPT_ERR_GENERAL,
    /* A transfer gave up waiting, and the operation stopped there.  The
     * one an embedding application is likely to retry rather than
     * report.  Only reported by operations that abort at the first
     * failed download -- install, upgrade, remove -- so that it always
     * means "this is why we stopped, just now"; an update, which carries
     * on past a failed source, reports AEPT_ERR_GENERAL instead. */
    AEPT_ERR_TIMEOUT,
    /* The operation succeeded, but one or more trigger scripts
     * failed.  The failure is recorded in the status area and retried
     * on the next transaction or by aept_triggers(); reported here
     * because the call itself returns 0 -- the transaction's own work
     * is complete and pretending otherwise would be the lie. */
    AEPT_ERR_TRIGGER,
    /* An allocation failed.  The call changed nothing observable, but
     * does not recover what it had already taken: libaept unwinds to
     * the entry point rather than ending the process. */
    AEPT_ERR_NOMEM,
};

/*
 * Which specific condition the most recent call on this context ran
 * into, or AEPT_ERR_NONE for a call that hit none of them.
 *
 * This is not a general "why did it fail": a call that returns non-zero
 * has already said it failed, and for most failures there is nothing to
 * add.  What the field distinguishes are the conditions a caller may
 * want to act on differently -- a timeout worth retrying, a trigger
 * owed after a transaction that otherwise succeeded, an allocation that
 * could not be met.  AEPT_ERR_NONE beside a non-zero return means the
 * call failed for a reason with no such classification, not that it
 * succeeded.
 *
 * Cleared when the call is entered, so what it holds is always about
 * that call and never left over from an earlier one.
 */
AEPT_API int aept_last_error(aept_ctx_t *ctx);

/* --- Flags --------------------------------------------------------------- */

enum {
    AEPT_FLAG_FORCE_DEPENDS,
    AEPT_FLAG_DOWNLOAD_ONLY,
    AEPT_FLAG_NOACTION,
    AEPT_FLAG_ALLOW_DOWNGRADE,
    AEPT_FLAG_REINSTALL,
    AEPT_FLAG_NO_CACHE,
    AEPT_FLAG_FORCE_CONFNEW,
    AEPT_FLAG_FORCE_CONFOLD,
    AEPT_FLAG_PURGE,
    AEPT_FLAG_NON_INTERACTIVE,
    AEPT_FLAG_CHECK_SIGNATURE,
    /* Ownership is restored where it can be and its failure is not an
     * error: for a root assembled by an unprivileged user, or by root
     * inside a user namespace that does not map every owner a package
     * names.  A file that could not be given to its owner loses its
     * setuid and setgid bits.  The recorded owner is the one on disk. */
    AEPT_FLAG_IGNORE_OWNERSHIP,
    AEPT_FLAG_KEEP_GOING,
};

AEPT_API void aept_set_flag(aept_ctx_t *ctx, int flag, int value);
AEPT_API int aept_get_flag(aept_ctx_t *ctx, int flag);

/* --- Callbacks ----------------------------------------------------------- */

enum {
    AEPT_LOG_ERROR = 0,
    AEPT_LOG_WARNING = 1,
    AEPT_LOG_INFO = 2,
    AEPT_LOG_DEBUG = 3,
};

typedef void (*aept_log_fn)(int level, const char *msg, void *userdata);
AEPT_API void aept_set_log_fn(aept_ctx_t *ctx, aept_log_fn fn, void *userdata);

typedef struct aept_transaction {
    const char **install;
    int n_install;
    const char **upgrade;
    int n_upgrade;
    const char **reinstall;
    int n_reinstall;
    const char **remove;
    int n_remove;
} aept_transaction_t;

typedef void (*aept_display_fn)(const aept_transaction_t *txn, void *userdata);
AEPT_API void aept_set_display_fn(aept_ctx_t *ctx, aept_display_fn fn, void *userdata);

/* Return non-zero to proceed, 0 to abort. */
typedef int (*aept_confirm_fn)(void *userdata);
AEPT_API void aept_set_confirm_fn(aept_ctx_t *ctx, aept_confirm_fn fn, void *userdata);

/* --- Cancellation -------------------------------------------------------- */

AEPT_API void aept_cancel(aept_ctx_t *ctx);

/* --- Mutating operations ------------------------------------------------- */

AEPT_API int aept_update(aept_ctx_t *ctx);
AEPT_API int aept_install(aept_ctx_t *ctx, const char **names, int name_count,
                          const char **local_paths, int local_count);
AEPT_API int aept_upgrade(aept_ctx_t *ctx);
AEPT_API int aept_remove(aept_ctx_t *ctx, const char **names, int count);
AEPT_API int aept_autoremove(aept_ctx_t *ctx);
AEPT_API int aept_clean(aept_ctx_t *ctx);

/* Retry trigger scripts whose earlier run failed (recorded per package
 * as {info_dir}/{name}.triggers-pending).  Returns 0 when every
 * pending trigger ran clean or none was pending, -1 when any failed
 * again -- for this call the trigger IS the operation. */
AEPT_API int aept_triggers(aept_ctx_t *ctx);

/* Run the postinst of installed packages again, as "configure
 * <installed version>" -- what a reinstall passes, without needing the
 * package file.  A package left unpacked by a failed postinst is
 * recorded installed when the script succeeds now; one that is still
 * beside a package it conflicts with is refused.  Packages are taken
 * in the order given, and the first failure ends the call unless
 * AEPT_FLAG_KEEP_GOING is set.  Returns 0 when every postinst ran
 * clean, -1 otherwise. */
AEPT_API int aept_configure(aept_ctx_t *ctx, const char **names, int count);

AEPT_API int aept_pin(aept_ctx_t *ctx, const char **specs, int count);
AEPT_API int aept_unpin(aept_ctx_t *ctx, const char **names, int count);
/* The three marks an installed package can carry, one at a time.
 * auto: installed to satisfy a dependency, autoremove may take it.
 * manual: asked for, kept until removed.  protected: may not be
 * removed at all -- not by name, not to satisfy a conflict, not by an
 * upgrade -- until marked manual again.  A name not installed is
 * skipped; a name explicitly installed later keeps its protection. */
AEPT_API int aept_mark_auto(aept_ctx_t *ctx, const char **names, int count);
AEPT_API int aept_mark_manual(aept_ctx_t *ctx, const char **names, int count);
AEPT_API int aept_mark_manual_all(aept_ctx_t *ctx);
AEPT_API int aept_mark_protected(aept_ctx_t *ctx, const char **names, int count);

/* --- Query: list --------------------------------------------------------- */

typedef struct {
    char *name;
    char *version;
    char *summary;
    int installed;
    int upgradable;
} aept_pkg_entry_t;

typedef struct {
    aept_pkg_entry_t *entries;
    int count;
} aept_pkg_list_t;

AEPT_API int aept_list(aept_ctx_t *ctx, const char *pattern, int filter_installed,
                       int filter_upgradable, aept_pkg_list_t *out);
AEPT_API void aept_pkg_list_free(aept_pkg_list_t *list);

/* --- Query: show --------------------------------------------------------- */

typedef struct {
    char *name;
    char *version;
    char *architecture;
    char *section;
    char *source; /* the source package this was built from */
    char *maintainer;
    unsigned long long installed_size; /* bytes; the control file's kB * 1024 */
    unsigned long long download_size;  /* bytes, as the index's Size: says */
    char *depends;
    char *pre_depends;
    char *recommends;
    char *suggests;
    char *provides;
    char *conflicts;
    char *replaces;
    char *homepage;
    char *filename;
    char *summary;
    char *description;
    /* Whether THIS version is the one on disk -- not whether the package
     * is installed.  aept_show() answers with the candidate, which is
     * commonly a newer version than the installed one. */
    int is_installed;
} aept_pkg_info_t;

typedef struct {
    aept_pkg_info_t *entries;
    int count;
} aept_pkg_info_list_t;

/* The candidate: the best version any source offers, or the installed
 * one when no source offers it.  Returns 0, 1 if not found, -1 on error. */
AEPT_API int aept_show(aept_ctx_t *ctx, const char *name, aept_pkg_info_t *out);
AEPT_API void aept_pkg_info_free(aept_pkg_info_t *info);

/* Every version, newest first: what is installed and what each source
 * offers.  A version both installed and offered appears once, as the
 * installed one.  Returns 0, 1 if not found, -1 on error. */
AEPT_API int aept_show_all(aept_ctx_t *ctx, const char *name, aept_pkg_info_list_t *out);
AEPT_API void aept_pkg_info_list_free(aept_pkg_info_list_t *list);

/* --- Query: files / owns / architectures --------------------------------- */

/* Returns 0 on success, 1 if not found, -1 on error. */
AEPT_API int aept_files(aept_ctx_t *ctx, const char *name, char ***paths_out, int *count_out);

/* Returns 0 on success, 1 if not found, -1 on error. */
AEPT_API int aept_owns(aept_ctx_t *ctx, const char *path, char ***owners_out, int *count_out);

AEPT_API int aept_architectures(aept_ctx_t *ctx, char ***archs_out, int *count_out);

/* --- Query: verify ------------------------------------------------------- */

/* How a file on disk differs from what its package recorded.  The
 * first seven are damage; the last two are not: a conffile is the
 * admin's to change, and a file with no digest recorded (a list
 * written before digests were) cannot be checked, only listed. */
enum {
    AEPT_VERIFY_MISSING,      /* nothing at the path */
    AEPT_VERIFY_TYPE,         /* a directory where a file was, or the like */
    AEPT_VERIFY_MODE,         /* permission bits differ */
    AEPT_VERIFY_OWNER,        /* uid or gid differ (not with ignore_ownership) */
    AEPT_VERIFY_LINK,         /* a symlink points elsewhere */
    AEPT_VERIFY_SIZE,         /* a regular file's size differs */
    AEPT_VERIFY_DIGEST,       /* same size, different content */
    AEPT_VERIFY_CONFFILE,     /* a conffile the admin has changed */
    AEPT_VERIFY_UNVERIFIABLE, /* no digest recorded for the file */
};

typedef struct {
    char *package;
    char *path;     /* absolute within the root, "/usr/bin/foo" */
    int kind;       /* AEPT_VERIFY_* */
    char *expected; /* what was recorded, or NULL */
    char *found;    /* what is there, or NULL */
} aept_verify_entry_t;

typedef struct {
    aept_verify_entry_t *entries;
    int count;
    int alloc;
} aept_verify_list_t;

/* Check the named packages -- every installed package when count is
 * 0 -- and fill `out` with one entry per discrepancy.  Returns 0 when
 * every package was checked, whatever was found; 1 when a named
 * package is not installed; -1 on error.  The caller frees `out` with
 * aept_verify_list_free() in every case. */
AEPT_API int aept_verify(aept_ctx_t *ctx, const char **names, int count, aept_verify_list_t *out);
AEPT_API void aept_verify_list_free(aept_verify_list_t *list);

#endif
