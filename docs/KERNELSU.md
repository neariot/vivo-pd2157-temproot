# KernelSU-family LKM and SukiSU Nova Manager

## Verified state

On 2026-12-28 the PD2157 chain reached a stable Manager interface without
flashing a partition:

- device: vivo V2157A / PD2157, PD2157_A_9.8.1, Linux 4.19.152-perf+;
- SELinux: Enforcing;
- kernel module: `kernelsu` state `Live`, `init_stage=154`, `stop_at=154`;
- Manager package: `com.sukisu.nova`, UID 10007;
- Manager UI: `工作中`, `Built-in`, `越狱模式`, version `30000-6`;
- the Superuser page loads normally and displays `已授权 1 / 35 个应用`;
- Manager threads: `Seccomp: 0`; one `anon_inode:[ksu_driver]`;
- the current module passed three consecutive force-stop/natural-launch cycles;
- the short-lived Manager root service runs as UID 0 with `u:r:kernel:s0`;
- the KsuService package query succeeds for users 0, 666, and 999
  (`getPackages: 423`);
- logcat contains no `FAILED BINDER TRANSACTION`/`DeadSystemException`, and
  `/proc/kmsg` contains no `BR_FAILED_REPLY` or permission failure;
- real Termux `ksu-su` passed 10/10 calls with `uid=0` and
  `u:r:kernel:s0`, and the Termux Ubuntu entry passed 3/3 calls;
- KsuCli consistently returned `install result: true`;
- running module SHA-256:
  `fb63924fff5d4d1ca9101702a8c893dec17ae0d058cd957e227c0f2454d2cc76`;
- 169 imported symbols resolved against 12,787 exports from the device kernel.

![SukiSU Nova working](images/ksu-manager-working.png)

![SukiSU Nova Superuser page](images/ksu-superuser-page.png)

![Termux ksu-su](images/termux-su.png)

This remains boot-scoped temporary root.  No partition was flashed and no
persistent boot image was produced.

The current boot proves that the Manager UI and Superuser page no longer hang.
It also closes the secondary package-query failure seen with the first
single-rule module (`FAILED BINDER TRANSACTION` /
`DeadSystemException`): the vendor policy lacked `kernel -> system_server`
and ServiceManager Binder permission.  The five-rule module now completes all
three user package queries and loads the full application list.

## Why a custom LKM was necessary

GhostLock first gives a UID 0 process in `u:r:kernel:s0`.  That process is used
only to load a KernelSU-family LKM matched to the stock 4.19.152 vendor kernel.
The LKM is built from SukiSU-Nova v3.0.0 with the compatibility changes under
`lkm/sukisu-pd2157/`.

### `setresuid` Manager handoff

The vendor 4.19 syscall layout leaves `ksu_dispatcher_nr` at `-1`, so the normal
`setresuid` dispatch never reaches `ksu_handle_setresuid()`.  The Manager process
therefore stayed behind its seccomp filter and never received `[ksu_driver]`.

The compatibility override in
`lkm/sukisu-pd2157/overrides/hook/syscall_hook_manager.c` adds a syscall-entry
tracepoint fallback.  When `setresuid` targets the configured Manager UID, it
queues `TWA_RESUME` task work.  The callback runs after the credential transition
and before userspace resumes, then calls the existing `ksu_handle_setresuid()`
path to clear the seccomp filter and install `[ksu_driver]`.

Read-only parameters for verification:

- `dbg_setresuid_count`
- `dbg_manager_setresuid`
- `dbg_last_setresuid`

### 4.19 SELinux policy insertion

The first policy fix added `untrusted_app -> kernel binder { call transfer }`,
but an old compatibility path read the staged avtab node from bucket 0.  On
the PD2157 policy the real bucket is selected by the kernel's MurmurHash3
`avtab_hash()` and is not bucket 0.  The override now walks all
`te_avtab.nslot` buckets, requires exactly one staged rule per call, validates
the source/target/class/`AVTAB_ALLOWED` mask, and increments
`selinux_ss.latest_granting` so stage 154 invalidates the AVC cache.

The current build calls that validated inserter for these Binder rule pairs:

- `untrusted_app -> kernel`;
- `kernel -> system_server` and `system_server -> kernel`;
- `kernel -> servicemanager` and `servicemanager -> kernel`.

Each pair receives only `call` and `transfer`.  This keeps SELinux enforcing
and avoids the larger full-policy pass that stalled on this vendor image.  The
live kernel log for the 2026-12-28 boot reports `applied 5/5 rules`; the
`servicemanager -> kernel` pair is logged as `updated` because it augments an
existing node, while the other four are `inserted`.

## Build

Required inputs:

- SukiSU-Nova v3.0.0 source checkout;
- extracted device kheaders from the PD2157 4.19.152 kernel;
- a matching 4.19 tree containing the private SELinux headers;
- `Module.symvers` produced from the device kernel;
- AOSP clang 10.0.5 (`clang-r377782c`) or an equivalent compatible toolchain.

Defaults use the ignored cache directory:

```text
.cache/SukiSU-Nova-3.0.0
.cache/kheaders
.cache/kernel-tree
.cache/Module.symvers
```

Override them through the `SUKISU_SRC`, `KH`, `TREE`, `SYMVER`, `CLANG`, `LLD`,
and `OBJCOPY` environment variables, then run:

```bash
bash lkm/sukisu-pd2157/build.sh
```

The build verifies that every imported kernel symbol exists in the device
`Module.symvers` before producing `lkm/sukisu-pd2157/kernelsu-pd2157.ko`.

## Load after a reboot

First rebuild the GhostLock root channel with `scripts/redo_chain.sh`.
Then inspect the boot-derived addresses without changing the device:

```bash
bash lkm/sukisu-pd2157/reload_after_reboot.sh 154 lkm/sukisu-pd2157/kernelsu-pd2157.ko --dry-run
```

Load the staged module:

```bash
bash lkm/sukisu-pd2157/reload_after_reboot.sh 154 lkm/sukisu-pd2157/kernelsu-pd2157.ko
```

The helper computes `kln` and `sys_call_table` from the current `perf_slide`,
uploads the module with an ADB transport defined by `config.env`, verifies its
SHA-256, loads it through `rootc`, and confirms that the boot ID did not change,
`init_stage=154`, and `/proc/modules` reports `Live`.  The expansion-sensitive
`insmod` result check runs from a device-side file through `rootc -f`; this
avoids the win-wb PowerShell shell expanding `$?` before it reaches Android.

It never reboots and never calls `rmmod`.  If `kernelsu` is already loaded, it
fails without trying to unload it because unload on the partially initialized
vendor path previously caused a hardware reset.

## Runtime verification

Install the verification helpers under `/data/local/tmp` and execute them
through `rootc`:

- `manager-verify.sh`: Manager UID, all-thread seccomp state, driver FD, and root service snapshot;
- `manager-natural-launch-test.sh`: one force-stop and launcher start;
- `manager-stability-test.sh`: three consecutive force-stop/natural-launch cycles;
- `ksu-live-audit.sh`: module parameters, zygote state, Manager state, and driver FDs;
- `ksu-stale-root-cleanup.sh`: remove only old Manager root-service trees reparented to init;
- `ksu-root-process-audit.sh`: inspect the current root process tree;
- `manager-binder-audit.sh`: report historical Binder failures separately from
  the successful Manager/Cli startup path.

Expected state after a correct handoff:

```text
module=kernelsu ... Live
dbg_manager_setresuid >= 1
manager_seccomp=0
manager_bad_seccomp=0
manager_driver_fds>=1
logcat_binder_failures_in_buffer=0
kmsg_binder_failures_since_last_read=0
```

`root_daemons` is intentionally informational.  The root service performs the
startup queries and exits, so a later `/proc` snapshot is often `0`.

## KPM boundary

`CONFIG_KPM` is off in this build.  The Manager's KPM ioctl therefore returns
`EOPNOTSUPP` (errno 95) and does not affect su, seccomp cleanup, or
`[ksu_driver]`.

SukiSU-Nova's KPM backend is designed around a KernelPatch runtime supercall.
Enabling only `CONFIG_KPM=y` is insufficient on this stock vendor kernel.  A
future KPM implementation needs either a KernelPatch-compatible supercall host
inside the LKM or a rebuilt vendor kernel with that runtime included.

## Limits

- Boot-scoped only; rebuilding the chain and reloading the LKM are required after reboot.
- KASLR slide and kernel addresses are valid only for the current boot.
- No partition write, persistent init change, or boot-image replacement.
- The Manager UI and Termux su path were verified in the running device on 2026-12-28, and live screenshots are included above.
- KPM is not enabled.
