/* solver.c - libsolv integration
 *
 * Copyright (C) 2026 Tobias Koch
 * SPDX-License-Identifier: MIT
 */

#include <config.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <solv/evr.h>
#include <solv/pool.h>
#include <solv/poolarch.h>
#include <solv/repo.h>
#include <solv/solver.h>
#include <solv/solvable.h>
#include <solv/transaction.h>
#include <solv/queue.h>
#include <solv/problems.h>

#include "aept/internal.h"
#include "aept/msg.h"
#include "aept/solver.h"
#include "aept/archive.h"
#include "aept/config.h"
#include "aept/deb.h"
#include "aept/status.h"
#include "aept/util.h"

/*
 * The C libraries come in two variants: the clean package, and one for
 * build-box targets whose exec functions run the native programs of the
 * tools folder in place of the emulated ones of the target.  The variant
 * provides the clean name at its own version, conflicts with and replaces
 * the clean package, and ships the same files.  Which of the two a root
 * takes from its repositories is decided here, not by the solver: on a
 * build-box target the variant, anywhere else the clean package.
 */
static const struct {
    const char *clean;
    const char *variant;
} libc_pairs[] = {
    {"musl-libc", "musl-libc-bbox"},
    {"libc6",     "libc6-bbox"    },
};

#define N_LIBC_PAIRS (sizeof(libc_pairs) / sizeof(libc_pairs[0]))

/* The pair a package name belongs to, -1 for none.  *is_variant says
 * which side of it the name is. */
static int libc_pair(const char *name, int *is_variant)
{
    size_t k;

    for (k = 0; k < N_LIBC_PAIRS; k++) {
        if (strcmp(name, libc_pairs[k].clean) == 0 || strcmp(name, libc_pairs[k].variant) == 0) {
            *is_variant = strcmp(name, libc_pairs[k].variant) == 0;
            return (int)k;
        }
    }

    return -1;
}

const char *aept_solver_libc_counterpart(const char *name, int build_box_target)
{
    int is_variant;
    int k = libc_pair(name, &is_variant);

    if (k < 0 || is_variant == build_box_target)
        return NULL;

    return build_box_target ? libc_pairs[k].variant : libc_pairs[k].clean;
}

/* A package that comes from a repository: neither installed nor a
 * package file given on the command line. */
static int is_candidate(aept_solver_t *s, Solvable *sv)
{
    return sv->repo && sv->repo != s->pool->installed && sv->repo != s->commandline_repo;
}

/*
 * Fill the map of packages the solver may take, pool->considered.  A
 * package that is not in it does not exist for the solver, whatever
 * asks for it: a request by name, a dependency, a provide.  Installed
 * packages and package files given on the command line are always in
 * it, the rule is about what is taken from the repositories.
 *
 * Outside a build-box target the variants are left out.  On a target
 * the clean package is left out, but only where a variant of the same
 * version and architecture is there to take its place: repositories
 * from before the variants existed keep working, with the clean
 * package, instead of offering no libc at all.
 */
static void consider_matching_libc(struct aept_ctx *ctx)
{
    aept_solver_t *s = ctx->solver;
    Pool *pool = s->pool;
    int target = aept_config_is_build_box_target(&ctx->config);
    Queue variants;
    Id p;

    if (s->has_considered) {
        pool->considered = NULL;
        map_free(&s->considered);
    }

    map_init(&s->considered, pool->nsolvables);
    map_setall(&s->considered);
    s->has_considered = 1;
    pool->considered = &s->considered;

    /* On a target: pair, version and architecture of every variant. */
    queue_init(&variants);
    if (target) {
        FOR_POOL_SOLVABLES(p)
        {
            Solvable *sv = pool->solvables + p;
            int is_variant;
            int k;

            if (!is_candidate(s, sv))
                continue;
            k = libc_pair(pool_id2str(pool, sv->name), &is_variant);
            if (k >= 0 && is_variant) {
                queue_push2(&variants, k, sv->evr);
                queue_push(&variants, sv->arch);
            }
        }
    }

    FOR_POOL_SOLVABLES(p)
    {
        Solvable *sv = pool->solvables + p;
        int is_variant;
        int k, i;

        if (!is_candidate(s, sv))
            continue;
        k = libc_pair(pool_id2str(pool, sv->name), &is_variant);
        if (k < 0)
            continue;

        if (!target) {
            if (is_variant)
                MAPCLR(&s->considered, p);
            continue;
        }

        if (is_variant)
            continue;

        for (i = 0; i < variants.count; i += 3) {
            if (variants.elements[i] == k && variants.elements[i + 1] == sv->evr &&
                variants.elements[i + 2] == sv->arch) {
                MAPCLR(&s->considered, p);
                break;
            }
        }
    }

    queue_free(&variants);
}

void aept_solver_createwhatprovides(struct aept_ctx *ctx)
{
    consider_matching_libc(ctx);
    pool_createwhatprovides(ctx->solver->pool);
}

/* Whether a package of this name comes from a repository, among those
 * the solver may take or among all of them. */
static int has_candidate(aept_solver_t *s, const char *name, int considered_only)
{
    Pool *pool = s->pool;
    Id nameid = pool_str2id(pool, name, 0);
    Id p;

    if (!nameid)
        return 0;

    FOR_POOL_SOLVABLES(p)
    {
        Solvable *sv = pool->solvables + p;

        if (sv->name != nameid || !is_candidate(s, sv))
            continue;
        if (!considered_only || !pool->considered || MAPTST(pool->considered, p))
            return 1;
    }

    return 0;
}

/*
 * The job for a package asked for by name, which is by provide, as for
 * every name -- except for the names of a libc pair.  The clean name
 * stands for the libc that belongs in the root, and is asked for by the
 * name of that package, so that one installed of the other kind is
 * replaced rather than taken as providing it.  The variant asked for
 * outside a build-box target is refused in words: "nothing provides"
 * would not say why.  Returns the selection, SOLVER_SOLVABLE_NAME or
 * SOLVER_SOLVABLE_PROVIDES, with *id set to the name to go with it, or
 * -1 after the refusal.
 */
static int libc_request(struct aept_ctx *ctx, const char *name, Id *id)
{
    aept_solver_t *s = ctx->solver;
    int target = aept_config_is_build_box_target(&ctx->config);
    int is_variant;
    int k = libc_pair(name, &is_variant);
    const char *want;

    *id = pool_str2id(s->pool, name, 1);

    if (k < 0)
        return SOLVER_SOLVABLE_PROVIDES;

    if (is_variant && !target) {
        if (!has_candidate(s, name, 0))
            return SOLVER_SOLVABLE_PROVIDES;
        aept_log_error("'%s' is the variant of '%s' for build-box targets, and this root is not "
                       "one; to install it anyway, give its package file",
                       name, libc_pairs[k].clean);
        return -1;
    }

    want = target ? libc_pairs[k].variant : libc_pairs[k].clean;
    if (!has_candidate(s, want, 1))
        return SOLVER_SOLVABLE_PROVIDES;

    *id = pool_str2id(s->pool, want, 1);
    return SOLVER_SOLVABLE_NAME;
}

int aept_solver_init(struct aept_ctx *ctx)
{
    aept_solver_t *s = aept_malloc(sizeof(*s));
    memset(s, 0, sizeof(*s));

    s->pool = pool_create();
    if (!s->pool) {
        aept_log_error("failed to create solver pool");
        free(s);
        return -1;
    }

    /*
     * Ask for Debian semantics explicitly rather than inheriting
     * whatever the libsolv build happens to default to.
     *
     * pool->disttype selects the version comparison function, and the
     * Debian and RPM ones disagree: of the 23,259 adjacent pairs in
     * Debian trixie's version strings, 726 order differently -- "+"
     * being the usual culprit, as in "1.0.1-1" against "1.0+2-1",
     * which Debian calls an upgrade and RPM a downgrade.  A pool left
     * on the wrong one answers "is this newer" wrongly for about 3% of
     * comparisons, which is a wrong upgrade decision, silently.
     *
     * libsolv's own default follows how it was built: Debian's package
     * chooses DEB, an upstream cmake build defaults to RPM.  So this is
     * not something aept can leave to the environment.  A -1 means the
     * library was compiled for one disttype and it is not this one --
     * fatal, because every version comparison after it would be wrong.
     */
    if (pool_setdisttype(s->pool, DISTTYPE_DEB) < 0) {
        aept_log_error("libsolv was built without Debian version semantics\n"
                       "  (build it with -DMULTI_SEMANTICS=ON, or as a Debian-default library)");
        pool_free(s->pool);
        free(s);
        return -1;
    }

    if (ctx->config.narchs > 0) {
        int i;
        size_t len = 0;
        char *archstr;

        for (i = 0; i < ctx->config.narchs; i++)
            len += strlen(ctx->config.archs[i]) + 1;

        archstr = aept_malloc(len);
        archstr[0] = '\0';

        for (i = 0; i < ctx->config.narchs; i++) {
            if (i > 0)
                strcat(archstr, ":");
            strcat(archstr, ctx->config.archs[i]);
        }

        pool_setarch(s->pool, archstr);
        free(archstr);
    } else {
        pool_setarch(s->pool, "noarch");
    }

    ctx->solver = s;
    return 0;
}

int aept_solver_load_repo(struct aept_ctx *ctx, const char *name, FILE *fp, int source_index)
{
    aept_solver_t *s = ctx->solver;
    Repo *repo;

    if (s->nrepos >= AEPT_MAX_REPOS) {
        aept_log_error("too many repositories");
        return -1;
    }

    repo = repo_create(s->pool, name);
    if (!repo) {
        aept_log_error("failed to create repo '%s'", name);
        return -1;
    }

    if (aept_deb_add_packages(repo, fp) < 0) {
        aept_log_error("failed to parse Packages for '%s'", name);
        repo_free(repo, 0);
        return -1;
    }

    s->repos[s->nrepos] = repo;
    s->repo_source_index[s->nrepos] = source_index;
    s->nrepos++;

    return 0;
}

int aept_solver_load_installed(struct aept_ctx *ctx, FILE *fp)
{
    aept_solver_t *s = ctx->solver;

    s->installed_repo = repo_create(s->pool, "@installed");
    if (!s->installed_repo) {
        aept_log_error("failed to create installed repo");
        return -1;
    }

    if (aept_deb_add_packages(s->installed_repo, fp) < 0) {
        aept_log_error("failed to parse status file");
        repo_free(s->installed_repo, 0);
        s->installed_repo = NULL;
        return -1;
    }

    pool_set_installed(s->pool, s->installed_repo);

    return 0;
}

Id aept_solver_load_local(struct aept_ctx *ctx, const char *path)
{
    aept_solver_t *s = ctx->solver;
    char *control;
    Id p;

    if (s->ncmdline >= AEPT_MAX_CMDLINE) {
        aept_log_error("too many local packages");
        return 0;
    }

    if (!s->commandline_repo) {
        s->commandline_repo = repo_create(s->pool, "@commandline");
        if (!s->commandline_repo) {
            aept_log_error("failed to create commandline repo");
            return 0;
        }
    }

    if (aept_ar_read_control(path, &control) < 0)
        return 0;

    p = aept_deb_add_control(s->commandline_repo, control);
    free(control);
    if (!p) {
        aept_log_error("failed to read '%s'", path);
        return 0;
    }

    s->cmdline_entries[s->ncmdline].id = p;
    s->cmdline_entries[s->ncmdline].path = aept_strdup(path);
    s->ncmdline++;

    return p;
}

int aept_solver_is_commandline(aept_solver_t *s, Id p)
{
    Solvable *sv;

    if (!s->commandline_repo)
        return 0;

    sv = pool_id2solvable(s->pool, p);
    return sv->repo == s->commandline_repo;
}

const char *aept_solver_commandline_path(aept_solver_t *s, Id p)
{
    int i;

    for (i = 0; i < s->ncmdline; i++) {
        if (s->cmdline_entries[i].id == p)
            return s->cmdline_entries[i].path;
    }

    return NULL;
}

/*
 * Move the removal of a package that another package in this same
 * transaction takes over to after that package's installation.
 *
 * That is what Debian's Replaces, paired with Conflicts, asks for
 * (Policy 7.6.2): the new package overwrites the old one's files, and
 * what remains of the old package is removed afterwards.  Removing
 * first would take the files away before their replacements arrive, and
 * for a package holding something the rest of the transaction needs --
 * a shell, the core utilities -- the system is unusable in the gap.
 *
 * libsolv orders a conflict's removal first and cannot be asked for the
 * other order: its one primitive for "installs over, then removes" is
 * obsoletes, which also makes the package an update candidate, which is
 * not what Replaces means.  See deb.h.  So the order is aept's own,
 * applied on top of transaction_order() rather than instead of it --
 * every step keeps its place except the removals that must wait, and
 * each of those moves the shortest distance that satisfies the rule.
 *
 * install.c supplies the other half: the fileset it threads into the
 * removal stops it deleting a path that was just handed over.
 */
static void order_takeovers(Transaction *trans)
{
    Pool *pool = trans->pool;
    Queue ordered;
    int *after;
    int i, j, n = trans->steps.count;

    if (n == 0)
        return;

    after = solv_calloc(n, sizeof(*after));

    for (i = 0; i < n; i++) {
        Id ep = trans->steps.elements[i];

        after[i] = -1;
        if (transaction_type(trans, ep,
                             SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL) !=
            SOLVER_TRANSACTION_ERASE)
            continue;

        /* The last install that takes this package over, so a removal
         * claimed by several waits for all of them. */
        for (j = i + 1; j < n; j++) {
            Id ip = trans->steps.elements[j];
            int type = transaction_type(
                trans, ip, SOLVER_TRANSACTION_SHOW_ACTIVE | SOLVER_TRANSACTION_SHOW_ALL);

            if ((type & 0xf0) != SOLVER_TRANSACTION_INSTALL)
                continue;
            /* Only a supersede involves a removal to order: Policy
             * 7.6.1's takeover leaves the other package installed. */
            if (aept_deb_takeover(pool, pool_id2solvable(pool, ip), pool_id2solvable(pool, ep)) ==
                AEPT_TAKEOVER_SUPERSEDE)
                after[i] = j;
        }
    }

    queue_init(&ordered);
    for (i = 0; i < n; i++) {
        if (after[i] < 0)
            queue_push(&ordered, trans->steps.elements[i]);
        for (j = 0; j < n; j++)
            if (after[j] == i)
                queue_push(&ordered, trans->steps.elements[j]);
    }

    if (ordered.count == n) {
        queue_empty(&trans->steps);
        for (i = 0; i < n; i++)
            queue_push(&trans->steps, ordered.elements[i]);
    }

    queue_free(&ordered);
    solv_free(after);
}

/*
 * Keep every protected package installed: one SOLVER_INSTALL job by
 * name for each, so that no transaction can end without it -- not a
 * removal by name, not a conflict the solver would otherwise resolve
 * by removing it, not an upgrade that would have to drop it.  Any
 * version satisfies the job, so it may still be upgraded.  Only names
 * that are installed get a job: a protected name that is not there is
 * not pulled in.
 *
 * Added to every job list rather than checked afterwards, so the
 * solver reports the conflict as a problem naming the package instead
 * of aept discovering a removal in a finished transaction.
 */
static void keep_protected(struct aept_ctx *ctx, Queue *job)
{
    aept_solver_t *s = ctx->solver;
    aept_fileset_t set;
    int i;

    aept_fileset_init(&set);
    aept_status_load_marked(ctx, AEPT_MARK_PROTECTED, &set);

    for (i = 0; i < set.count; i++) {
        Id nameid = pool_str2id(s->pool, set.paths[i], 0);
        Solvable *is;
        Id p;

        if (!nameid || !s->pool->installed)
            continue;

        FOR_REPO_SOLVABLES(s->pool->installed, p, is)
        {
            if (is->name == nameid) {
                queue_push2(job, SOLVER_INSTALL | SOLVER_SOLVABLE_NAME, nameid);
                break;
            }
        }
    }

    aept_fileset_free(&set);
}

static Solver *new_solver(struct aept_ctx *ctx)
{
    Solver *solv = solver_create(ctx->solver->pool);

    if (!solv) {
        aept_log_error("failed to create solver");
        return NULL;
    }

    solver_set_flag(solv, SOLVER_FLAG_ALLOW_UNINSTALL, 1);
    solver_set_flag(solv, SOLVER_FLAG_ALLOW_ARCHCHANGE, 1);

    /*
     * Recommends are off unless asked for.  libsolv satisfies them by
     * default, which would have aept pull in packages nobody named --
     * apt's behaviour, and the wrong one for a tool whose targets are
     * often small.  "option install_recommends 1" restores it.
     */
    solver_set_flag(solv, SOLVER_FLAG_IGNORE_RECOMMENDED, !ctx->config.install_recommends);

    if (ctx->config.allow_downgrade)
        solver_set_flag(solv, SOLVER_FLAG_ALLOW_DOWNGRADE, 1);

    return solv;
}

/* Take one dependency out of the requirements of package p, in place.
 * Returns 1 if p had it, 0 if not. */
static int drop_requirement(Pool *pool, Id p, Id dep)
{
    Solvable *sv = pool_id2solvable(pool, p);
    Id *d;

    if (!sv->repo || !sv->requires)
        return 0;

    for (d = sv->repo->idarraydata + sv->requires; *d; d++) {
        if (*d == dep)
            break;
    }

    if (!*d)
        return 0;

    do {
        d[0] = d[1];
    } while (*d++);

    return 1;
}

/*
 * --force-depends: a dependency that cannot be met does not keep its
 * package out.  libsolv has no switch for that, and for a missing
 * dependency the solutions it offers all leave the package out, the
 * opposite of what the option asks for.  So the requirement itself is
 * taken out of the package, here for every problem that comes from one
 * of the given type, and the caller solves again.  A conflict stays a
 * problem.  Returns how many requirements were dropped.
 */
static int drop_unmet_requirements(Solver *solv, SolverRuleinfo wanted)
{
    Pool *pool = solv->pool;
    Queue rules, info;
    Id problem = 0;
    int i, j, dropped = 0;

    queue_init(&rules);
    queue_init(&info);

    while ((problem = solver_next_problem(solv, problem)) != 0) {
        solver_findallproblemrules(solv, problem, &rules);

        for (i = 0; i < rules.count; i++) {
            solver_allruleinfos(solv, rules.elements[i], &info);

            for (j = 0; j + 3 < info.count; j += 4) {
                SolverRuleinfo type = info.elements[j];
                Id source = info.elements[j + 1];
                Id dep = info.elements[j + 3];

                if (type != wanted)
                    continue;
                if (source <= 0 || !dep || !drop_requirement(pool, source, dep))
                    continue;

                aept_log_warning("ignoring the dependency of %s on %s (--force-depends)",
                                 pool_solvid2str(pool, source), pool_dep2str(pool, dep));
                dropped++;
            }
        }
    }

    queue_free(&info);
    queue_free(&rules);
    return dropped;
}

static int do_solve(struct aept_ctx *ctx, Queue *job, int keep_orderdata)
{
    aept_solver_t *s = ctx->solver;
    int problems;
    Id problem;

    keep_protected(ctx, job);
    aept_solver_createwhatprovides(ctx);

    s->solv = new_solver(ctx);
    if (!s->solv)
        return -1;

    problems = solver_solve(s->solv, job);

    /*
     * A dependency nothing provides first.  "None of the providers can
     * be installed" is often only the consequence of one: a package that
     * requires the C library, while the C library itself waits for a
     * missing dependency.  Once that is dropped, the provider can be
     * installed and the requirement is met.  Every round drops at least
     * one requirement, so this ends.
     */
    while (problems > 0 && ctx->config.force_depends &&
           (drop_unmet_requirements(s->solv, SOLVER_RULE_PKG_NOTHING_PROVIDES_DEP) > 0 ||
            drop_unmet_requirements(s->solv, SOLVER_RULE_PKG_REQUIRES) > 0)) {
        solver_free(s->solv);
        s->solv = new_solver(ctx);
        if (!s->solv)
            return -1;

        problems = solver_solve(s->solv, job);
    }

    if (problems > 0) {
        aept_log_error("dependency problems:");

        problem = 0;
        while ((problem = solver_next_problem(s->solv, problem)) != 0) {
            const char *str = solver_problem2str(s->solv, problem);
            aept_log_error("  - %s", str);
        }

        solver_free(s->solv);
        s->solv = NULL;
        return -1;
    }

    s->trans = solver_create_transaction(s->solv);
    transaction_order(s->trans, keep_orderdata ? SOLVER_TRANSACTION_KEEP_ORDERDATA : 0);
    order_takeovers(s->trans);

    return 0;
}

const char *aept_solver_pin_version(aept_solver_t *s, const char *name)
{
    int i;

    for (i = 0; i < s->npins; i++) {
        if (strcmp(name, s->pins[i].name) == 0)
            return s->pins[i].version;
    }

    return NULL;
}

/*
 * Reorder trans->steps so that user-listed packages are installed in
 * the order they were specified on the command line, pulling in their
 * dependencies just before each one.  Uses libsolv's "roll your own"
 * ordering API (transaction_order_add_choices) which returns the set
 * of packages whose dependencies are already satisfied at each step.
 */
static void reorder_transaction(Transaction *trans, Pool *pool, const char **names, int name_count,
                                const Id *local_ids, int local_count)
{
    Queue choices, ordered;
    Id chosen, *user_ids;
    int i, j, total, best_idx;
    int next_user = 0;
    int user_count = name_count + local_count;

    total = trans->steps.count;

    /* Resolve user-listed names to solvable IDs once up front so
     * the inner loops only do integer comparisons. */
    user_ids = aept_malloc(user_count * sizeof(Id));

    for (i = 0; i < name_count; i++) {
        user_ids[i] = 0;
        for (j = 0; j < total; j++) {
            Id p = trans->steps.elements[j];
            Solvable *s = pool_id2solvable(pool, p);
            if (strcmp(pool_id2str(pool, s->name), names[i]) == 0) {
                user_ids[i] = p;
                break;
            }
        }

        /* Try provides if the name didn't match directly (virtual pkg) */
        if (!user_ids[i]) {
            Id nameid = pool_str2id(pool, names[i], 0);
            if (nameid) {
                Id p, pp;
                FOR_PROVIDES(p, pp, nameid)
                {
                    for (j = 0; j < total; j++) {
                        if (trans->steps.elements[j] == p) {
                            user_ids[i] = p;
                            break;
                        }
                    }
                    if (user_ids[i])
                        break;
                }
            }
        }
    }
    for (i = 0; i < local_count; i++)
        user_ids[name_count + i] = local_ids[i];

    queue_init(&choices);
    queue_init(&ordered);

    /* Seed with packages that have no unsatisfied dependencies */
    transaction_order_add_choices(trans, 0, &choices);

    while (choices.count > 0) {
        best_idx = -1;

        /* Skip user entries that could not be resolved */
        while (next_user < user_count && !user_ids[next_user])
            next_user++;

        /* Pick the next user-listed package if it is available */
        if (next_user < user_count) {
            for (i = 0; i < choices.count; i++) {
                if (choices.elements[i] == user_ids[next_user]) {
                    best_idx = i;
                    next_user++;
                    break;
                }
            }
        }

        /* Otherwise pick the first dependency (non-user-listed) */
        if (best_idx < 0) {
            for (i = 0; i < choices.count; i++) {
                int is_user = 0;
                for (j = next_user; j < user_count; j++) {
                    if (user_ids[j] && choices.elements[i] == user_ids[j]) {
                        is_user = 1;
                        break;
                    }
                }
                if (!is_user) {
                    best_idx = i;
                    break;
                }
            }
        }

        /* Fallback: only later user-listed packages available */
        if (best_idx < 0)
            best_idx = 0;

        chosen = choices.elements[best_idx];
        queue_push(&ordered, chosen);
        queue_delete(&choices, best_idx);

        /* Unlock packages that depended on chosen */
        transaction_order_add_choices(trans, chosen, &choices);
    }

    /*
     * If a dependency cycle prevented transaction_order_add_choices
     * from releasing all packages, fall back to the original ordering
     * produced by transaction_order rather than silently dropping
     * cycle members.
     */
    if (ordered.count == total) {
        queue_empty(&trans->steps);
        for (i = 0; i < ordered.count; i++)
            queue_push(&trans->steps, ordered.elements[i]);
    }

    queue_free(&choices);
    queue_free(&ordered);
    free(user_ids);
    transaction_free_orderdata(trans);
}

int aept_solver_resolve_install(struct aept_ctx *ctx, const char **names, int count,
                                const Id *local_ids, int local_count)
{
    aept_solver_t *s = ctx->solver;
    Pool *pool = s->pool;
    Queue job;
    int i, r;

    /*
     * The whatprovides index must exist before the job is built, not
     * only before it is solved: the pin branch below walks
     * FOR_PROVIDES to find the pinned version, and libsolv's lookup
     * dereferences an index that does not exist yet -- the segfault
     * that sat here until the first test ever pinned a version.
     * do_solve() creates it again after the commandline repo is
     * final, which is cheap and keeps that path self-sufficient.
     */
    aept_solver_createwhatprovides(ctx);

    queue_init(&job);

    /*
     * An empty job list means "upgrade everything" — that is how
     * aept_upgrade() requests a full upgrade.  Callers that filtered a
     * user-supplied list down to nothing must therefore not reach this
     * function; aept_op_install() stops short of it in that case.
     */
    if ((names == NULL || count == 0) && (local_ids == NULL || local_count == 0)) {
        /* upgrade all */
        queue_push2(&job, SOLVER_UPDATE | SOLVER_SOLVABLE_ALL, 0);

        /* lock pinned packages to prevent upgrade */
        for (i = 0; i < s->npins; i++) {
            Id nameid = pool_str2id(s->pool, s->pins[i].name, 0);
            if (nameid)
                queue_push2(&job, SOLVER_LOCK | SOLVER_SOLVABLE_NAME, nameid);
        }
    } else {
        for (i = 0; i < count; i++) {
            const char *pin_ver = aept_solver_pin_version(s, names[i]);

            if (pin_ver) {
                Id nameid = pool_str2id(s->pool, names[i], 0);
                Id target = 0;

                if (nameid) {
                    Id p, pp;
                    FOR_PROVIDES(p, pp, nameid)
                    {
                        Solvable *sv = pool_id2solvable(s->pool, p);
                        if (sv->repo == s->pool->installed)
                            continue;
                        if (pool_evrcmp_str(s->pool, pool_id2str(s->pool, sv->evr), pin_ver,
                                            EVRCMP_COMPARE) == 0) {
                            target = p;
                            break;
                        }
                    }
                }

                if (target) {
                    queue_push2(&job, SOLVER_INSTALL | SOLVER_SOLVABLE, target);
                } else {
                    aept_log_warning("pinned version '%s' of '%s' not found "
                                     "in any repository, installing best "
                                     "available",
                                     pin_ver, names[i]);
                    Id id = pool_str2id(s->pool, names[i], 1);
                    queue_push2(&job, SOLVER_INSTALL | SOLVER_SOLVABLE_PROVIDES, id);
                }
            } else {
                Id id;
                int how = libc_request(ctx, names[i], &id);

                if (how < 0) {
                    queue_free(&job);
                    return -1;
                }
                queue_push2(&job, SOLVER_INSTALL | how, id);
            }
        }

        for (i = 0; i < local_count; i++) {
            /*
             * An explicit solvable is carried out by libsolv whatever
             * SOLVER_FLAG_ALLOW_DOWNGRADE says -- the flag gates the
             * solver's own choices, and this is not one.  So the gate
             * has to be here: a local file older than what is
             * installed is refused unless the flag was given, or a
             * sideloaded package silently reintroduces whatever the
             * newer version fixed.  Same-version is not affected; that
             * is the "already installed" path in install.c.
             */
            if (!ctx->config.allow_downgrade) {
                Solvable *sv = pool_id2solvable(pool, local_ids[i]);
                const char *sv_name = pool_id2str(pool, sv->name);
                const char *sv_evr = pool_id2str(pool, sv->evr);
                const char *inst_evr = aept_solver_installed_version(s, sv_name);

                if (inst_evr && pool_evrcmp_str(pool, sv_evr, inst_evr, EVRCMP_COMPARE) < 0) {
                    aept_log_error("'%s' is a downgrade: %s is installed, the file carries %s "
                                   "(use --allow-downgrade)",
                                   sv_name, inst_evr, sv_evr);
                    queue_free(&job);
                    return -1;
                }
            }
            queue_push2(&job, SOLVER_INSTALL | SOLVER_SOLVABLE, local_ids[i]);
        }
    }

    r = do_solve(ctx, &job, count > 0 || local_count > 0);
    if (r == 0 && (count > 0 || local_count > 0)) {
        reorder_transaction(s->trans, s->pool, names, count, local_ids, local_count);
        /* reorder_transaction rebuilds the step list from libsolv's
         * choices, so the takeover rule is applied again on top: it has
         * to be the last word on the order. */
        order_takeovers(s->trans);
    }

    queue_free(&job);

    return r;
}

int aept_solver_resolve_remove(struct aept_ctx *ctx, const char **names, int count)
{
    aept_solver_t *s = ctx->solver;
    Queue job;
    int i, r;

    queue_init(&job);

    for (i = 0; i < count; i++) {
        Id id = pool_str2id(s->pool, names[i], 1);
        queue_push2(&job, SOLVER_ERASE | SOLVER_SOLVABLE_PROVIDES, id);
    }

    r = do_solve(ctx, &job, 0);
    queue_free(&job);

    return r;
}

Transaction *aept_solver_transaction(aept_solver_t *s)
{
    return s->trans;
}

Pool *aept_solver_pool(aept_solver_t *s)
{
    return s->pool;
}

int aept_solver_solvable_source_index(aept_solver_t *s, Id p)
{
    Solvable *sv = pool_id2solvable(s->pool, p);
    int i;

    for (i = 0; i < s->nrepos; i++) {
        if (sv->repo == s->repos[i])
            return s->repo_source_index[i];
    }

    return -1;
}

Id aept_solver_find_available(aept_solver_t *s, const char *name)
{
    Pool *pool = s->pool;
    Id nameid = pool_str2id(pool, name, 0);
    Id best = 0;
    Id p, pp;

    if (!nameid)
        return 0;

    FOR_PROVIDES(p, pp, nameid)
    {
        Solvable *sv = pool_id2solvable(pool, p);

        if (sv->repo == pool->installed)
            continue;

        if (!best ||
            pool_evrcmp(pool, pool_id2solvable(pool, best)->evr, sv->evr, EVRCMP_COMPARE) < 0) {
            best = p;
        }
    }

    return best;
}

void aept_solver_add_pin(aept_solver_t *s, const char *name, const char *version)
{
    s->npins++;
    s->pins = aept_realloc(s->pins, s->npins * sizeof(aept_pin_entry_t));
    s->pins[s->npins - 1].name = aept_strdup(name);
    s->pins[s->npins - 1].version = aept_strdup(version);
}

void aept_solver_clear_pins(aept_solver_t *s)
{
    int i;

    for (i = 0; i < s->npins; i++) {
        free(s->pins[i].name);
        free(s->pins[i].version);
    }
    free(s->pins);
    s->pins = NULL;
    s->npins = 0;
}

const char *aept_solver_installed_version(aept_solver_t *s, const char *name)
{
    if (!s->pool || !s->pool->installed)
        return NULL;

    Id p;
    Solvable *sv;

    FOR_REPO_SOLVABLES(s->pool->installed, p, sv)
    {
        if (strcmp(pool_id2str(s->pool, sv->name), name) == 0)
            return pool_id2str(s->pool, sv->evr);
    }

    return NULL;
}

void aept_solver_fini(struct aept_ctx *ctx)
{
    aept_solver_t *s = ctx->solver;
    int i;

    if (!s)
        return;

    aept_solver_clear_pins(s);

    if (s->trans) {
        transaction_free(s->trans);
        s->trans = NULL;
    }

    if (s->solv) {
        solver_free(s->solv);
        s->solv = NULL;
    }

    if (s->pool) {
        s->pool->considered = NULL;
        pool_free(s->pool);
        s->pool = NULL;
    }

    if (s->has_considered)
        map_free(&s->considered);

    for (i = 0; i < s->ncmdline; i++)
        free(s->cmdline_entries[i].path);

    free(s);
    ctx->solver = NULL;
}
