# Verified state

This file records the stable acceptance evidence without retaining one boot's
volatile slide, victim pointer, or device serial.

## Target

- Device family: vivo V2157A / PD2157 (iQOO Neo5 SE)
- Firmware: PD2157_A_9.8.1
- Kernel: Linux 4.19.152-perf+, AArch64
- Root path: GhostLock futex-PI chain -> permissive_map -> victim credential swap

## Root and SELinux checks

The final victim and its descendants have been observed with:

```text
Uid: 0 0 0 0
Gid: 0 0 0 0
CapPrm/CapEff/CapBnd: 0000003fffffffff
context: u:r:kernel:s0
```

The policy-side `permissive_map` path is:

```text
selinux_ss + 0x1d0  # permissive_map
selinux_ss + 0x1d8  # highbit
type 823           # kernel
```

The cache slots used by this chain are:

```text
25  # setenforce:     (ssid=1, tsid=2, tclass=1)
85  # CAP_SYS_MODULE: (ssid=1, tsid=1, tclass=5)
69  # module_load:    (ssid=1, tsid=1, tclass=4)
```

After setting the kernel type permissive and clearing those AVC entries, the
kernel-domain root process retained mount, bind-mount, `/data` write and chroot
capability with system SELinux still in Enforcing mode. Writing `0` to
`/sys/fs/selinux/enforce` was also tested, but it is a global change and is not
required by this repository's recovery chain.

## Chroot checks

Ubuntu Base 24.04.5 arm64 was unpacked under `/data/local/tmp/chrootubuntu`.
The kernel-domain root process successfully performed:

```text
mount -t tmpfs
mount --bind /system
mount -o rbind /apex
mount -o remount,dev,suid /data
chroot /data/local/tmp/chrootubuntu <static-aarch64-binary>
```

A toybox chroot using bind-mounted `/system` and `/apex` reported `uid=0` with
exit status 0. The configured OpenSSH instance listened on port 2222 and a
normal chroot user could log in and use passwordless sudo.

## SukiSU Nova LKM and Manager

After staging the matched 4.19 LKM through stage 154, `/proc/modules` remained
`kernelsu ... Live`, SELinux remained Enforcing, and the device boot ID did not
change. The policy log reports all five minimal Binder rule pairs applied.
`com.sukisu.nova` (UID 10007) held one `anon_inode:[ksu_driver]`; all threads
reported `Seccomp: 0`. Three consecutive force-stop and launcher-start cycles
passed. The Manager home and Superuser pages both loaded; the Superuser page
showed `已授权 1 / 35 个应用`. Logcat had no `FAILED BINDER TRANSACTION` or
`DeadSystemException`, `/proc/kmsg` had no `BR_FAILED_REPLY`, and the root
service completed package queries for users 0, 666, and 999.

The final module is 426,008 bytes with SHA-256
`fb63924fff5d4d1ca9101702a8c893dec17ae0d058cd957e227c0f2454d2cc76`; all 169
imported symbols matched the 12,787 exports from the device kernel. A real
Termux-domain `ksu-su` passed 10/10 calls with UID 0 and `u:r:kernel:s0`; the
Termux Ubuntu entry passed 3/3 calls. KPM is off in this build, so the
Manager's KPM ioctl returns `EOPNOTSUPP`.

## Chroot GPU checks

The chroot runs Ubuntu 24.04.5 arm64. Ubuntu's packaged Mesa 25.2.8 exposed
only `llvmpipe` through the chroot. Installing the
`lfdevs/mesa-for-android-container` Mesa 27.0.0-devel-20261129-r2 build for
`ubuntu_noble_arm64` (SHA-256
`e724cd722d4ffaf93f37809a1fecf50099ad952beda076ac435f2ea05b03bdce`) added
Adreno KGSL/Turnip support in the chroot. The original Mesa files were backed
up on the device at `/root/mesa-backup-20261227/mesa-pre.tar.gz`.

With the Android GPU nodes exposed (`/dev/kgsl-3d0`, `/dev/dri/card0`, and
`/dev/dri/renderD128`), the following checks passed:

- `vulkaninfo --summary` reports `Turnip Adreno (TM) 650` with the
  `turnip Mesa driver`, alongside the llvmpipe software device.
- `EGL_PLATFORM=surfaceless MESA_LOADER_DRIVER_OVERRIDE=kgsl eglinfo -B`
  reports `freedreno` / `FD650`, OpenGL 4.6, and OpenGL ES 3.2.
- Compiling and running `tools/egl_kgsl_probe.c` in the chroot with
  `EGL_PLATFORM=surfaceless MESA_LOADER_DRIVER_OVERRIDE=kgsl` reports
  `GL_RENDERER: FD650`, GL error `0x0`, pixel `rgba=64,128,191,255`, and
  `RESULT: PASS`.
- `xvfb-run -a vkcube --c 30` with
  `VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/freedreno_icd.aarch64.json` and
  `MESA_VK_WSI_DEBUG=sw` selects `Turnip Adreno (TM) 650` and exits 0.

### Chroot GPU performance observations

The device reports `Adreno650v3`, with a 305 MHz idle clock and a 670 MHz
maximum clock. The following are observations from the current chroot, not
guaranteed sustained scores:

- `vkmark` (2017.08) through Xvfb/XCB with `MESA_VK_WSI_DEBUG=sw` and
  `-p immediate`: score 534 at 640x480 and 294 at 800x600 (3 s per scene).
  During the 800x600 run the GPU remained at 305 MHz and 15-27% busy because
  Xvfb software presentation capped the scenes around 300 FPS.
- `vkcube --c 300` at 640x480 completed in 294 ms (about 1020 FPS).
- `tools/egl_kgsl_bench.c` (EGL surfaceless, KGSL) at 1920x1080 with a
  128-iteration fragment shader: 141-147 FPS (292-304 MPix/s). Under a 15 s
  shader run the GPU reached and held 670 MHz at 97-98% busy; over a 30 s
  run (15 s fast-clear phase + 15 s shader phase) `gpuss-max-step` rose from
  27.5 C to 44.6 C with no observed clock drop. The `CLEAR` line in this
  tool is dominated by Adreno fast-clear and is not a fill-rate score.

Display-server boundary: `EGL_PLATFORM=x11` with
`MESA_LOADER_DRIVER_OVERRIDE=kgsl` reports `freedreno` / `FD650` under Xvfb
and stock Xvnc. Stock Xvfb/TigerVNC 1.13.1 GLX with the KGSL override does
not complete (XIO error, no usable DRI3 path), and default GLX falls back to
llvmpipe. Accelerated GLX on a VNC display needs a patched
Xvnc/Termux:X11 server (for example the community `Xtigervnc-dri3` build) or
an EGL client.

## CPU and reboot observations

The online CPU set and frequency caps are controlled dynamically by Qualcomm
`core_ctl` and Android power policy. The reported groups are:

- CPU0-3: Cortex-A55 / Kryo-4XX-Silver, 1.8048 GHz maximum;
- CPU4-6: A77/Kryo, 2.4192 GHz maximum; the cluster `core_ctl` is enabled and
  has `min_cpus=2`, `max_cpus=3`;
- CPU7: A77 prime, 3.1872 GHz hardware maximum; `core_ctl` can isolate it
  (`active_cpus=0`) and the settled Android policy caps
  `scaling_max_freq` to 2.2656 GHz.

Immediately after boot the online list can briefly be `0-7`; once Android
settles, it is `0-4,7`, with CPU5/6 offline and CPU7 isolated. With root,
writing CPU5/6 online and temporarily disabling CPU7 `core_ctl` makes the
isolated core usable for measurements; these sysfs changes reset on reboot.

`sysbench cpu --cpu-max-prime=20000` observations (events/s, single runs):

- one A55: about 352;
- one A77 mid at 2.4192 GHz: about 1059;
- A77 prime at the vendor cap 2.2656 GHz: about 991;
- A77 prime at its 3.1872 GHz hardware maximum: about 1389;
- 4x A55: about 1414; 4x A55 + 2x A77 mid: about 3339;
- 7 active cores (4 A55 + 2 A77 mid + prime at 2.2656 GHz): about 4418.

Reboot acceptance was run twice with `rootc reboot` (boot ids `3311db09...`
and `d85e9409-194a-4742-88da-29c02196a3ea`): each time the phone returned to
`sys.boot_completed=1`, and `redo_chain.sh` completed all `MATCH` steps
(about 1m51s), started `rootsockd` and sshd, parked the GhostLock threads,
and restored SELinux Enforcing. After each rerun, `rootc id`
(`u:r:kernel:s0`), chroot SSH/sudo, Turnip Vulkan, and KGSL EGL still
passed. The GhostLock chain is boot-scoped: after every reboot `redo_chain.sh`
must be run again.

## Command channel checks

- `rootsockd` binds only `127.0.0.1:39001` and requires the per-run token from
  `/data/local/tmp/root_token`.
- A device-local `rootc` round trip was measured around 16 ms.
- `vroot` over `adb forward` was measured around 20-25 ms per short command;
  `vroot -f` amortizes connection setup over a complete script.
- Loopback TCP is used because Android labels a Unix socket under
  `/data/local/tmp` as `shell_data_file` and denies the shell domain connect.
- With `ADB_TRANSPORT=ssh` (Windows adb), the push helper pipes the file via
  stdin; Windows text mode treats the first `0x1a` byte as EOF and truncates
  ELF binaries (a 633 KB static binary arrived as 985 bytes). The ssh
  transport now sends `base64 -w0` and decodes on the device.

## Root-context bionic networking

Dynamic bionic tools (`toybox nc`, `toybox ping`) work in the `u:r:shell`
domain (uid 2000) but fail in the root command channel context
(`u:r:kernel:s0`, uid 0) with `connect: Message too long` (errno 90,
`EMSGSIZE`).  A static probe using plain `socket()`+`connect()`, an NDK bionic
probe, and `busybox-static` inside the chroot all succeed in the same context,
so this is not a toybox parsing issue; the difference is the dynamic bionic
libc.

`libnetd_client` intercepts `connect()` and sends an `ON_CONNECT` command to
`/dev/socket/fwmarkd`.  For the uid 0 kernel-domain process the fwmarkd reply
is `-90` (`-EMSGSIZE`); for uid 2000 it is `0` and `SO_MARK` becomes
`0xc0064`.  Setting `ANDROID_NO_USE_FWMARK_CLIENT=1` disables this path for
root (`libnetd_client` honours the flag only when euid is 0); with it,
`toybox ping -c 1 127.0.0.1` and an external ping both work.  `rootsockd`
now sets that variable for its child shells.

## Resource state after park

After the route finished and `/data/local/tmp/gl_park` was created:

- idle CPU reached about 95% on the six-core device;
- about 51 GhostLock threads showed only a few scheduler ticks over a five
  second sample;
- the thirteen GhostLock processes together used roughly 1 MiB RSS (not
  counting virtual address space and kernel-held mappings).

These are observations on this kernel, not latency or memory guarantees.

## Known boundary

Earlier ad-hoc module builds from the kernel-domain root process caused a hard
reset (`HARD+CBL/PS_HOLD/NONE`). The matched SukiSU-Nova build, device ABI
header, and stage-154 policy path now load cleanly and remain boot-scoped. Do
not unload the module before a reboot: the partially initialized vendor unload
path has not been proven safe.
