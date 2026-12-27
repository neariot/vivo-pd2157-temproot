#include "linux/printk.h"
#include <linux/spinlock.h>
#include <linux/kprobes.h>
#include <linux/tracepoint.h>
#include <asm/syscall.h>
#include <linux/ptrace.h>
#include <linux/slab.h>
#include <trace/events/syscalls.h>

#include <linux/version.h>
#include <linux/sched/task_stack.h>
#include <linux/compat.h>
#include <linux/cred.h>
#include <linux/seccomp.h>

#include "arch.h"
#include "klog.h" // IWYU pragma: keep
#include "hook/syscall_hook_manager.h"
#include "hook/tp_marker.h"
#include "feature/sucompat.h"
#include "hook/setuid_hook.h"
#include "hook/syscall_hook.h"
#include "hook/syscall_event_bridge.h"
#include "supercall/supercall.h"
#include "util.h"
#include "policy/app_profile.h"
#include "policy/allowlist.h"
#include "manager/manager_identity.h"
#include "feature/shell_su_adb_only.h"
#include "selinux/selinux.h"
#include <linux/task_work.h>
#include <linux/delay.h>
extern void ksu_mark_progress(int n);
extern void ksu_init_mark(int n);
extern int stop_at;
static bool ksu_tracepoint_noop;
module_param_named(tracepoint_noop, ksu_tracepoint_noop, bool, 0444);
static int ksu_elevate_stage;
module_param_named(elevate_stage, ksu_elevate_stage, int, 0644);
static void *ksu_sys_enter_probe;
static bool ksu_mark_all_at_init;
module_param_named(mark_all, ksu_mark_all_at_init, bool, 0444);
static int ksu_dbg_hook_count;
module_param_named(dbg_hook_count, ksu_dbg_hook_count, int, 0444);
static int ksu_dbg_last_id = -1;
module_param_named(dbg_last_id, ksu_dbg_last_id, int, 0444);
static int ksu_dbg_last_uid = -1;
module_param_named(dbg_last_uid, ksu_dbg_last_uid, int, 0444);
static int ksu_dbg_last_euid = -1;
module_param_named(dbg_last_euid, ksu_dbg_last_euid, int, 0444);
static int ksu_dbg_last_compat = -1;
module_param_named(dbg_last_compat, ksu_dbg_last_compat, int, 0444);
static int ksu_dbg_setresuid_count;
module_param_named(dbg_setresuid_count, ksu_dbg_setresuid_count, int, 0444);
static int ksu_dbg_manager_setresuid;
module_param_named(dbg_manager_setresuid, ksu_dbg_manager_setresuid, int, 0444);
static int ksu_dbg_last_setresuid = -1;
module_param_named(dbg_last_setresuid, ksu_dbg_last_setresuid, int, 0444);
#if defined(__riscv)
#include "hook/riscv64/syscall_regs.h"
#endif

#ifdef CONFIG_KRETPROBES

static struct kretprobe *init_kretprobe(const char *name, kretprobe_handler_t handler)
{
    struct kretprobe *rp = kzalloc(sizeof(struct kretprobe), GFP_KERNEL);
    if (!rp)
        return NULL;
    rp->kp.symbol_name = name;
    rp->handler = handler;
    rp->data_size = 0;
    rp->maxactive = 0;

    int ret = register_kretprobe(rp);
    pr_info("hook_manager: register_%s kretprobe: %d\n", name, ret);
    if (ret) {
        kfree(rp);
        return NULL;
    }

    return rp;
}

static void destroy_kretprobe(struct kretprobe **rp_ptr)
{
    struct kretprobe *rp = *rp_ptr;
    if (!rp)
        return;
    unregister_kretprobe(rp);
    synchronize_rcu();
    kfree(rp);
    *rp_ptr = NULL;
}

static int syscall_regfunc_handler(struct kretprobe_instance *ri, struct pt_regs *regs)
{
    unsigned long flags;
    ksu_tp_marker_lock(&flags);
    if (ksu_tp_marker_reg_count() < 1) {
        // while install our tracepoint, mark our processes
        ksu_mark_running_process_locked();
    } else if (ksu_tp_marker_reg_count() == 1) {
        // while other tracepoint first added, mark all processes
        ksu_mark_all_process();
    }
    ksu_tp_marker_inc_reg_count();
    ksu_tp_marker_unlock(&flags);
    return 0;
}

static int syscall_unregfunc_handler(struct kretprobe_instance *ri, struct pt_regs *regs)
{
    unsigned long flags;
    ksu_tp_marker_lock(&flags);
    ksu_tp_marker_dec_reg_count();
    if (ksu_tp_marker_reg_count() <= 0) {
        // while no tracepoint left, unmark all processes
        ksu_unmark_all_process();
    } else if (ksu_tp_marker_reg_count() == 1) {
        // while just our tracepoint left, unmark disallowed processes
        ksu_mark_running_process_locked();
    }
    ksu_tp_marker_unlock(&flags);
    return 0;
}

static struct kretprobe *syscall_regfunc_rp = NULL;
static struct kretprobe *syscall_unregfunc_rp = NULL;
#endif

#ifdef CONFIG_HAVE_SYSCALL_TRACEPOINTS
struct ksu_direct_install_tw {
    struct callback_head cb;
    int __user *outp;
};

static void ksu_direct_install_tw_func(struct callback_head *cb)
{
    struct ksu_direct_install_tw *tw = container_of(cb, struct ksu_direct_install_tw, cb);
    int fd = ksu_install_fd();
    if (fd >= 0 && copy_to_user(tw->outp, &fd, sizeof(fd)))
        ksu_close_fd(fd);
    kfree(tw);
}

static void ksu_try_direct_install_fd(struct pt_regs *regs, long id)
{
    struct ksu_direct_install_tw *tw;
    if (id != __NR_reboot)
        return;
    if ((u32)PT_REGS_SYSCALL_PARM1(regs) != 0xDEADBEEFu ||
        (u32)PT_REGS_PARM2(regs) != 0xCAFEBABEu)
        return;
    tw = kzalloc(sizeof(*tw), GFP_ATOMIC);
    if (!tw)
        return;
    tw->outp = (int __user *)PT_REGS_SYSCALL_PARM4(regs);
    tw->cb.func = ksu_direct_install_tw_func;
    if (task_work_add(current, &tw->cb, TWA_RESUME))
        kfree(tw);
}

struct ksu_direct_setresuid_tw {
    struct callback_head cb;
    uid_t old_uid;
};

static void ksu_direct_setresuid_tw_func(struct callback_head *cb)
{
    struct ksu_direct_setresuid_tw *tw =
        container_of(cb, struct ksu_direct_setresuid_tw, cb);
    uid_t old_uid = tw->old_uid;
    uid_t new_uid = current_uid().val;
    int seccomp_before = current->seccomp.mode;

    kfree(tw);

    if (!is_uid_manager(new_uid))
        return;

    WRITE_ONCE(ksu_dbg_manager_setresuid,
               READ_ONCE(ksu_dbg_manager_setresuid) + 1);
    ksu_handle_setresuid(old_uid, new_uid);
    pr_info("kernelsu: manager setresuid hook uid=%u seccomp=%d->%d\n",
            new_uid, seccomp_before, current->seccomp.mode);
}

/*
 * PD1950 leaves ksu_dispatcher_nr unset because the vendor sys_call_table is
 * read-only through the generic fixmap helper.  Carry the normal post-syscall
 * setresuid hook through task_work instead.  This runs immediately
 * after a successful setresuid and before the child resumes in userspace.
 */
static void ksu_try_direct_setresuid(const struct pt_regs *regs, long id)
{
    struct ksu_direct_setresuid_tw *tw;
    uid_t old_uid;
    uid_t ruid;
    uid_t euid;
    uid_t suid;
    uid_t target;

    if (id != __NR_setresuid)
        return;

    WRITE_ONCE(ksu_dbg_setresuid_count,
               READ_ONCE(ksu_dbg_setresuid_count) + 1);

    ruid = (uid_t)PT_REGS_SYSCALL_PARM1(regs);
    euid = (uid_t)PT_REGS_PARM2(regs);
    suid = (uid_t)PT_REGS_PARM3(regs);

    /* setuid hook semantics follow the real UID selected by setresuid(). */
    if (ruid != (uid_t)-1)
        target = ruid;
    else if (euid != (uid_t)-1)
        target = euid;
    else if (suid != (uid_t)-1)
        target = suid;
    else
        target = current_uid().val;

    WRITE_ONCE(ksu_dbg_last_setresuid, (int)target);
    old_uid = current_uid().val;
    if (target == old_uid || !is_uid_manager(target))
        return;

    tw = kzalloc(sizeof(*tw), GFP_ATOMIC);
    if (!tw)
        return;
    tw->old_uid = old_uid;
    tw->cb.func = ksu_direct_setresuid_tw_func;
    if (task_work_add(current, &tw->cb, TWA_RESUME))
        kfree(tw);
}

static void ksu_try_direct_elevate_su(struct pt_regs *regs, long id)
{
    const char __user *const __user *argv;
    const char __user *a0 = NULL;
    const char __user *filename;
    static const char ksu_path[] = "/data/adb/ksud";
    char name[32];
    char fpath[32];
    size_t nlen;
    int by_arg0;
    int stage;

    if (id != __NR_execve)
        return;
    stage = READ_ONCE(ksu_elevate_stage);
    if (stage >= 20 && stage <= 27) {
        extern void ksu_dbg_allowlist_sub(uid_t uid, int sub);

        ksu_dbg_allowlist_sub(current_uid().val, stage - 20);
        return;
    }
    if (stage == 9) {
        (void)current_uid();
        return;
    }
    if (stage == 10) {
        (void)ksu_is_allow_uid(current_uid().val);
        return;
    }
    if (stage == 11) {
        (void)ksu_is_uid_granted_root(current_uid().val);
        return;
    }
    if (stage == 12) {
        (void)is_ksu_domain();
        return;
    }
    if (stage == 13) {
        (void)ksu_shell_su_allowed_for_current();
        return;
    }
    if (stage == 1)
        return;
    /* Only authorized UIDs may use the direct-elevate fallback. */
    if (!ksu_is_allow_uid_for_current(current_uid().val))
        return;
    if (stage == 2)
        return;
    argv = (const char __user *const __user *)PT_REGS_PARM2(regs);
    if (!argv)
        return;
    if (copy_from_user(&a0, argv, sizeof(a0)))
        return;
    if (stage == 3)
        return;
    memset(name, 0, sizeof(name));
    if (strncpy_from_user(name, a0, sizeof(name) - 1) <= 0)
        return;
    nlen = strlen(name);
    by_arg0 = strcmp(name, "su") == 0 ||
              (nlen >= 3 && strcmp(name + nlen - 3, "/su") == 0);
    if (stage == 4)
        return;

    /*
     * PD1950: sys_call_table dispatch is unavailable, so the normal
     * sucompat execve hook never runs.  "/system/bin/su" does not exist on
     * this system.  Redirect it to the installed ksud dispatcher before the
     * pathname lookup; the same tracepoint elevates the caller to the KSU
     * root profile so ksud and the launched shell stay in u:r:ksu:s0.
     * The replacement string has the same length as "/system/bin/su".
     */
    filename = (const char __user *)PT_REGS_SYSCALL_PARM1(regs);
    memset(fpath, 0, sizeof(fpath));
    if (filename && strncpy_from_user(fpath, filename, sizeof(fpath) - 1) <= 0)
        fpath[0] = 0;
    if (stage == 5)
        return;
    if (!by_arg0 && strcmp(fpath, "/system/bin/su") != 0)
        return;
    if (stage == 6)
        return;
    if (current_euid().val != 0)
        escape_with_root_profile();
    if (stage == 7)
        return;
    if (strcmp(fpath, "/system/bin/su") == 0 && current_euid().val == 0) {
        char __user *scratch = (char __user *)((PT_REGS_SP(regs) - 0x100UL) & ~0xfUL);
        if (copy_to_user(scratch, ksu_path, sizeof(ksu_path)))
            pr_warn("sucompat tracepoint: failed to rewrite su path\n");
        else
            PT_REGS_SYSCALL_PARM1(regs) = (unsigned long)scratch;
    }
}

// sys_enter handler: redirect hooked syscalls to the dispatcher
static void ksu_sys_enter_handler(void *data, struct pt_regs *regs, long id)
{
    WRITE_ONCE(ksu_dbg_hook_count, READ_ONCE(ksu_dbg_hook_count) + 1);
    WRITE_ONCE(ksu_dbg_last_id, (int)id);
    WRITE_ONCE(ksu_dbg_last_uid, (int)current_uid().val);
    WRITE_ONCE(ksu_dbg_last_euid, (int)current_euid().val);
#if defined(__x86_64__)
    WRITE_ONCE(ksu_dbg_last_compat, in_compat_syscall() ? 1 : 0);
    if (unlikely(in_compat_syscall()))
#elif defined(__aarch64__) || defined(__riscv)
    WRITE_ONCE(ksu_dbg_last_compat, is_compat_task() ? 1 : 0);
    if (unlikely(is_compat_task()))
#endif
        return;

    ksu_try_direct_install_fd(regs, id);
    ksu_try_direct_setresuid(regs, id);
    ksu_try_direct_elevate_su(regs, id);

    if (ksu_dispatcher_nr < 0)
        return;

    if (ksu_has_syscall_hook(id)) {
        struct pt_regs *current_regs = task_pt_regs(current);

#if defined(__x86_64__)
        // Stash the original syscall number in ax.
        // We use ax because it currently just holds -ENOSYS and is safe to overwrite.
        current_regs->ax = id;
        current_regs->orig_ax = ksu_dispatcher_nr;
#elif defined(__aarch64__)
        PT_REGS_ORIG_SYSCALL(current_regs) = id;
        current_regs->syscallno = ksu_dispatcher_nr;
#elif defined(__riscv)
        /* orig_a0 retains argument zero; a0 is the -ENOSYS return slot. */
        ksu_riscv_redirect_syscall(current_regs, id, ksu_dispatcher_nr);
#endif
    }
}
static void ksu_sys_enter_noop(void *data, struct pt_regs *regs, long id)
{
}
#endif

void __init ksu_syscall_hook_manager_init(void)
{
    int ret;
    pr_info("hook_manager: ksu_hook_manager_init called\n");
    ksu_init_mark(701); msleep(500);

#ifdef CONFIG_KRETPROBES
    syscall_regfunc_rp = init_kretprobe("syscall_regfunc", syscall_regfunc_handler);
    syscall_unregfunc_rp = init_kretprobe("syscall_unregfunc", syscall_unregfunc_handler);
#endif

    // Register syscall hooks via dispatcher
    ksu_register_syscall_hook(__NR_setresuid, ksu_hook_setresuid);
    ksu_register_syscall_hook(__NR_execve, ksu_hook_execve);
    ksu_register_syscall_hook(__NR_execveat, ksu_hook_execveat);
    ksu_register_syscall_hook(__NR_newfstatat, ksu_hook_newfstatat);
    ksu_register_syscall_hook(__NR_faccessat, ksu_hook_faccessat);
#ifndef CONFIG_KPROBES
    /* the reboot magic is normally a kprobe in supercall/supercall.c, which is a
     * stub without CONFIG_KPROBES - carry it through the dispatcher instead */
    ksu_register_syscall_hook(__NR_reboot, ksu_hook_reboot);
#endif
    ksu_init_mark(702); msleep(500);

#ifdef CONFIG_HAVE_SYSCALL_TRACEPOINTS
    /* 4.19: __tracepoint_sys_enter is not exported, resolve it by name */
    ksu_init_mark(703); msleep(500);
    if (stop_at == 703) {
        pr_info("hook_manager: stop_at=703, skip sys_enter tracepoint\n");
        return;
    }
    ksu_sys_enter_probe = ksu_tracepoint_noop ? (void *)ksu_sys_enter_noop
                                               : (void *)ksu_sys_enter_handler;
    pr_info("hook_manager: registering sys_enter tracepoint probe=%px noop=%d\n",
            ksu_sys_enter_probe, ksu_tracepoint_noop);
    ret = ksu_register_sys_enter_tracepoint(ksu_sys_enter_probe, NULL, INT_MIN);
    ksu_init_mark(704); msleep(500);
#ifndef CONFIG_KRETPROBES
    ksu_mark_running_process_locked();
    if (ksu_mark_all_at_init)
        ksu_mark_all_process();
#endif
    if (stop_at == 704) {
        pr_info("hook_manager: stop_at=704, registration returned %d\n", ret);
        return;
    }
#ifndef CONFIG_KRETPROBES
    ksu_init_mark(705); msleep(500);
    if (stop_at == 705) {
        pr_info("hook_manager: stop_at=705, marker setup complete\n");
        return;
    }
#endif
    if (ret) {
        pr_err("hook_manager: failed to register sys_enter tracepoint: %d\n", ret);
    } else {
        pr_info("hook_manager: sys_enter tracepoint registered\n");
    }
#endif

    ksu_init_mark(706); msleep(500);
    if (stop_at == 706) {
        pr_info("hook_manager: stop_at=706, before setuid hooks\n");
        return;
    }
    ksu_setuid_hook_init();
    ksu_init_mark(707); msleep(500);
    if (stop_at == 707) {
        pr_info("hook_manager: stop_at=707, before sucompat\n");
        return;
    }
    ksu_sucompat_init();
    ksu_init_mark(708); msleep(500);
    if (stop_at == 708) {
        pr_info("hook_manager: stop_at=708, hook manager complete\n");
        return;
    }
}

void __exit ksu_syscall_hook_manager_exit(void)
{
    pr_info("hook_manager: ksu_hook_manager_exit called\n");
#ifdef CONFIG_HAVE_SYSCALL_TRACEPOINTS
    if (ksu_sys_enter_probe)
        ksu_unregister_sys_enter_tracepoint(ksu_sys_enter_probe, NULL);
    ksu_tracepoint_synchronize_unregister();
    pr_info("hook_manager: sys_enter tracepoint unregistered\n");
#endif

#ifdef CONFIG_KRETPROBES
    destroy_kretprobe(&syscall_regfunc_rp);
    destroy_kretprobe(&syscall_unregfunc_rp);
#endif

    ksu_unregister_syscall_hook(__NR_setresuid);
    ksu_unregister_syscall_hook(__NR_execve);
    ksu_unregister_syscall_hook(__NR_execveat);
    ksu_unregister_syscall_hook(__NR_newfstatat);
    ksu_unregister_syscall_hook(__NR_faccessat);
#ifndef CONFIG_KPROBES
    ksu_unregister_syscall_hook(__NR_reboot);
#endif

    ksu_syscall_hook_exit();

    ksu_sucompat_exit();
    ksu_setuid_hook_exit();
}
