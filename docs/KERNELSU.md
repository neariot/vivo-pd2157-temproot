# KernelSU-family LKM and SukiSU Nova Manager

## Verified state

On 2026-12-27 the PD2157 chain reached a stable Manager interface without
flashing a partition:

- device: vivo V2157A / PD2157, PD2157_A_9.8.1, Linux 4.19.152-perf+;
- SELinux: Enforcing;
- kernel module: `kernelsu` state `Live`, `init_stage=44`, `stop_at=44`;
- Manager package: `com.sukisu.nova`, UID 10007;
- Manager UI: `工作中`, `Built-in`, `越狱模式`, version `30000-6`;
- Manager threads: `Seccomp: 0`; one `anon_inode:[ksu_driver]`;
- three consecutive force-stop/natural-launch cycles passed;
- the Manager's root service ran as UID 0 with `u:r:kernel:s0`;
- KsuCli consistently returned `install result: true`;
- module SHA-256:
  `77e455d1385a676d0abfc63d6a9f71254422af64a792fc8e7853638d9ce7a860`;
- 169 imported symbols resolved against 12,787 exports from the device kernel.

![SukiSU Nova working](images/ksu-manager-working.png)

This remains boot-scoped temporary root.  No partition was flashed and no
persistent boot image was produced.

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
bash lkm/sukisu-pd2157/reload_after_reboot.sh 44 lkm/sukisu-pd2157/kernelsu-pd2157.ko --dry-run
```

Load the staged module:

```bash
bash lkm/sukisu-pd2157/reload_after_reboot.sh 44 lkm/sukisu-pd2157/kernelsu-pd2157.ko
```

The helper computes `kln` and `sys_call_table` from the current `perf_slide`,
uploads the module with an ADB transport defined by `config.env`, verifies its
SHA-256, loads it through `rootc`, and confirms that the boot ID did not change,
`init_stage=44`, and `/proc/modules` reports `Live`.

It never reboots and never calls `rmmod`.  If `kernelsu` is already loaded, it
fails without trying to unload it because unload on the partially initialized
vendor path previously caused a hardware reset.

## Runtime verification

Install the verification helpers under `/data/local/tmp` and execute them
through `rootc`:

- `manager-verify.sh`: Manager UID, all-thread seccomp state, driver FD, and root service;
- `manager-natural-launch-test.sh`: one force-stop and launcher start;
- `manager-stability-test.sh`: three consecutive force-stop/natural-launch cycles;
- `ksu-live-audit.sh`: module parameters, zygote state, Manager state, and driver FDs;
- `ksu-stale-root-cleanup.sh`: remove only old Manager root-service trees reparented to init;
- `ksu-root-process-audit.sh`: inspect the current root process tree.

Expected state after a correct handoff:

```text
module=kernelsu ... Live
dbg_manager_setresuid >= 1
manager_seccomp=0
manager_bad_seccomp=0
manager_driver_fds>=1
root_daemons>=1
```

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
- The Manager UI was verified in the running device on 2026-12-27, and a live screenshot is included above.
- KPM is not enabled.
