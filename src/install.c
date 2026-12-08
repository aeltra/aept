/* install.c - install/upgrade orchestration
 *
 * Copyright (C) 2026 Tobias Koch
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <solv/pool.h>
#include <solv/repo.h>
#include <solv/solvable.h>
#include <solv/transaction.h>

#include "aept/aept.h"
#include "aept/internal.h"
#include "aept/listfile.h"
#include "aept/archive.h"
#include "aept/clash.h"
#include "aept/conffile.h"
#include "aept/deb.h"
#include "aept/config.h"
#include "aept/download.h"
#include "aept/index.h"
#include "aept/msg.h"
#include "aept/owner_index.h"
#include "aept/pin.h"
#include "aept/remove.h"
#include "aept/script.h"
#include "aept/solver.h"
#include "aept/status.h"
#include "aept/sums.h"
#include "aept/trigger.h"
#include "aept/install.h"
#include "aept/util.h"

static int load_repos(struct aept_ctx *ctx)
{
    int i;

    for (i = 0; i < ctx->config.nsources; i++) {
        char *list_path = NULL;
        FILE *fp;

        aept_asprintf(&list_path, "%s/%s", ctx->config.lists_dir, ctx->config.sources[i].name);

        fp = fopen(list_path, "r");
        if (!fp) {
            aept_log_error("cannot open package list '%s': %s\n"
                           "  (have you run 'aept update'?)",
                           list_path, strerror(errno));
            free(list_path);
            return -1;
        }

        if (aept_index_check_expiry(list_path, ctx->config.sources[i].name,
                                    ctx->config.check_index_expiry) < 0) {
            fclose(fp);
            free(list_path);
            return -1;
        }

        int r = aept_solver_load_repo(ctx, ctx->config.sources[i].name, fp, i);
        fclose(fp);
        free(list_path);

        if (r < 0)
            return -1;
    }

    return 0;
}

/* The installed package of that name -- its own name, not one it
 * provides -- or NULL. */
static Solvable *find_installed(Pool *pool, const char *name)
{
    Repo *installed = pool->installed;
    Id p;
    Solvable *s;

    if (!installed)
        return NULL;

    FOR_REPO_SOLVABLES(installed, p, s)
    {
        if (strcmp(pool_id2str(pool, s->name), name) == 0)
            return s;
    }

    return NULL;
}

/* Look up the installed version of a package by name.
 * Returns a pool string pointer (valid until aept_solver_fini), or NULL. */
static const char *installed_version(Pool *pool, const char *name)
{
    Solvable *s = find_installed(pool, name);

    return s ? pool_id2str(pool, s->evr) : NULL;
}

/*
 * Whether an INSTALL-class step puts a package of the installed version
 * in place of the installed one.  libsolv has two types for that: a
 * reinstall, where the two are identical, and a change, where the
 * metadata differs -- a rebuild that kept its version but gained a
 * dependency.  To aept both are a reinstall.  Testing for REINSTALL
 * alone unpacked a change as a fresh install: the old file list was
 * never read, and whatever the new build dropped stayed on disk, owned
 * by no package.  The old package's step of either comes back as
 * IGNORE under SHOW_ACTIVE, so only this side needs telling apart.
 */
static int is_reinstall_type(int type)
{
    return type == SOLVER_TRANSACTION_REINSTALL || type == SOLVER_TRANSACTION_CHANGE;
}

/* Check whether name was covered by an INSTALL step in the transaction. */
static int name_in_transaction(const char *name, Transaction *trans, Pool *pool)
{
    int i;

    for (i = 0; i < trans->steps.count; i++) {
        Id p = trans->steps.elements[i];
        int type = transaction_type(trans, p,
                                    SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL);

        if ((type & 0xf0) != SOLVER_TRANSACTION_INSTALL)
            continue;

        Solvable *s = pool_id2solvable(pool, p);
        if (strcmp(pool_id2str(pool, s->name), name) == 0)
            return 1;
    }

    return 0;
}

static int display_transaction(struct aept_ctx *ctx, Transaction *trans, Pool *pool,
                               const char **ri_names, int ri_count, int user_count)
{
    int i;
    int n_install = 0;
    int n_upgrade = 0;
    int n_erase = 0;
    int n_reinstall = 0;
    int total;

    if ((!trans || trans->steps.count == 0) && ri_count == 0) {
        aept_log_info("nothing to do");
        return 1;
    }

    total = (trans ? trans->steps.count : 0) + ri_count;
    const char **install_names = aept_malloc(total * sizeof(char *));
    const char **upgrade_names = aept_malloc(total * sizeof(char *));
    const char **erase_names = aept_malloc(total * sizeof(char *));
    const char **reinstall_names = aept_malloc(total * sizeof(char *));

    if (trans) {
        for (i = 0; i < trans->steps.count; i++) {
            Id p = trans->steps.elements[i];
            int type = transaction_type(
                trans, p, SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL);

            Solvable *s = pool_id2solvable(pool, p);
            const char *name = pool_id2str(pool, s->name);

            if (is_reinstall_type(type)) {
                reinstall_names[n_reinstall++] = name;
            } else if (type == SOLVER_TRANSACTION_UPGRADE || type == SOLVER_TRANSACTION_DOWNGRADE) {
                upgrade_names[n_upgrade++] = name;
            } else if ((type & 0xf0) == SOLVER_TRANSACTION_INSTALL) {
                install_names[n_install++] = name;
            } else if (type == SOLVER_TRANSACTION_UPGRADED ||
                       type == SOLVER_TRANSACTION_DOWNGRADED ||
                       type == SOLVER_TRANSACTION_REINSTALLED) {
                /* old version being replaced — skip */
            } else if ((type & 0xf0) == SOLVER_TRANSACTION_ERASE) {
                erase_names[n_erase++] = name;
            }
        }
    }

    for (i = 0; i < ri_count; i++) {
        Id avail = aept_solver_find_available(ctx->solver, ri_names[i]);
        if (!avail)
            continue;

        Solvable *s = pool_id2solvable(pool, avail);
        const char *pkg_name = pool_id2str(pool, s->name);

        if (trans && name_in_transaction(pkg_name, trans, pool))
            continue;

        const char *ver = installed_version(pool, pkg_name);
        if (!ver)
            continue;

        reinstall_names[n_reinstall++] = pkg_name;
    }

    aept_transaction_t txn = {
        .install = install_names,
        .n_install = n_install,
        .upgrade = upgrade_names,
        .n_upgrade = n_upgrade,
        .reinstall = reinstall_names,
        .n_reinstall = n_reinstall,
        .remove = erase_names,
        .n_remove = n_erase,
    };

    aept_display_transaction(&txn);

    free(install_names);
    free(upgrade_names);
    free(erase_names);
    free(reinstall_names);

    if ((n_erase > 0 || (user_count > 0 && n_install + n_upgrade > user_count)) &&
        !aept_confirm_continue())
        return -1;

    return 0;
}

/*
 * Create a private scratch directory under tmp_dir for unpacking a
 * control archive.  tmp_dir sits inside the offline root when one is
 * configured, so it may not exist yet on a root that is still being
 * bootstrapped; create it as a conventional world-writable /tmp in that
 * case.  Returns a malloc'd path, or NULL on failure.
 */
static char *make_control_tmpdir(struct aept_ctx *ctx)
{
    char *tmpdir = NULL;

    if (!aept_file_is_dir(ctx->config.tmp_dir)) {
        if (aept_file_mkdir_hier(ctx->config.tmp_dir, 0755) < 0) {
            aept_log_error("failed to create temp directory '%s': %s", ctx->config.tmp_dir,
                           strerror(errno));
            return NULL;
        }
        if (chmod(ctx->config.tmp_dir, 01777) < 0)
            aept_log_debug("cannot set permissions on '%s': %s", ctx->config.tmp_dir,
                           strerror(errno));
    }

    aept_asprintf(&tmpdir, "%s/aept-XXXXXX", ctx->config.tmp_dir);

    if (!mkdtemp(tmpdir)) {
        aept_log_error("failed to create temp directory in '%s': %s", ctx->config.tmp_dir,
                       strerror(errno));
        free(tmpdir);
        return NULL;
    }

    return tmpdir;
}

/*
 * The calls that carry both versions: new-preinst upgrade, and the
 * failed-upgrade and abort-upgrade calls on the new package's scripts.
 */
static int run_script3(struct aept_ctx *ctx, const char *script_dir, const char *pkg_name,
                       const char *script, const char *action, const char *v1, const char *v2)
{
    const char *args[] = {action, v1, v2, NULL};

    return aept_run_script_args(ctx, script_dir, pkg_name, script, args);
}

/*
 * The package's shipped digests, if it has any.  -1 when it has a
 * sha256sums that cannot be read: a digest list that is there and
 * wrong is not one to trust half of, so the package is refused.
 */
static int load_sums(const char *tmpdir, const char *name, aept_sums_t *sums, int *have)
{
    char *path = NULL;
    int r;

    aept_asprintf(&path, "%s/sha256sums", tmpdir);
    r = aept_sums_load(path, sums);
    free(path);

    if (r < 0) {
        aept_log_error("refusing '%s': its sha256sums cannot be read", name);
        return -1;
    }
    *have = r == 0;
    if (r == 1)
        aept_log_debug("%s ships no sha256sums; recording what was written", name);
    return 0;
}

/*
 * Unpack a package: everything up to, and not including, its postinst.
 * Leaves it recorded as "unpacked"; configure_package() does the rest.
 * The two are separate because of what may have to happen in between
 * -- see remove_superseded().
 */
static int do_install_package(struct aept_ctx *ctx, const char *pkg_path, Pool *pool, Id p,
                              const char *old_version, aept_fileset_t *installed_files,
                              aept_owner_index_t *owners)
{
    Solvable *s = pool_id2solvable(pool, p);
    const char *name = pool_id2str(pool, s->name);
    struct aept_ar *ctrl_ar = NULL;
    struct aept_ar *data_ar = NULL;
    aept_takeover_list_t taken;
    aept_sums_t sums;
    int have_sums = 0;
    char *tmpdir = NULL;

    aept_takeover_list_init(&taken);
    aept_sums_init(&sums);

    if (!aept_pkg_name_is_safe(name)) {
        aept_log_error("refusing to install package with unsafe name '%s'", name);
        return -1;
    }
    char *ctrl_path = NULL;
    char *list_path = NULL;
    int r = -1;

    aept_log_info("installing %s", name);

    tmpdir = make_control_tmpdir(ctx);
    if (!tmpdir)
        return -1;

    /* Extract control archive */
    ctrl_ar = aept_ar_open_pkg_control_archive(pkg_path);
    if (!ctrl_ar) {
        aept_log_error("failed to open control archive in '%s'", pkg_path);
        goto cleanup;
    }

    r = aept_ar_extract_all(ctrl_ar, tmpdir, NULL, NULL, NULL, NULL);
    aept_ar_close(ctrl_ar);
    ctrl_ar = NULL;

    if (r < 0) {
        aept_log_error("failed to extract control archive");
        goto cleanup;
    }

    /* Check for file conflicts before any script runs.  A clash is an
     * ordinary refusal, and the check needs only the archive listing
     * and the owner index, so nothing the preinst does can change its
     * answer -- but the preinst's own effects would be left behind by
     * a refusal that came after it. */
    r = aept_clash_check(ctx, pkg_path, pool, p, NULL, owners, &taken);
    if (r != 0) {
        r = -1;
        goto cleanup;
    }

    /* Run preinst.  From here on a failure is unwound: the new
     * package's postrm is told with abort-install, so whatever the
     * preinst did can be undone. */
    r = aept_run_script(ctx, tmpdir, NULL, "preinst", old_version ? "upgrade" : "install",
                        old_version);
    if (r != 0) {
        aept_run_script(ctx, tmpdir, NULL, "postrm", "abort-install", NULL);
        goto cleanup;
    }

    /* Extract data archive to root, recording each entry so the
     * .list file can be written without re-opening the archive. */
    aept_ar_file_list_t extracted;
    aept_ar_file_list_init(&extracted);

    if (load_sums(tmpdir, name, &sums, &have_sums) < 0) {
        aept_ar_file_list_free(&extracted);
        aept_run_script(ctx, tmpdir, NULL, "postrm", "abort-install", NULL);
        r = -1;
        goto cleanup;
    }

    data_ar = aept_ar_open_pkg_data_archive(pkg_path, ctx->config.ignore_ownership);
    if (!data_ar) {
        aept_log_error("failed to open data archive in '%s'", pkg_path);
        aept_ar_file_list_free(&extracted);
        r = -1;
        goto cleanup;
    }
    if (have_sums)
        aept_ar_set_sums(data_ar, &sums);

    char *extract_root = aept_config_root_path(&ctx->config, "/");
    r = aept_ar_extract_all(data_ar, extract_root, NULL, NULL, NULL, &extracted);
    free(extract_root);
    aept_ar_close(data_ar);
    data_ar = NULL;

    if (r < 0) {
        aept_log_error("failed to extract data archive");
        aept_ar_file_list_free(&extracted);
        aept_run_script(ctx, tmpdir, NULL, "postrm", "abort-install", NULL);
        goto cleanup;
    }

    /* Record file list from the in-memory capture */
    aept_file_mkdir_hier(ctx->config.info_dir, 0755);
    aept_asprintf(&list_path, "%s/%s.list", ctx->config.info_dir, name);

    {
        FILE *list_fp = fopen(list_path, "w");
        if (list_fp) {
            if (aept_ar_file_list_write(&extracted, list_fp) < 0 || ferror(list_fp) ||
                fclose(list_fp) != 0)
                aept_log_warning("failed to write file list '%s'", list_path);
        } else {
            aept_log_warning("failed to write file list '%s'", list_path);
        }
    }

    /* The files are on disk: a removal later in this transaction must
     * not delete them, and that includes a removal inside this very
     * step (remove_superseded). */
    if (installed_files) {
        for (int i = 0; i < extracted.count; i++)
            aept_fileset_add(installed_files, extracted.entries[i].path);
    }

    aept_ar_file_list_free(&extracted);

    /* Save conffile metadata */
    {
        aept_conffile_set_t new_cf;
        aept_conffile_set_init(&new_cf);

        if (aept_conffile_parse_list(tmpdir, &new_cf) == 0 && new_cf.count > 0) {
            for (int ci = 0; ci < new_cf.count; ci++) {
                char *cf_path = aept_config_root_path(&ctx->config, new_cf.entries[ci].path);
                char *md5 = aept_conffile_md5(cf_path);
                free(cf_path);
                if (md5) {
                    free(new_cf.entries[ci].md5);
                    new_cf.entries[ci].md5 = md5;
                }
            }
            aept_conffile_save(ctx, name, &new_cf);
        }

        aept_conffile_set_free(&new_cf);
    }

    /* Copy scripts to info_dir */
    const char *scripts[] = {"preinst", "postinst", "prerm", "postrm", "trigger", NULL};
    for (int i = 0; scripts[i]; i++) {
        char *src = NULL, *dst = NULL;
        aept_asprintf(&src, "%s/%s", tmpdir, scripts[i]);
        if (aept_file_exists(src)) {
            aept_asprintf(&dst, "%s/%s.%s", ctx->config.info_dir, name, scripts[i]);
            if (rename(src, dst) < 0 && aept_file_copy(src, dst) < 0)
                aept_log_warning("failed to install %s script for '%s'", scripts[i], name);
            free(dst);
        }
        free(src);
    }

    /* Copy triggers file to info_dir */
    {
        char *trig_src = NULL, *trig_dst = NULL;
        aept_asprintf(&trig_src, "%s/triggers", tmpdir);
        if (aept_file_exists(trig_src)) {
            aept_asprintf(&trig_dst, "%s/%s.triggers", ctx->config.info_dir, name);
            if (rename(trig_src, trig_dst) < 0 && aept_file_copy(trig_src, trig_dst) < 0)
                aept_log_warning("failed to install triggers for '%s'", name);
            free(trig_dst);
        }
        free(trig_src);
    }

    if (owners && list_path)
        aept_owner_index_add_owner_files(owners, name, list_path);

    /* The files are on disk and this package's .list claims them, so
     * the packages they came from can stop claiming them now -- before
     * the postinst, whose outcome does not change who owns them.  A
     * package left with nothing disappears here, ahead of the
     * configure step, as it would under dpkg.  The owner index already
     * reports the new owner: its recent entries shadow the build-time
     * snapshot. */
    aept_clash_commit_takeovers(ctx, &taken, pool, p, owners);

    /* Record the package, as unpacked: the .control is the raw control
     * from tmpdir with a Status line, and configure_package() flips the
     * state once the postinst has run. */
    {
        char *ctrl_src = NULL;
        aept_asprintf(&ctrl_src, "%s/control", tmpdir);
        aept_asprintf(&ctrl_path, "%s/%s.control", ctx->config.info_dir, name);
        r = aept_status_add(ctx, ctrl_src, ctrl_path, "unpacked");
        free(ctrl_src);
        free(ctrl_path);
        ctrl_path = NULL;
    }

cleanup:
    aept_takeover_list_free(&taken);
    aept_sums_free(&sums);
    free(list_path);

    /* Clean up tmpdir */
    {
        const char *rm_argv[] = {AEPT_RM_BIN, "-rf", tmpdir, NULL};
        aept_system(rm_argv);
    }

    free(tmpdir);
    return r;
}

/*
 * Drop the info files an upgrade is about to replace.
 *
 * Deliberately not the same list as remove.c's namesake: "conffiles" is
 * missing because this runs *after* the conffile resolve step in
 * do_upgrade_package(), which has already written the new version's
 * hashes.  Adding it here would delete them again.  Stale hashes are
 * dropped at the resolve step instead.  "triggers-pending" is missing
 * on purpose too: the directories a failed trigger is owed are still
 * stale after the upgrade, and the retry should run the new version's
 * script -- only removal clears the record.
 */
static void remove_info_files(struct aept_ctx *ctx, const char *name)
{
    const char *exts[] = {"list",   "control", "preinst",  "postinst", "prerm",
                          "postrm", "trigger", "triggers", NULL};

    for (int i = 0; exts[i]; i++) {
        char *path = NULL;
        aept_asprintf(&path, "%s/%s.%s", ctx->config.info_dir, name, exts[i]);
        unlink(path);
        free(path);
    }
}

static int do_upgrade_package(struct aept_ctx *ctx, const char *pkg_path, Pool *pool, Id p,
                              const char *old_version, const char *new_version,
                              aept_fileset_t *installed_files, aept_owner_index_t *owners)
{
    Solvable *s = pool_id2solvable(pool, p);
    const char *name = pool_id2str(pool, s->name);
    struct aept_ar *ctrl_ar = NULL;
    struct aept_ar *data_ar = NULL;
    char *tmpdir = NULL;
    char *ctrl_path = NULL;
    char *list_path = NULL;
    aept_conffile_set_t old_cf;
    aept_takeover_list_t taken;
    aept_sums_t sums;
    int have_sums = 0;
    int have_old_cf = 0;
    int is_reinstall = old_version && new_version && strcmp(old_version, new_version) == 0;
    int r = -1;

    aept_takeover_list_init(&taken);
    aept_sums_init(&sums);

    if (!aept_pkg_name_is_safe(name)) {
        aept_log_error("refusing to upgrade package with unsafe name '%s'", name);
        return -1;
    }

    aept_log_info("%s %s", is_reinstall ? "reinstalling" : "upgrading", name);

    aept_ar_file_list_t extracted;
    aept_ar_file_list_init(&extracted);

    tmpdir = make_control_tmpdir(ctx);
    if (!tmpdir)
        goto cleanup;

    /* 1. Extract new control archive */
    ctrl_ar = aept_ar_open_pkg_control_archive(pkg_path);
    if (!ctrl_ar) {
        aept_log_error("failed to open control archive in '%s'", pkg_path);
        goto cleanup;
    }

    r = aept_ar_extract_all(ctrl_ar, tmpdir, NULL, NULL, NULL, NULL);
    aept_ar_close(ctrl_ar);
    ctrl_ar = NULL;

    if (r < 0) {
        aept_log_error("failed to extract control archive");
        goto cleanup;
    }

    /* 2. Save old file list before overwriting */
    aept_fileset_t old_files;
    aept_fileset_t new_files;
    int have_old_files = 0;

    aept_fileset_init(&old_files);
    aept_fileset_init(&new_files);

    aept_file_mkdir_hier(ctx->config.info_dir, 0755);
    aept_asprintf(&list_path, "%s/%s.list", ctx->config.info_dir, name);

    {
        aept_list_t l;

        if (aept_list_open(&l, list_path) == 0) {
            while (aept_list_next(&l))
                aept_fileset_add(&old_files, l.entry.path);
            aept_list_close(&l);
            have_old_files = 1;
        }
    }

    /* 3. Check for file conflicts before any script runs (see
     * do_install_package; here the old version's prerm would also have
     * told it it was going away when it is not).  Drop the old
     * version's claim on its files up-front so entries left behind
     * after the upgrade (files not part of the new version) no longer
     * generate false clashes for later packages in the transaction. */
    if (owners)
        aept_owner_index_drop_owner(owners, name);

    r = aept_clash_check(ctx, pkg_path, pool, p, &old_files, owners, &taken);
    if (r != 0) {
        r = -1;
        goto cleanup_filesets;
    }

    /* 4. Run old-prerm.  If it fails, the new version's prerm gets a
     * chance with failed-upgrade; if that works the upgrade goes on.
     * Otherwise the old version is told the upgrade is off, so it can
     * start again whatever its prerm stopped. */
    r = aept_run_script(ctx, ctx->config.info_dir, name, "prerm", "upgrade", new_version);
    if (r != 0)
        r = run_script3(ctx, tmpdir, NULL, "prerm", "failed-upgrade", old_version, new_version);
    if (r != 0) {
        aept_log_error("prerm failed for '%s', aborting upgrade", name);
        aept_run_script(ctx, ctx->config.info_dir, name, "postinst", "abort-upgrade", new_version);
        goto cleanup_filesets;
    }

    /* 5. Run new-preinst.  From here on a failure is unwound through
     * the new version's postrm (abort-upgrade) and then the old
     * version's postinst (abort-upgrade), in that order. */
    r = run_script3(ctx, tmpdir, NULL, "preinst", "upgrade", old_version, new_version);
    if (r != 0)
        goto abort_upgrade;

    /* 5b. Prepare conffile set before extraction */
    {
        aept_conffile_set_t new_cf;

        aept_conffile_set_init(&old_cf);
        aept_conffile_set_init(&new_cf);
        aept_conffile_load(ctx, name, &old_cf);
        have_old_cf = 1;
        aept_conffile_parse_list(tmpdir, &new_cf);

        /* Build fileset for conffile-aware extraction */
        aept_fileset_t cf_paths;
        aept_fileset_init(&cf_paths);
        for (int ci = 0; ci < new_cf.count; ci++)
            aept_fileset_add(&cf_paths, new_cf.entries[ci].path);
        aept_fileset_sort(&cf_paths);

        /* 5c. Extract new data archive — conffiles get .aept-new suffix */
        if (load_sums(tmpdir, name, &sums, &have_sums) < 0) {
            aept_fileset_free(&cf_paths);
            aept_conffile_set_free(&new_cf);
            goto abort_upgrade;
        }

        data_ar = aept_ar_open_pkg_data_archive(pkg_path, ctx->config.ignore_ownership);
        if (!data_ar) {
            aept_log_error("failed to open data archive in '%s'", pkg_path);
            aept_fileset_free(&cf_paths);
            aept_conffile_set_free(&new_cf);
            r = -1;
            goto cleanup_filesets;
        }
        if (have_sums)
            aept_ar_set_sums(data_ar, &sums);

        char *extract_root = aept_config_root_path(&ctx->config, "/");
        r = aept_ar_extract_all(data_ar, extract_root, NULL, cf_paths.count > 0 ? &cf_paths : NULL,
                                ".aept-new", &extracted);
        free(extract_root);
        aept_ar_close(data_ar);
        data_ar = NULL;
        aept_fileset_free(&cf_paths);

        if (r < 0) {
            aept_log_error("failed to extract data archive");
            aept_conffile_set_free(&new_cf);
            goto abort_upgrade;
        }

        /* Resolve conffile conflicts.  resolve_upgrade() rewrites
         * {name}.conffiles from the new set, so conffiles the new
         * version dropped disappear on their own — but only when it
         * ships at least one.  With none, nothing rewrites the file and
         * the old hashes would survive to influence a later upgrade,
         * so drop it here. */
        if (new_cf.count > 0)
            aept_conffile_resolve_upgrade(ctx, name, &old_cf, &new_cf);
        else
            aept_conffile_remove(ctx, name);

        aept_conffile_set_free(&new_cf);
    }

    /* 6. Build new_files fileset from the captured extraction list */
    for (int i = 0; i < extracted.count; i++)
        aept_fileset_add(&new_files, extracted.entries[i].path);

    aept_fileset_sort(&new_files);

    /* 7. Run old-postrm, before the files the new version dropped are
     * deleted: it may still need them.  info_dir still has the old
     * scripts. */
    r = aept_run_script(ctx, ctx->config.info_dir, name, "postrm", "upgrade", new_version);
    if (r != 0)
        r = run_script3(ctx, tmpdir, NULL, "postrm", "failed-upgrade", old_version, new_version);
    if (r != 0)
        aept_log_warning("postrm failed for '%s', continuing", name);

    /* 8. Remove old files not in new package */
    if (have_old_files) {
        for (int i = 0; i < old_files.count; i++) {
            char *path = old_files.paths[i];

            /* Skip leading ./ */
            while (path[0] == '.' && path[1] == '/')
                path += 2;
            while (path[0] == '/')
                path++;

            if (path[0] == '\0')
                continue;

            if (!aept_archive_path_is_safe(path))
                continue;

            if (aept_fileset_contains(&new_files, old_files.paths[i]))
                continue;

            if (installed_files && aept_fileset_contains(installed_files, old_files.paths[i]))
                continue;

            char *full_path = NULL;
            aept_asprintf(&full_path, "%s/%s",
                          ctx->config.offline_root ? ctx->config.offline_root : "", path);

            /* Skip modified conffiles from old package */
            if (old_cf.count > 0) {
                char *abs_path = NULL;
                aept_asprintf(&abs_path, "/%s", path);
                const char *saved_md5 = aept_conffile_set_lookup(&old_cf, abs_path);
                if (saved_md5) {
                    char *cur_md5 = aept_conffile_md5(full_path);
                    if (cur_md5 && strcmp(saved_md5, cur_md5) != 0) {
                        aept_log_info("not removing modified conffile '%s'", abs_path);
                        free(cur_md5);
                        free(abs_path);
                        free(full_path);
                        continue;
                    }
                    free(cur_md5);
                }
                free(abs_path);
            }

            if (unlink(full_path) < 0 && errno != ENOENT)
                aept_log_debug("cannot remove '%s': %s", full_path, strerror(errno));

            free(full_path);
        }
    }

    /* Add new files to installed_files for cross-package protection */
    if (installed_files) {
        for (int i = 0; i < new_files.count; i++)
            aept_fileset_add(installed_files, new_files.paths[i]);
    }

    aept_fileset_free(&new_files);
    aept_fileset_free(&old_files);

    /* 9. Replace info files with new versions */
    remove_info_files(ctx, name);

    const char *scripts[] = {"preinst", "postinst", "prerm", "postrm", "trigger", NULL};
    for (int i = 0; scripts[i]; i++) {
        char *src = NULL, *dst = NULL;
        aept_asprintf(&src, "%s/%s", tmpdir, scripts[i]);
        if (aept_file_exists(src)) {
            aept_asprintf(&dst, "%s/%s.%s", ctx->config.info_dir, name, scripts[i]);
            if (rename(src, dst) < 0 && aept_file_copy(src, dst) < 0)
                aept_log_warning("failed to install %s script for '%s'", scripts[i], name);
            free(dst);
        }
        free(src);
    }

    /* Copy triggers file to info_dir */
    {
        char *trig_src = NULL, *trig_dst = NULL;
        aept_asprintf(&trig_src, "%s/triggers", tmpdir);
        if (aept_file_exists(trig_src)) {
            aept_asprintf(&trig_dst, "%s/%s.triggers", ctx->config.info_dir, name);
            if (rename(trig_src, trig_dst) < 0 && aept_file_copy(trig_src, trig_dst) < 0)
                aept_log_warning("failed to install triggers for '%s'", name);
            free(trig_dst);
        }
        free(trig_src);
    }

    /* Record file list from the in-memory capture (remove_info_files
     * deleted the earlier copy written before the filesets were freed). */
    {
        FILE *list_fp = fopen(list_path, "w");
        if (list_fp) {
            if (aept_ar_file_list_write(&extracted, list_fp) < 0 || ferror(list_fp) ||
                fclose(list_fp) != 0)
                aept_log_warning("failed to write file list '%s'", list_path);
        } else {
            aept_log_warning("failed to write file list '%s'", list_path);
        }
    }

    if (owners)
        aept_owner_index_add_owner_files(owners, name, list_path);

    /* 10. See do_install_package: the paths are this package's now, so
     * whoever shipped them before can stop claiming them. */
    aept_clash_commit_takeovers(ctx, &taken, pool, p, owners);

    /* 11. Record the new version, as unpacked (see do_install_package) */
    {
        char *ctrl_src = NULL;
        aept_asprintf(&ctrl_src, "%s/control", tmpdir);
        aept_asprintf(&ctrl_path, "%s/%s.control", ctx->config.info_dir, name);
        r = aept_status_add(ctx, ctrl_src, ctrl_path, "unpacked");
        free(ctrl_src);
        free(ctrl_path);
        ctrl_path = NULL;
    }
    goto cleanup;

abort_upgrade:
    /*
     * The old version stays installed.  Files the unpack already
     * overwrote are not put back -- there are no backups to put back
     * from -- so the old postinst may find a version of itself it did
     * not ship; it is still the only script that can restart what the
     * old prerm stopped.
     */
    run_script3(ctx, tmpdir, NULL, "postrm", "abort-upgrade", old_version, new_version);
    aept_run_script(ctx, ctx->config.info_dir, name, "postinst", "abort-upgrade", new_version);
    r = -1;

cleanup_filesets:
    aept_fileset_free(&new_files);
    aept_fileset_free(&old_files);

cleanup:
    aept_takeover_list_free(&taken);
    aept_sums_free(&sums);
    aept_ar_file_list_free(&extracted);
    if (have_old_cf)
        aept_conffile_set_free(&old_cf);
    free(list_path);

    if (tmpdir) {
        const char *rm_argv[] = {AEPT_RM_BIN, "-rf", tmpdir, NULL};
        aept_system(rm_argv);
        free(tmpdir);
    }

    return r;
}

/*
 * Configure an unpacked package: its postinst, then the state.  A
 * failing postinst leaves it "unpacked", which is what it is.
 */
static int configure_package(struct aept_ctx *ctx, const char *name, const char *old_version,
                             const char *verb)
{
    int r;

    r = aept_run_script(ctx, ctx->config.info_dir, name, "postinst", "configure", old_version);
    if (r != 0) {
        aept_log_error("postinst failed for '%s'", name);
        return -1;
    }

    if (aept_status_set_state(ctx, name, "installed") < 0) {
        aept_log_error("cannot record '%s' as installed", name);
        return -1;
    }

    aept_log_debug("%s %s", verb, name);
    return 0;
}

/*
 * Between a package's unpack and its configure: remove the packages it
 * supersedes -- those it both conflicts with and replaces.  They have
 * to be there when it is unpacked, so their files can be taken over
 * rather than vacated and refilled (solver.c orders their removal
 * after this install for that reason), and gone before it is
 * configured: a postinst that starts a daemon or registers an
 * alternative must not find the package it displaces still holding
 * the port or the link.  That is the order dpkg keeps by removing a
 * conflictor inside the unpack of the package that replaces it.
 *
 * A removal that fails -- its prerm refused -- leaves this package
 * unpacked and unconfigured, since configuring it beside the package
 * it conflicts with is the very thing this order exists to prevent.
 * Removed steps are marked in done[] so the main loop skips them.
 */
static int remove_superseded(struct aept_ctx *ctx, Transaction *trans, Pool *pool, int step,
                             unsigned char *done, aept_fileset_t *installed_files,
                             aept_owner_index_t *owners, aept_trigger_ctx_t *tctx)
{
    Solvable *s = pool_id2solvable(pool, trans->steps.elements[step]);
    int j, r = 0;

    for (j = step + 1; j < trans->steps.count; j++) {
        Id ep = trans->steps.elements[j];
        Solvable *es;
        const char *ename;

        if (done[j] ||
            transaction_type(trans, ep,
                             SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL) !=
                SOLVER_TRANSACTION_ERASE)
            continue;

        es = pool_id2solvable(pool, ep);
        if (aept_deb_takeover(pool, s, es) != AEPT_TAKEOVER_SUPERSEDE)
            continue;

        ename = pool_id2str(pool, es->name);
        done[j] = 1;
        aept_trigger_ctx_collect_dirs(ctx, tctx, ename);
        if (aept_do_remove(ctx, ename, NULL, installed_files, owners) < 0)
            r = -1;
    }

    return r;
}

static int do_reinstall(struct aept_ctx *ctx, const char **names, int count, Transaction *trans,
                        Pool *pool, aept_owner_index_t *owners)
{
    int i, r;
    int had_error = 0;

    for (i = 0; i < count; i++) {
        Id avail = aept_solver_find_available(ctx->solver, names[i]);
        if (!avail) {
            aept_log_warning("'%s' not found in any repository, "
                             "skipping reinstall",
                             names[i]);
            continue;
        }

        Solvable *s = pool_id2solvable(pool, avail);
        const char *pkg_name = pool_id2str(pool, s->name);

        if (name_in_transaction(pkg_name, trans, pool))
            continue;

        const char *old_ver = installed_version(pool, pkg_name);
        if (!old_ver) {
            aept_log_warning("'%s' is not installed, skipping reinstall", names[i]);
            continue;
        }

        char *pkg_path = NULL;
        int is_local = aept_solver_is_commandline(ctx->solver, avail);

        if (is_local) {
            pkg_path = aept_strdup(aept_solver_commandline_path(ctx->solver, avail));
        } else {
            r = aept_download_package(ctx, avail, pool, &pkg_path);
            if (r < 0) {
                had_error = 1;
                if (ctx->config.keep_going)
                    continue;
                return r;
            }
        }

        r = do_upgrade_package(ctx, pkg_path, pool, avail, old_ver, old_ver, NULL, owners);
        if (r == 0)
            r = configure_package(ctx, pkg_name, old_ver, "reinstalled");
        if (ctx->config.no_cache && !is_local)
            unlink(pkg_path);
        free(pkg_path);
        if (r < 0) {
            had_error = 1;
            if (!ctx->config.keep_going)
                return r;
        }
    }

    return had_error ? -1 : 0;
}

/*
 * An installed package other than s that s conflicts with, or that
 * conflicts with s -- through Provides and with versions, and Breaks
 * as well, which deb.c folds into the same field.  NULL if there is
 * none.  Needs the whatprovides index.
 */
static Solvable *installed_conflict(Pool *pool, Solvable *s)
{
    Id sid = pool_solvable2id(pool, s);
    Id p, pp, q, qq, con, *conp;
    Solvable *t;

    if (s->conflicts) {
        for (conp = s->repo->idarraydata + s->conflicts; (con = *conp) != 0; conp++) {
            FOR_PROVIDES(p, pp, con)
            {
                t = pool_id2solvable(pool, p);
                if (p != sid && t->repo == pool->installed)
                    return t;
            }
        }
    }

    FOR_REPO_SOLVABLES(pool->installed, p, t)
    {
        if (p == sid || !t->conflicts)
            continue;
        for (conp = t->repo->idarraydata + t->conflicts; (con = *conp) != 0; conp++) {
            FOR_PROVIDES(q, qq, con)
            {
                if (q == sid)
                    return t;
            }
        }
    }

    return NULL;
}

/*
 * The postinst of one installed package run again, given the state its
 * Status line holds.  Only "unpacked" changes: the package is
 * configured now, and is recorded as installed -- or as
 * triggers-pending, if a trigger it owes is still on record, which the
 * trigger machinery leaves alone on an unpacked package.  A failure
 * leaves the state as it was.
 */
static int reconfigure_package(struct aept_ctx *ctx, const char *name, const char *version,
                               const char *state)
{
    const char *next;

    aept_log_info("configuring %s", name);

    if (aept_run_script(ctx, ctx->config.info_dir, name, "postinst", "configure", version) != 0) {
        aept_log_error("postinst failed for '%s'", name);
        return -1;
    }

    if (strcmp(state, "unpacked") != 0)
        return 0;

    next = aept_trigger_is_pending(ctx, name) ? "triggers-pending" : "installed";
    if (aept_status_set_state(ctx, name, next) < 0) {
        aept_log_error("cannot record '%s' as %s", name, next);
        return -1;
    }

    return 0;
}

int aept_op_configure(struct aept_ctx *ctx, const char **names, int count)
{
    char state[64];
    int had_error = 0;
    Pool *pool;
    int i, r;

    r = aept_solver_init(ctx);
    if (r < 0)
        return -1;

    r = aept_status_load(ctx);
    if (r < 0)
        goto out;

    pool = aept_solver_pool(ctx->solver);
    aept_solver_createwhatprovides(ctx);

    for (i = 0; i < count; i++) {
        Solvable *s = find_installed(pool, names[i]);
        Solvable *other;

        if (aept_cancelled()) {
            aept_log_warning("interrupted, stopping");
            had_error = 1;
            break;
        }

        if (!s) {
            aept_log_error("'%s' is not installed", names[i]);
            had_error = 1;
        } else {
            /* A .control without a Status line is from before states
             * were recorded, and is read as installed (status.c). */
            if (aept_status_get_state(ctx, names[i], state, sizeof(state)) < 0)
                snprintf(state, sizeof(state), "installed");

            /* Left unpacked beside a package it conflicts with --
             * the supersede whose removal failed: configuring it
             * there is what remove_superseded() refuses to do. */
            other = strcmp(state, "unpacked") == 0 ? installed_conflict(pool, s) : NULL;
            if (other) {
                aept_log_error("'%s' conflicts with the installed '%s'; remove that first",
                               names[i], pool_id2str(pool, other->name));
                had_error = 1;
            } else if (reconfigure_package(ctx, names[i], pool_id2str(pool, s->evr), state) < 0) {
                had_error = 1;
            }
        }

        if (had_error && !ctx->config.keep_going)
            break;
    }

    r = had_error ? -1 : 0;

out:
    aept_solver_fini(ctx);
    return r;
}

/* A package asked for by name is manual from then on; a protected one
 * stays protected, since only "mark" moves a package off that. */
static void auto_to_manual(struct aept_ctx *ctx, const char *name)
{
    if (aept_status_get_mark(ctx, name) == AEPT_MARK_AUTO)
        aept_status_set_mark(ctx, name, AEPT_MARK_MANUAL);
}

int aept_op_install(struct aept_ctx *ctx, const char **names, int name_count,
                    const char **local_paths, int local_count)
{
    int trigger_failures = 0;
    Transaction *trans;
    Pool *pool;
    Id *local_ids = NULL;
    int i, r;

    r = aept_solver_init(ctx);
    if (r < 0)
        return -1;

    r = aept_status_load(ctx);
    if (r < 0)
        goto out;

    r = load_repos(ctx);
    if (r < 0)
        goto out;

    aept_pin_load_into_solver(ctx);

    pool = aept_solver_pool(ctx->solver);

    /* Load local .aeltra files into the solver.  Skip packages that are
     * already installed at the same version (unless --reinstall). */
    int n_local_ids = 0;
    if (local_count > 0) {
        local_ids = aept_malloc(local_count * sizeof(Id));
        for (i = 0; i < local_count; i++) {
            Id lid = aept_solver_load_local(ctx, local_paths[i]);
            if (!lid) {
                free(local_ids);
                local_ids = NULL;
                r = -1;
                goto out;
            }

            Solvable *s = pool_id2solvable(pool, lid);
            const char *pkg_name = pool_id2str(pool, s->name);
            const char *pkg_ver = pool_id2str(pool, s->evr);
            const char *inst_ver = installed_version(pool, pkg_name);

            if (inst_ver && strcmp(inst_ver, pkg_ver) == 0 && !ctx->config.reinstall) {
                aept_log_info("%s is already installed at version %s", pkg_name, pkg_ver);
                continue;
            }

            local_ids[n_local_ids++] = lid;
        }
    }

    /*
     * Every local package the caller named turned out to be installed
     * already, leaving an empty job list.  Stop here rather than call
     * the solver: it reads "no names and no local ids" as a request to
     * upgrade everything, which is how aept_upgrade() asks for a full
     * upgrade.  Falling through would silently turn "install this one
     * file" into a system-wide upgrade, and display_transaction() would
     * not even prompt for it, because the count of user-requested
     * packages is zero.
     */
    if (name_count == 0 && local_count > 0 && n_local_ids == 0) {
        aept_log_info("nothing to do");
        r = 0;
        goto out;
    }

    r = aept_solver_resolve_install(ctx, names, name_count, local_ids, n_local_ids);
    if (r < 0)
        goto out;

    trans = aept_solver_transaction(ctx->solver);

    /* Explicitly named packages become manually installed -- unless
     * they are protected, which only "mark" changes.  Resolve through
     * provides so that e.g. "python" correctly unmarks "python3.9"
     * when python3.9 provides python. */
    if (names && !ctx->config.noaction) {
        for (i = 0; i < name_count; i++) {
            auto_to_manual(ctx, names[i]);
            Id nameid = pool_str2id(pool, names[i], 0);
            if (nameid) {
                Id p2, pp2;
                FOR_PROVIDES(p2, pp2, nameid)
                {
                    Solvable *s2 = pool_id2solvable(pool, p2);
                    if (s2->repo == pool->installed)
                        auto_to_manual(ctx, pool_id2str(pool, s2->name));
                }
            }
        }
    }

    /* Local packages are also explicitly requested */
    if (local_ids && !ctx->config.noaction) {
        for (i = 0; i < n_local_ids; i++) {
            Solvable *s = pool_id2solvable(pool, local_ids[i]);
            auto_to_manual(ctx, pool_id2str(pool, s->name));
        }
    }

    if (display_transaction(ctx, trans, pool, ctx->config.reinstall ? names : NULL,
                            ctx->config.reinstall ? name_count : 0,
                            (names ? name_count : 0) + n_local_ids)) {
        r = 0;
        goto out;
    }

    for (i = 0; i < ctx->config.nsources; i++) {
        if (strncmp(ctx->config.sources[i].url, "https://", 8) != 0)
            aept_log_warning("source '%s' uses insecure transport", ctx->config.sources[i].name);
    }

    if (ctx->config.noaction) {
        aept_log_info("dry run, not installing");
        r = 0;
        goto out;
    }

    if (ctx->config.no_cache && ctx->config.download_only) {
        aept_log_warning("--no-cache ignored with --download-only");
        ctx->config.no_cache = 0;
    }

    /* Download phase */
    char **pkg_paths = NULL;
    pkg_paths = aept_malloc(trans->steps.count * sizeof(char *));
    memset(pkg_paths, 0, trans->steps.count * sizeof(char *));

    if (!ctx->config.no_cache) {
        for (i = 0; i < trans->steps.count; i++) {
            if (aept_cancelled()) {
                aept_log_warning("interrupted, stopping");
                r = -1;
                goto download_cleanup;
            }

            Id p = trans->steps.elements[i];
            int type = transaction_type(
                trans, p, SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL);

            if ((type & 0xf0) != SOLVER_TRANSACTION_INSTALL)
                continue;

            if (aept_solver_is_commandline(ctx->solver, p)) {
                pkg_paths[i] = aept_strdup(aept_solver_commandline_path(ctx->solver, p));
                continue;
            }

            r = aept_download_package(ctx, p, pool, &pkg_paths[i]);
            if (r < 0)
                goto download_cleanup;

            if (ctx->config.download_only)
                continue;
        }

        if (ctx->config.download_only) {
            aept_log_info("download complete");
            r = 0;
            goto download_cleanup;
        }
    }

    /* Execute transaction — track installed files so that removals
     * later in the same transaction don't delete them. */
    aept_fileset_t installed_files;
    int fileset_sorted = 0;
    aept_fileset_init(&installed_files);

    /* Build the file→owner index once, up-front.  Replaces the
     * per-file directory scan that aept_clash_check used to do and
     * is the dominant speedup for large transactions. */
    aept_owner_index_t owner_idx;
    aept_owner_index_init(&owner_idx);
    aept_owner_index_build(ctx, &owner_idx);

    aept_trigger_ctx_t tctx;
    aept_trigger_ctx_init(&tctx);

    /* Steps already carried out from inside another step: the removals
     * remove_superseded() pulls forward. */
    unsigned char *done = aept_malloc(trans->steps.count ? trans->steps.count : 1);
    memset(done, 0, trans->steps.count);

    int had_error = 0;

    for (i = 0; i < trans->steps.count; i++) {
        if (aept_cancelled()) {
            aept_log_warning("interrupted, stopping");
            r = -1;
            goto fileset_cleanup;
        }

        Id p = trans->steps.elements[i];
        int type = transaction_type(trans, p,
                                    SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL);

        Solvable *s = pool_id2solvable(pool, p);
        const char *pkg_name = pool_id2str(pool, s->name);

        if (done[i])
            continue;

        if ((type & 0xf0) == SOLVER_TRANSACTION_ERASE) {
            /* Skip upgrades/downgrades/reinstalls — handled by
             * do_upgrade_package() on the INSTALL side. */
            if (type == SOLVER_TRANSACTION_UPGRADED || type == SOLVER_TRANSACTION_DOWNGRADED ||
                type == SOLVER_TRANSACTION_REINSTALLED)
                continue;

            if (!fileset_sorted) {
                aept_fileset_sort(&installed_files);
                fileset_sorted = 1;
            }

            aept_trigger_ctx_collect_dirs(ctx, &tctx, pkg_name);
            r = aept_do_remove(ctx, pkg_name, NULL, &installed_files, &owner_idx);
            if (r < 0) {
                had_error = 1;
                if (!ctx->config.force_depends && !ctx->config.keep_going)
                    goto fileset_cleanup;
            }
        } else if ((type & 0xf0) == SOLVER_TRANSACTION_INSTALL) {
            if (ctx->config.no_cache) {
                if (aept_solver_is_commandline(ctx->solver, p)) {
                    pkg_paths[i] = aept_strdup(aept_solver_commandline_path(ctx->solver, p));
                } else {
                    r = aept_download_package(ctx, p, pool, &pkg_paths[i]);
                    if (r < 0)
                        goto fileset_cleanup;
                }
            }

            if (!pkg_paths[i])
                continue;

            const char *old_ver = NULL;
            const char *verb = "installed";

            if (type == SOLVER_TRANSACTION_UPGRADE || type == SOLVER_TRANSACTION_DOWNGRADE ||
                is_reinstall_type(type)) {
                const char *new_ver = pool_id2str(pool, s->evr);
                Id op = transaction_obs_pkg(trans, p);
                if (op) {
                    Solvable *os = pool_id2solvable(pool, op);
                    old_ver = pool_id2str(pool, os->evr);
                }
                verb = is_reinstall_type(type) ? "reinstalled" : "upgraded";

                if (!fileset_sorted) {
                    aept_fileset_sort(&installed_files);
                    fileset_sorted = 1;
                }

                aept_trigger_ctx_collect_dirs(ctx, &tctx, pkg_name);
                r = do_upgrade_package(ctx, pkg_paths[i], pool, p, old_ver, new_ver,
                                       &installed_files, &owner_idx);
                fileset_sorted = 0;
            } else {
                r = do_install_package(ctx, pkg_paths[i], pool, p, NULL, &installed_files,
                                       &owner_idx);
                fileset_sorted = 0;
            }

            /* Unpacked.  What it supersedes goes now, and then it is
             * configured. */
            if (r == 0)
                r = remove_superseded(ctx, trans, pool, i, done, &installed_files, &owner_idx,
                                      &tctx);
            if (r == 0)
                r = configure_package(ctx, pkg_name, old_ver, verb);

            if (r == 0) {
                aept_trigger_ctx_collect_dirs(ctx, &tctx, pkg_name);
                aept_trigger_ctx_add_fresh(&tctx, pkg_name);
            }

            if (r < 0) {
                had_error = 1;
                if (!ctx->config.keep_going)
                    goto fileset_cleanup;
            }

            /* Mark as auto-installed if this is a fresh install
             * of a dependency (not explicitly requested).
             * Also check provides so that e.g. installing "python"
             * does not auto-mark the providing "python3.9". */
            if ((names || local_ids) && type != SOLVER_TRANSACTION_UPGRADE &&
                type != SOLVER_TRANSACTION_DOWNGRADE && !is_reinstall_type(type)) {
                int is_explicit = aept_solver_is_commandline(ctx->solver, p);
                int j;
                for (j = 0; !is_explicit && j < name_count; j++) {
                    if (strcmp(names[j], pkg_name) == 0) {
                        is_explicit = 1;
                        break;
                    }
                    Id nameid = pool_str2id(pool, names[j], 0);
                    if (nameid) {
                        Id p2, pp2;
                        FOR_PROVIDES(p2, pp2, nameid)
                        {
                            if (p2 == p) {
                                is_explicit = 1;
                                break;
                            }
                        }
                        if (is_explicit)
                            break;
                    }
                }
                if (!is_explicit)
                    aept_status_set_mark(ctx, pkg_name, AEPT_MARK_AUTO);
            }

            if (ctx->config.no_cache) {
                if (!aept_solver_is_commandline(ctx->solver, p))
                    unlink(pkg_paths[i]);
                free(pkg_paths[i]);
                pkg_paths[i] = NULL;
            }
        }
    }

    aept_fileset_free(&installed_files);
    free(done);
    done = NULL;

    /* Fire triggers for directories modified during the transaction */
    trigger_failures = aept_trigger_run_all(ctx, &tctx);
    aept_trigger_ctx_free(&tctx);

    /* Reinstall phase — download and reinstall requested packages
     * that were not covered by the solver transaction. */
    if (ctx->config.reinstall && names) {
        r = do_reinstall(ctx, names, name_count, trans, pool, &owner_idx);
        if (r < 0) {
            had_error = 1;
            if (!ctx->config.keep_going)
                goto owner_cleanup;
        }
    }

    r = had_error ? -1 : 0;
    goto owner_cleanup;

fileset_cleanup:
    aept_fileset_free(&installed_files);
    aept_trigger_ctx_free(&tctx);
    free(done);

owner_cleanup:
    aept_owner_index_free(&owner_idx);

download_cleanup:
    for (i = 0; i < trans->steps.count; i++)
        free(pkg_paths[i]);
    free(pkg_paths);

out:
    free(local_ids);
    aept_solver_fini(ctx);

    /* A trigger failure never turns a completed transaction into a
     * reported failure -- the packages installed and the record is on
     * disk for a retry -- but it must not vanish either: last_error
     * lets the caller (and through it the CLI's exit status) see it. */
    if (r == 0 && trigger_failures > 0)
        ctx->last_error = AEPT_ERR_TRIGGER;

    return r;
}
