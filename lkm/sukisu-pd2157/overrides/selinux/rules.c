#include "linux/rcupdate.h"
#include "security.h"
#include <linux/uaccess.h>
#include <linux/types.h>
#include <linux/version.h>
#include <linux/lockdep.h>
#include <linux/flex_array.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "uapi/selinux.h"
#include "klog.h" // IWYU pragma: keep
#include "selinux.h"
#include "sepolicy.h"
#include "ss/services.h"
#include "linux/lsm_audit.h" // IWYU pragma: keep
#include "xfrm.h"

/* 4.19: selinux_state is not exported; compat/shims419.c resolves the address
 * through kallsyms.  Use the accessor instead of the symbol itself. */
#define selinux_state (*ksu_selinux_state_get())

struct selinux_policy *backup_sepolicy;
extern int ksu_progress;
extern int stop_at;
extern void ksu_mark_progress(int n);
#define RSTEP(n) do { ksu_mark_progress((n)); if (stop_at == (n)) return; } while (0)

#define SELINUX_POLICY_INSTEAD_SELINUX_SS

#define ALL NULL

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
_Static_assert(sizeof(struct policydb) == 0x1f0,
	       "PD2157 policydb ABI size changed from the device image");
_Static_assert(offsetof(struct policydb, te_avtab) == 0xf0,
	       "PD2157 policydb.te_avtab offset changed from the device image");
_Static_assert(offsetof(struct selinux_ss, policy_rwlock) == 0x1f8,
	       "PD2157 selinux_ss.policy_rwlock offset changed from the device image");
_Static_assert(offsetof(struct selinux_ss, latest_granting) == 0x200,
	       "PD2157 selinux_ss.latest_granting offset changed from the device image");
#endif

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0))
extern int avc_ss_reset(u32 seqno);
#else
extern int avc_ss_reset(struct selinux_avc *avc, u32 seqno);
#endif
// reset avc cache table, otherwise the new rules will not take effect if already denied
static void reset_avc_cache(u32 seqno)
{
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0))
    avc_ss_reset(seqno);
    selnl_notify_policyload(seqno);
    selinux_status_update_policyload(seqno);
#else
    struct selinux_avc *avc = selinux_state.avc;
    avc_ss_reset(avc, seqno);
    selnl_notify_policyload(seqno);
    selinux_status_update_policyload(&selinux_state, seqno);
#endif
    selinux_xfrm_notify_policyload();
}

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
/*
 * The 4.19 SELinux policy lock is an irq-safe spinlock.  avtab_insert_nonunique()
 * allocates from a slab cache with GFP_KERNEL, so it must not run while that
 * lock is held.  Build the one new avtab node in a throw-away policydb first,
 * then splice that already-allocated node into the live avtab under the lock.
 */
static u32 ksu_avtab_hash_419(const struct avtab_key *keyp, u32 mask)
{
    static const u32 c1 = 0xcc9e2d51;
    static const u32 c2 = 0x1b873593;
    u32 hash = 0;

#define ksu_avtab_mix_419(input)                         \
    do {                                                 \
        u32 v = (input);                                 \
        v *= c1;                                         \
        v = (v << 15) | (v >> 17);                       \
        v *= c2;                                         \
        hash ^= v;                                       \
        hash = (hash << 13) | (hash >> 19);              \
        hash = hash * 5 + 0xe6546b64U;                   \
    } while (0)

    ksu_avtab_mix_419(keyp->target_class);
    ksu_avtab_mix_419(keyp->target_type);
    ksu_avtab_mix_419(keyp->source_type);
#undef ksu_avtab_mix_419

    hash ^= hash >> 16;
    hash *= 0x85ebca6bU;
    hash ^= hash >> 13;
    hash *= 0xc2b2ae35U;
    hash ^= hash >> 16;
    return hash & mask;
}

/* Return the next node before which @key belongs in the bucket. */
static struct avtab_node *ksu_avtab_insert_pos_419(struct avtab *tab, u32 bucket,
                                                  const struct avtab_key *key,
                                                  struct avtab_node **prev)
{
    struct avtab_node *cur;
    u16 specified = key->specified & ~(AVTAB_ENABLED | AVTAB_ENABLED_OLD);

    *prev = NULL;
    for (cur = flex_array_get_ptr(tab->htable, bucket); cur;
         *prev = cur, cur = cur->next) {
        if (key->source_type == cur->key.source_type &&
            key->target_type == cur->key.target_type &&
            key->target_class == cur->key.target_class &&
            (specified & cur->key.specified))
            break;
        if (key->source_type < cur->key.source_type)
            break;
        if (key->source_type == cur->key.source_type &&
            key->target_type < cur->key.target_type)
            break;
        if (key->source_type == cur->key.source_type &&
            key->target_type == cur->key.target_type &&
            key->target_class < cur->key.target_class)
            break;
    }
    return cur;
}

static u32 ksu_apply_binder_rule_419(struct selinux_ss *ss,
                                     const char *source, const char *target)
{
    struct policydb shadow;
    struct avtab_node *prepared, *cur, *prev;
    struct avtab_key key;
    u32 delta, bucket, seqno = 0;
    bool changed = false, inserted = false, matched = false;
    int ret;

    memset(&shadow, 0, sizeof(shadow));
    shadow = ss->policydb;
    memset(&shadow.te_avtab, 0, sizeof(shadow.te_avtab));
    ret = avtab_alloc(&shadow.te_avtab, 1);
    if (ret) {
        pr_err("KernelSU: 4.19 policy staging: avtab_alloc failed: %d\n", ret);
        return 0;
    }

    if (!ksu_allow(&shadow, source, target, "binder", "call") ||
        !ksu_allow(&shadow, source, target, "binder", "transfer")) {
        pr_err("KernelSU: 4.19 policy staging failed to resolve %s -> %s binder rule\n",
               source, target);
        avtab_destroy(&shadow.te_avtab);
        return 0;
    }

    /*
     * avtab_alloc(..., 1) creates two buckets (nslot == 2, mask == 1), and
     * avtab_insert_nonunique() puts the staged node in the bucket chosen by
     * avtab_hash().  It is therefore not necessarily bucket 0; walk the whole
     * table and require exactly one node.
     */
    prepared = NULL;
    for (bucket = 0; bucket < shadow.te_avtab.nslot; bucket++) {
        struct avtab_node *node;

        for (node = flex_array_get_ptr(shadow.te_avtab.htable, bucket); node;
             node = node->next) {
            if (prepared) {
                pr_err("KernelSU: 4.19 policy staging produced multiple avtab nodes\n");
                avtab_destroy(&shadow.te_avtab);
                return 0;
            }
            prepared = node;
        }
    }
    if (!prepared || shadow.te_avtab.nel != 1) {
        pr_err("KernelSU: 4.19 policy staging produced %u node(s), expected 1\n",
               shadow.te_avtab.nel);
        avtab_destroy(&shadow.te_avtab);
        return 0;
    }

    /* Catch a silent staging mismatch before taking the live policydb lock. */
    {
        struct type_datum *src = hashtab_search(shadow.p_types.table, source);
        struct type_datum *tgt = hashtab_search(shadow.p_types.table, target);
        struct class_datum *cls = hashtab_search(shadow.p_classes.table, "binder");
        struct perm_datum *p_call = NULL, *p_xfer = NULL;
        u32 want;

        if (cls) {
            p_call = hashtab_search(cls->permissions.table, "call");
            if (!p_call && cls->comdatum)
                p_call = hashtab_search(cls->comdatum->permissions.table, "call");
            p_xfer = hashtab_search(cls->permissions.table, "transfer");
            if (!p_xfer && cls->comdatum)
                p_xfer = hashtab_search(cls->comdatum->permissions.table, "transfer");
        }
        if (!src || !tgt || !cls || !p_call || !p_xfer) {
            pr_err("KernelSU: 4.19 policy staging: expected symbols missing\n");
            avtab_destroy(&shadow.te_avtab);
            return 0;
        }
        want = (1U << (p_call->value - 1)) | (1U << (p_xfer->value - 1));
        if (prepared->key.source_type != src->value ||
            prepared->key.target_type != tgt->value ||
            prepared->key.target_class != cls->value ||
            !(prepared->key.specified & AVTAB_ALLOWED) ||
            (prepared->datum.u.data & want) != want) {
            pr_err("KernelSU: 4.19 policy staging mismatch key=%u/%u/%u spec=%x data=%x want=%x\n",
                   prepared->key.source_type, prepared->key.target_type,
                   prepared->key.target_class, prepared->key.specified,
                   prepared->datum.u.data, want);
            avtab_destroy(&shadow.te_avtab);
            return 0;
        }
    }

    delta = shadow.len - ss->policydb.len;
    key = prepared->key;

    write_lock_irq(&ss->policy_rwlock);
    bucket = ksu_avtab_hash_419(&key, ss->policydb.te_avtab.mask);
    cur = ksu_avtab_insert_pos_419(&ss->policydb.te_avtab, bucket, &key, &prev);
    if (cur && cur->key.source_type == key.source_type &&
        cur->key.target_type == key.target_type &&
        cur->key.target_class == key.target_class &&
        (cur->key.specified & key.specified)) {
        u32 old = cur->datum.u.data;

        matched = true;
        cur->datum.u.data |= prepared->datum.u.data;
        changed = cur->datum.u.data != old;
    } else {
        prepared->next = cur;
        if (prev) {
            prev->next = prepared;
            ret = 0;
        } else {
            /* The policy was preallocated at boot, but a sparse bucket may
             * still need one page.  GFP_ATOMIC keeps this path lock-safe. */
            ret = flex_array_put_ptr(ss->policydb.te_avtab.htable,
                                     bucket, prepared, GFP_ATOMIC);
        }
        if (!ret) {
            ss->policydb.te_avtab.nel++;
            ss->policydb.len += delta;
            changed = true;
            inserted = true;
        } else {
            pr_err("KernelSU: 4.19 policy insert failed: %d\n", ret);
        }
    }
    /* Even an equal node is re-asserted: bumping the sequence forces 154's
     * avc_ss_reset() path to invalidate any cached denial for this pair. */
    if (changed || matched)
        seqno = ++ss->latest_granting;
    write_unlock_irq(&ss->policy_rwlock);

    if (inserted) {
        /* The live node must outlive the temporary avtab that allocated it. */
        flex_array_free(shadow.te_avtab.htable);
    } else {
        avtab_destroy(&shadow.te_avtab);
    }
    if (changed || matched)
        pr_info("KernelSU: 4.19 binder policy %s -> %s staged (%s), seqno=%u\n",
                source, target,
                inserted ? "inserted" : (changed ? "updated" : "already-present"),
                seqno);
    return seqno;
}

static const struct {
    const char *source;
    const char *target;
} ksu_binder_rules_419[] = {
    /* Manager UI -> short-lived KsuService running in u:r:kernel:s0. */
    { "untrusted_app", "kernel" },
    /* KsuService uses PackageManager and system services over Binder. */
    { "kernel", "system_server" },
    { "system_server", "kernel" },
    /* ServiceManager lookup and its synchronous replies. */
    { "kernel", "servicemanager" },
    { "servicemanager", "kernel" },
};
#endif

void apply_kernelsu_rules()
{
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    struct selinux_policy *pol, *old_pol;
#endif
    struct policydb *db;
#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
    struct selinux_ss *ss;
    u32 seqno, latest_seqno = 0;
    unsigned int i, applied = 0;
#endif
    RSTEP(100);

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 7, 0)
    /*
     * The 4.19 module keeps the root service in u:r:kernel:s0.  The
     * upstream full-policy pass adds new types and can stall on this
     * vendor policydb, so apply only the minimal Binder call/transfer pairs
     * needed by Manager, its kernel-domain root service, system_server, and
     * servicemanager.
     */
    ksu_mark_progress(150);
    if (stop_at == 150)
        return;

    ss = selinux_state.ss;
    for (i = 0; i < ARRAY_SIZE(ksu_binder_rules_419); i++) {
        seqno = ksu_apply_binder_rule_419(ss, ksu_binder_rules_419[i].source,
                                          ksu_binder_rules_419[i].target);
        if (seqno) {
            latest_seqno = seqno;
            applied++;
        } else {
            pr_warn("failed to add %s -> %s binder call/transfer\n",
                    ksu_binder_rules_419[i].source,
                    ksu_binder_rules_419[i].target);
        }
    }
    pr_info("KernelSU: 4.19 binder policy applied %u/%u rules\n",
            applied, (unsigned int)ARRAY_SIZE(ksu_binder_rules_419));
    ksu_mark_progress(153);
    if (stop_at == 153)
        return;
    if (latest_seqno)
        reset_avc_cache(latest_seqno);
    ksu_mark_progress(154);
    return;
#endif

    if (!getenforce()) {
        pr_info("SELinux permissive or disabled, apply rules!\n");
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    mutex_lock(&selinux_state.policy_mutex);

    old_pol = rcu_dereference_protected(selinux_state.policy, lockdep_is_held(&selinux_state.policy_mutex));
    backup_sepolicy = ksu_dup_sepolicy(old_pol);
    if (IS_ERR(backup_sepolicy)) {
        pr_err("failed to create backup sepolicy: %ld\n", PTR_ERR(backup_sepolicy));
        backup_sepolicy = NULL;
    } else {
        backup_sepolicy->sidtab = kzalloc(sizeof(*backup_sepolicy->sidtab), GFP_KERNEL);
        if (!backup_sepolicy->sidtab) {
            pr_err("failed to alloc backup sidtab\n");
            ksu_destroy_sepolicy(backup_sepolicy);
            backup_sepolicy = NULL;
        } else {
            int ret = policydb_load_isids(&backup_sepolicy->policydb, backup_sepolicy->sidtab);
            if (ret) {
                pr_err("failed to load isids for backup sepolicy: %d!\n", ret);
                kfree(backup_sepolicy->sidtab);
                ksu_destroy_sepolicy(backup_sepolicy);
                backup_sepolicy = NULL;
            } else {
                pr_info("backup sepolicy success! latest_granting=%d\n", backup_sepolicy->latest_granting);
            }
        }
    }
    pol = ksu_dup_sepolicy(old_pol);
    if (IS_ERR(pol)) {
        pr_err("failed to dup selinux_policy: %ld\n", PTR_ERR(pol));
        goto out_unlock;
    }

    db = &pol->policydb;

    pol->latest_granting = old_pol->latest_granting + 1;
    if (!ksu_set_original_types(db, &old_pol->policydb, pol->latest_granting))
        pr_warn("failed to save original type metadata, use backup lookups\n");
#else
    /*
     * 4.19: no policy copy.  The rules below only add types and allow
     * rules, so editing the live policydb is safe; hold the RCU read lock
     * (same locking the kernel uses for policy reads) across the edits.
     */
    rcu_read_lock();
    db = &rcu_dereference(selinux_state.ss)->policydb;
    pr_info("applying rules to the live policydb (4.19)\n");
#endif

    ksu_type(db, KERNEL_SU_DOMAIN, "domain");
    RSTEP(101);
    ksu_permissive(db, KERNEL_SU_DOMAIN);
    RSTEP(102);
    ksu_typeattribute(db, KERNEL_SU_DOMAIN, "mlstrustedsubject");
    RSTEP(103);
    ksu_typeattribute(db, KERNEL_SU_DOMAIN, "netdomain");
    RSTEP(104);
    ksu_typeattribute(db, KERNEL_SU_DOMAIN, "bluetoothdomain");
    RSTEP(105);

    // Create unconstrained file type
    ksu_type(db, KERNEL_SU_FILE, "file_type");
    RSTEP(106);
    ksu_typeattribute(db, KERNEL_SU_FILE, "mlstrustedobject");
    RSTEP(107);
    ksu_allow(db, "domain", KERNEL_SU_FILE, ALL, ALL);
    RSTEP(108);

    // allow all!
    ksu_allow(db, KERNEL_SU_DOMAIN, ALL, ALL, ALL);
    RSTEP(109);

    // allow us do any ioctl
    if (db->policyvers >= POLICYDB_VERSION_XPERMS_IOCTL) {
        ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "blk_file", ALL);
        RSTEP(110);
        ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "fifo_file", ALL);
        RSTEP(111);
        ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "chr_file", ALL);
        RSTEP(112);
        ksu_allowxperm(db, KERNEL_SU_DOMAIN, ALL, "file", ALL);
        RSTEP(113);
    }

    // our ksud triggered by init
    ksu_allow(db, "init", KERNEL_SU_DOMAIN, ALL, ALL);
    RSTEP(114);

    // copied from Magisk rules
    // suRights
    ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "dir", "search");
    RSTEP(115);
    ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "dir", "read");
    RSTEP(116);
    ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "file", "open");
    RSTEP(117);
    ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "file", "read");
    RSTEP(118);
    ksu_allow(db, "servicemanager", KERNEL_SU_DOMAIN, "process", "getattr");
    RSTEP(119);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "process", "sigchld");
    RSTEP(120);

    // allowLog
    ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "dir", "search");
    RSTEP(121);
    ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "read");
    RSTEP(122);
    ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "open");
    RSTEP(123);
    ksu_allow(db, "logd", KERNEL_SU_DOMAIN, "file", "getattr");
    RSTEP(124);

    // dumpsys, send fd
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fd", "use");
    RSTEP(125);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "write");
    RSTEP(126);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "read");
    RSTEP(127);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "open");
    RSTEP(128);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "fifo_file", "getattr");
    RSTEP(129);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "read");
    RSTEP(130);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "write");
    RSTEP(131);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "connectto");
    RSTEP(132);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "getopt");
    RSTEP(133);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "unix_stream_socket", "getattr");
    RSTEP(134);

    // use memfd created by su domain
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "execute");
    RSTEP(135);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "getattr");
    RSTEP(136);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "map");
    RSTEP(137);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "read");
    RSTEP(138);
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "memfd_file", "write");
    RSTEP(139);

    // bootctl
    ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "dir", "search");
    RSTEP(140);
    ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "file", "read");
    RSTEP(141);
    ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "file", "open");
    RSTEP(142);
    ksu_allow(db, "hwservicemanager", KERNEL_SU_DOMAIN, "process", "getattr");
    RSTEP(143);

    // Allow all binder transactions
    ksu_allow(db, "domain", KERNEL_SU_DOMAIN, "binder", ALL);
    RSTEP(144);

    // Allow system server kill su process
    ksu_allow(db, "system_server", KERNEL_SU_DOMAIN, "process", "getpgid");
    RSTEP(145);
    ksu_allow(db, "system_server", KERNEL_SU_DOMAIN, "process", "sigkill");
    RSTEP(146);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    rcu_assign_pointer(selinux_state.policy, pol);
    synchronize_rcu();
    ksu_destroy_sepolicy(old_pol);

    reset_avc_cache(pol->latest_granting);
    RSTEP(147);
out_unlock:
    mutex_unlock(&selinux_state.policy_mutex);
#else
    rcu_read_unlock();
    RSTEP(148);
    /* drop AVC entries cached against the old rules */
    reset_avc_cache(0);
    RSTEP(149);
#endif
}


#define KSU_SEPOLICY_MAX_BATCH_SIZE (8U * 1024U * 1024U)
#define KSU_SEPOLICY_MAX_ARGS 5

struct sepol_data {
    u32 cmd;
    u32 subcmd;
};

struct sepol_batch_cursor {
    const u8 *cur;
    const u8 *end;
};

static size_t sepol_remaining(const struct sepol_batch_cursor *cursor)
{
    return (size_t)(cursor->end - cursor->cur);
}

static int sepol_read_cmd_header(struct sepol_batch_cursor *cursor, struct sepol_data *header)
{
    if (sepol_remaining(cursor) < sizeof(*header)) {
        return -EINVAL;
    }

    memcpy(header, cursor->cur, sizeof(*header));
    cursor->cur += sizeof(*header);

    return 0;
}

static int sepol_read_string(struct sepol_batch_cursor *cursor, const char **out)
{
    u32 len;
    const char *str;

    if (sepol_remaining(cursor) < sizeof(len)) {
        return -EINVAL;
    }

    memcpy(&len, cursor->cur, sizeof(len));
    cursor->cur += sizeof(len);

    if (len >= sepol_remaining(cursor)) {
        return -EINVAL;
    }

    str = (const char *)cursor->cur;
    if (memchr(str, '\0', len) != NULL || str[len] != '\0') {
        return -EINVAL;
    }

    cursor->cur += len + 1;
    if (len == 0) {
        *out = ALL;
        return 0;
    }

    *out = str;
    return 0;
}

static int sepol_require_not_all(const char *value, const char *name)
{
    if (value != ALL) {
        return 0;
    }

    pr_err("sepol: %s cannot be ALL.\n", name);
    return -EINVAL;
}

static int sepol_expected_argc(u32 cmd)
{
    switch (cmd) {
    case KSU_SEPOLICY_CMD_NORMAL_PERM:
        return 4;
    case KSU_SEPOLICY_CMD_XPERM:
        return 5;
    case KSU_SEPOLICY_CMD_TYPE_STATE:
        return 1;
    case KSU_SEPOLICY_CMD_TYPE:
    case KSU_SEPOLICY_CMD_TYPE_ATTR:
        return 2;
    case KSU_SEPOLICY_CMD_ATTR:
        return 1;
    case KSU_SEPOLICY_CMD_TYPE_TRANSITION:
        return 5;
    case KSU_SEPOLICY_CMD_TYPE_CHANGE:
        return 4;
    case KSU_SEPOLICY_CMD_GENFSCON:
        return 3;
    default:
        return -EINVAL;
    }
}

static int apply_one_sepolicy_cmd(struct policydb *db, const struct sepol_data *header, const char **args)
{
    bool success = false;
    int ret;

    switch (header->cmd) {
    case KSU_SEPOLICY_CMD_NORMAL_PERM:
        if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_ALLOW) {
            success = ksu_allow(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_DENY) {
            success = ksu_deny(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_AUDITALLOW) {
            success = ksu_auditallow(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_NORMAL_PERM_DONTAUDIT) {
            success = ksu_dontaudit(db, args[0], args[1], args[2], args[3]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return success ? 0 : -EINVAL;

    case KSU_SEPOLICY_CMD_XPERM:
        ret = sepol_require_not_all(args[3], "operation");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[4], "perm_set");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_ALLOW) {
            success = ksu_allowxperm(db, args[0], args[1], args[2], args[4]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_AUDITALLOW) {
            success = ksu_auditallowxperm(db, args[0], args[1], args[2], args[4]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_XPERM_DONTAUDIT) {
            success = ksu_dontauditxperm(db, args[0], args[1], args[2], args[4]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return success ? 0 : -EINVAL;

    case KSU_SEPOLICY_CMD_TYPE_STATE:
        ret = sepol_require_not_all(args[0], "type");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_STATE_PERMISSIVE) {
            success = ksu_permissive(db, args[0]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_STATE_ENFORCE) {
            success = ksu_enforce(db, args[0]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return success ? 0 : -EINVAL;

    case KSU_SEPOLICY_CMD_TYPE:
    case KSU_SEPOLICY_CMD_TYPE_ATTR:
        ret = sepol_require_not_all(args[0], "type");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "attribute");
        if (ret < 0) {
            return ret;
        }

        if (header->cmd == KSU_SEPOLICY_CMD_TYPE) {
            success = ksu_type(db, args[0], args[1]);
        } else {
            success = ksu_typeattribute(db, args[0], args[1]);
        }
        if (!success) {
            pr_err("sepol: %d failed.\n", header->cmd);
            return -EINVAL;
        }
        return 0;

    case KSU_SEPOLICY_CMD_ATTR:
        ret = sepol_require_not_all(args[0], "attribute");
        if (ret < 0) {
            return ret;
        }

        if (!ksu_attribute(db, args[0])) {
            pr_err("sepol: %d failed.\n", header->cmd);
            return -EINVAL;
        }
        return 0;

    case KSU_SEPOLICY_CMD_TYPE_TRANSITION: {
        const char *object = ALL;

        ret = sepol_require_not_all(args[0], "src");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "tgt");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "cls");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[3], "default_type");
        if (ret < 0) {
            return ret;
        }

        object = args[4];

        success = ksu_type_transition(db, args[0], args[1], args[2], args[3], object);
        return success ? 0 : -EINVAL;
    }

    case KSU_SEPOLICY_CMD_TYPE_CHANGE:
        ret = sepol_require_not_all(args[0], "src");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "tgt");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "cls");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[3], "default_type");
        if (ret < 0) {
            return ret;
        }

        if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_CHANGE_CHANGE) {
            success = ksu_type_change(db, args[0], args[1], args[2], args[3]);
        } else if (header->subcmd == KSU_SEPOLICY_SUBCMD_TYPE_CHANGE_MEMBER) {
            success = ksu_type_member(db, args[0], args[1], args[2], args[3]);
        } else {
            pr_err("sepol: unknown subcmd: %d\n", header->subcmd);
        }
        return success ? 0 : -EINVAL;

    case KSU_SEPOLICY_CMD_GENFSCON:
        ret = sepol_require_not_all(args[0], "name");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[1], "path");
        if (ret < 0) {
            return ret;
        }
        ret = sepol_require_not_all(args[2], "context");
        if (ret < 0) {
            return ret;
        }

        if (!ksu_genfscon(db, args[0], args[1], args[2])) {
            pr_err("sepol: %d failed.\n", header->cmd);
            return -EINVAL;
        }
        return 0;

    default:
        pr_err("sepol: unknown cmd: %d\n", header->cmd);
        return -EINVAL;
    }
}

int handle_sepolicy(void __user *user_data, u64 data_len)
{
    ksu_mark_progress(960);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    struct selinux_policy *pol, *old_pol;
#endif
    struct policydb *db;
    struct sepol_batch_cursor cursor;
    u8 *payload;
    int ret;
    int success_cmd_count;
    u32 cmd_index;

    if (!user_data || !data_len) {
        return -EINVAL;
    }

    if (data_len > KSU_SEPOLICY_MAX_BATCH_SIZE) {
        return -E2BIG;
    }

    payload = kvmalloc((size_t)data_len, GFP_KERNEL);
    if (!payload) {
        return -ENOMEM;
    }

    if (copy_from_user(payload, user_data, (size_t)data_len)) {
        ret = -EFAULT;
        goto out_free;
    }
    ksu_mark_progress(961);

    if (!getenforce()) {
        pr_info("SELinux permissive or disabled when handle policy!\n");
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    mutex_lock(&selinux_state.policy_mutex);

    old_pol = rcu_dereference_protected(selinux_state.policy, lockdep_is_held(&selinux_state.policy_mutex));
    pol = ksu_dup_sepolicy(old_pol);
    if (IS_ERR(pol)) {
        ret = PTR_ERR(pol);
        pr_err("ksu_dup_sepolicy err: %d\n", ret);
        goto out_unlock;
    }
    db = &pol->policydb;
#else
    /* 4.19: run the batch against the live policydb in place */
    ksu_mark_progress(962);
    rcu_read_lock();
    ksu_mark_progress(963);
    db = &rcu_dereference(selinux_state.ss)->policydb;
    ksu_mark_progress(964);
#endif

    cursor.cur = payload;
    cursor.end = payload + (size_t)data_len;

    ret = 0;
    success_cmd_count = 0;
    cmd_index = 0;
    while (cursor.cur < cursor.end) {
        ksu_mark_progress(965);
        struct sepol_data header;
        const char *args[KSU_SEPOLICY_MAX_ARGS] = { 0 };
        int expected_argc;
        u32 arg_index;

        ret = sepol_read_cmd_header(&cursor, &header);
        if (ret < 0) {
            pr_err("sepol: failed to read cmd header #%u.\n", cmd_index);
            goto out_drop_new_policy;
        }

        expected_argc = sepol_expected_argc(header.cmd);
        if (expected_argc < 0 || expected_argc > KSU_SEPOLICY_MAX_ARGS) {
            ret = -EINVAL;
            pr_err("sepol: invalid cmd header #%u.\n", cmd_index);
            goto out_drop_new_policy;
        }

        for (arg_index = 0; arg_index < (u32)expected_argc; arg_index++) {
            ret = sepol_read_string(&cursor, &args[arg_index]);
            if (ret < 0) {
                pr_err("sepol: failed to read cmd #%u arg #%u.\n", cmd_index, arg_index);
                goto out_drop_new_policy;
            }
        }

        ksu_mark_progress(966);
        ret = apply_one_sepolicy_cmd(db, &header, args);
        ksu_mark_progress(967);
        if (ret < 0) {
            pr_err("sepol: cmd #%u failed, cmd=%u subcmd=%u.\n", cmd_index, header.cmd, header.subcmd);
        } else {
            success_cmd_count++;
        }
        cmd_index++;
    }

    ksu_mark_progress(968);
    ret = success_cmd_count;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 7, 0)
    pol->latest_granting = old_pol->latest_granting + 1;
    if (!ksu_advance_original_types(db, &old_pol->policydb, old_pol->latest_granting, pol->latest_granting))
        pr_warn("failed to carry original type metadata, use backup lookups\n");

    rcu_assign_pointer(selinux_state.policy, pol);
    synchronize_rcu();
    ksu_destroy_sepolicy(old_pol);

    reset_avc_cache(pol->latest_granting);
    goto out_unlock;

out_drop_new_policy:
    ksu_destroy_sepolicy(pol);
out_unlock:
    mutex_unlock(&selinux_state.policy_mutex);
#else
    goto out_unlock;

out_drop_new_policy:
    /* edited in place: a failed batch cannot be rolled back */
out_unlock:
    ksu_mark_progress(969);
    rcu_read_unlock();
    ksu_mark_progress(970);
    reset_avc_cache(0);
    ksu_mark_progress(971);
#endif
out_free:
    kvfree(payload);
    ksu_mark_progress(972);

    return ret;
}
