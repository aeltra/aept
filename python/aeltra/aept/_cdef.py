# CFFI C declarations mirroring include/aept/aept.h
#
# Keep in sync with the public API header.  No preprocessor directives,
# no compiler attributes -- only plain C declarations that CFFI can parse.

CDEF = """\
/* --- Opaque context handle ----------------------------------------------- */

typedef struct aept_ctx aept_ctx_t;

/* --- Lifecycle ----------------------------------------------------------- */

aept_ctx_t *aept_init(void);
void aept_cleanup(aept_ctx_t *ctx);

/* --- Configuration ------------------------------------------------------- */

int  aept_load_config(aept_ctx_t *ctx, const char *path);
int  aept_set_offline_root(aept_ctx_t *ctx, const char *path);
int  aept_set_cache_dir(aept_ctx_t *ctx, const char *path);
int  aept_set_auth_file(aept_ctx_t *ctx, const char *path);
void aept_set_verbosity(aept_ctx_t *ctx, int level);
void aept_set_network_timeout(aept_ctx_t *ctx, int seconds);

/* --- Error reporting ------------------------------------------------------ */

enum {
    AEPT_ERR_NONE,
    AEPT_ERR_GENERAL,
    AEPT_ERR_TIMEOUT,
    AEPT_ERR_TRIGGER,
    AEPT_ERR_NOMEM,
};

int  aept_last_error(aept_ctx_t *ctx);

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
    AEPT_FLAG_IGNORE_OWNERSHIP,
};

void aept_set_flag(aept_ctx_t *ctx, int flag, int value);
int  aept_get_flag(aept_ctx_t *ctx, int flag);

/* --- Callbacks ----------------------------------------------------------- */

enum {
    AEPT_LOG_ERROR   = 0,
    AEPT_LOG_WARNING = 1,
    AEPT_LOG_INFO    = 2,
    AEPT_LOG_DEBUG   = 3,
};

typedef void (*aept_log_fn)(int level, const char *msg, void *userdata);
void aept_set_log_fn(aept_ctx_t *ctx, aept_log_fn fn, void *userdata);

typedef struct aept_transaction {
    const char **install;   int n_install;
    const char **upgrade;   int n_upgrade;
    const char **reinstall; int n_reinstall;
    const char **remove;    int n_remove;
} aept_transaction_t;

typedef void (*aept_display_fn)(const aept_transaction_t *txn, void *userdata);
void aept_set_display_fn(aept_ctx_t *ctx, aept_display_fn fn, void *userdata);

typedef int (*aept_confirm_fn)(void *userdata);
void aept_set_confirm_fn(aept_ctx_t *ctx, aept_confirm_fn fn, void *userdata);

/* --- Cancellation -------------------------------------------------------- */

void aept_cancel(aept_ctx_t *ctx);

/* --- Mutating operations ------------------------------------------------- */

int aept_update(aept_ctx_t *ctx);
int aept_install(aept_ctx_t *ctx, const char **names, int name_count,
                 const char **local_paths, int local_count);
int aept_upgrade(aept_ctx_t *ctx);
int aept_remove(aept_ctx_t *ctx, const char **names, int count);
int aept_autoremove(aept_ctx_t *ctx);
int aept_clean(aept_ctx_t *ctx);
int aept_triggers(aept_ctx_t *ctx);
int aept_configure(aept_ctx_t *ctx, const char **names, int count);

int aept_pin(aept_ctx_t *ctx, const char **specs, int count);
int aept_unpin(aept_ctx_t *ctx, const char **names, int count);
int aept_mark_auto(aept_ctx_t *ctx, const char **names, int count);
int aept_mark_manual(aept_ctx_t *ctx, const char **names, int count);
int aept_mark_manual_all(aept_ctx_t *ctx);
int aept_mark_protected(aept_ctx_t *ctx, const char **names, int count);

/* --- Query: list --------------------------------------------------------- */

typedef struct {
    char *name;
    char *version;
    char *summary;
    int   installed;
    int   upgradable;
} aept_pkg_entry_t;

typedef struct {
    aept_pkg_entry_t *entries;
    int count;
} aept_pkg_list_t;

int  aept_list(aept_ctx_t *ctx, const char *pattern,
               int filter_installed, int filter_upgradable,
               aept_pkg_list_t *out);
void aept_pkg_list_free(aept_pkg_list_t *list);

/* --- Query: show --------------------------------------------------------- */

typedef struct {
    char *name;
    char *version;
    char *architecture;
    char *section;
    char *source;
    char *maintainer;
    unsigned long long installed_size;
    unsigned long long download_size;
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
    int   is_installed;
} aept_pkg_info_t;

typedef struct {
    aept_pkg_info_t *entries;
    int count;
} aept_pkg_info_list_t;

int  aept_show(aept_ctx_t *ctx, const char *name, aept_pkg_info_t *out);
void aept_pkg_info_free(aept_pkg_info_t *info);
int  aept_show_all(aept_ctx_t *ctx, const char *name, aept_pkg_info_list_t *out);
void aept_pkg_info_list_free(aept_pkg_info_list_t *list);

/* --- Query: files / owns / architectures --------------------------------- */

int aept_files(aept_ctx_t *ctx, const char *name,
               char ***paths_out, int *count_out);

int aept_owns(aept_ctx_t *ctx, const char *path,
              char ***owners_out, int *count_out);

int aept_architectures(aept_ctx_t *ctx, char ***archs_out, int *count_out);

/* --- Query: verify ------------------------------------------------------- */

enum {
    AEPT_VERIFY_MISSING,
    AEPT_VERIFY_TYPE,
    AEPT_VERIFY_MODE,
    AEPT_VERIFY_OWNER,
    AEPT_VERIFY_LINK,
    AEPT_VERIFY_SIZE,
    AEPT_VERIFY_DIGEST,
    AEPT_VERIFY_CONFFILE,
    AEPT_VERIFY_UNVERIFIABLE,
};

typedef struct {
    char *package;
    char *path;
    int   kind;
    char *expected;
    char *found;
} aept_verify_entry_t;

typedef struct {
    aept_verify_entry_t *entries;
    int count;
    int alloc;
} aept_verify_list_t;

int  aept_verify(aept_ctx_t *ctx, const char **names, int count,
                 aept_verify_list_t *out);
void aept_verify_list_free(aept_verify_list_t *list);
"""

LIBC_CDEF = """\
void free(void *ptr);
"""
