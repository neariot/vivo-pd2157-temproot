# vivo PD2157 4.19 temporary root

这是一套面向 **vivo PD2157 / V2157A（iQOO Neo5 SE）PD2157_A_9.8.1 /
Linux 4.19.152-perf+** 的可复现临时 root 与 Ubuntu 24.04 chroot 工具集。
它不刷写分区，也不依赖持久化的 boot 镜像。临时 uid 0 建立后，可以继续
加载与 4.19 原厂内核匹配的 SukiSU-Nova LKM，由 SukiSU Nova Manager 接管 su。

当前交付的是 **boot 作用域内的 root 命令通道**：

- GhostLock 链路取得 `uid=0` 和完整 `CapEff`；
- `permissive_map` 与 AVC 缓存清理让 kernel 域在 Enforcing 模式下按类型
  permissive；
- `rootsockd` 在 `127.0.0.1:39001` 提供带 token 的命令通道，`rootc` 是
  设备内客户端，`vroot` 是经 `adb forward` 的主机端客户端；
- SukiSU-Nova LKM 完成 stage-154 初始化后，Manager 获得 `[ksu_driver]`，
  清除 seccomp 过滤器并建立 root 服务；
- chroot 内的 OpenSSH 监听 2222，重启前可重复使用，重启后需要重跑链路。

当前验证到的是 **boot 作用域内的 SukiSU Nova Manager**。它不是持久化刷机，
也不等于已经开启 KPM；重启后仍需重跑 GhostLock 并加载 LKM。

## 已验证范围

- 设备：`vivo PD2157 / V2157A`，Android 14，`PD2157_A_9.8.1`
- 内核：`4.19.152-perf+`，AArch64
- 结果：uid 0、`u:r:kernel:s0`、`CapEff=0000003fffffffff`
- SukiSU Nova：`Live`、`init_stage=154`、SELinux Enforcing；Manager 首页与
  超级用户页面均正常加载，进程持有 `[ksu_driver]` 且所有线程 `Seccomp: 0`，
  连续三次 force-stop/自然启动通过；Termux `ksu-su` 10/10 成功
- chroot：Ubuntu 24.04 arm64，toybox `mount/chroot`，OpenSSH 22 端口
- 空闲状态：park 后整机 idle 约 95%，GhostLock 进程不继续空转
- 所有 KASLR slide、victim/cred 地址和 permissive-map node 都是 **boot
  级状态**，每次重启都会重新取得

完整验收记录见 [docs/VERIFICATION.md](docs/VERIFICATION.md) 和
[docs/KERNELSU.md](docs/KERNELSU.md)。

## 目录

| 路径 | 内容 |
|---|---|
| `exploit/` | GhostLock 4.19 写原语与 PD2157 目标常量 |
| `rootd/` | `rootsockd` 与设备侧客户端 `rootc` |
| `tools/` | `perf_slide`、主机客户端 `vroot` |
| `tools/ksu/` | Manager 与 KernelSU LKM 的运行状态、稳定性和清理脚本 |
| `scripts/` | 部署、重跑链、分步 `np_*.sh` 与 park 控制 |
| `lkm/sukisu-pd2157/` | SukiSU-Nova 4.19 适配、构建脚本、加载脚本和参考 `.ko` |
| `chroot/` | chroot 启动/SSH 管理脚本及参考配置 |
| `docs/` | 已验证状态、边界和复现记录 |

仓库不包含固件、`boot.img`、`vmlinux`、符号表、Ubuntu rootfs、反汇编日志或
设备密钥。

## 构建

需要 `bash`、GNU Make、`gcc`、`aarch64-linux-gnu-gcc` 和 Python 3。

```bash
make
file dist/*
```

产物放在 `dist/`：

- `gl2157r` / `gl2157s`：同一份 AArch64 静态 GhostLock 二进制；
- `rootsockd` / `rootc`：AArch64 静态 root 命令通道；
- `perf_slide`：AArch64 静态 KASLR slide 采样器；
- `vroot`：x86-64 主机客户端。

`dist/` 和 `config.env` 都被 `.gitignore` 排除。

PD2157 SukiSU-Nova LKM 需要 AOSP clang 10.0.5、设备 kheaders、匹配的 4.19
SELinux 头文件和设备 `Module.symvers`，详细构建及加载步骤见
[docs/KERNELSU.md](docs/KERNELSU.md)。

## 配置 ADB

最简单是 Linux 本机直接连接 USB/Wireless ADB：

```bash
cp config.env.example config.env
```

默认配置使用当前 PATH 中的 `adb` 并自动选择唯一设备。需要指定设备时填写
`ADB_SERIAL`。如果 USB 设备接在 Windows 主机上，可以设：

```bash
ADB_TRANSPORT=ssh
ADB_SSH_HOST=windows-usb-host
ADB_BIN='C:\Android\platform-tools\adb.exe'
ADB_SERIAL=replace-with-device-serial
```

脚本通过 OpenSSH 调用该 Windows `adb.exe`，不要手工复制当前 wireless
debugging 端口；端口会随重启变化。

## 部署与恢复

首次部署二进制和脚本（只写入 `/data/local/tmp`，不刷分区、不重启）：

```bash
bash scripts/deploy.sh
```

手动重启 Android 并等待 `sys.boot_completed=1` 后执行：

```bash
bash scripts/redo_chain.sh
```

脚本按以下顺序工作：

1. 清掉旧 hold 进程与 park 标记；
2. 运行 `perf_slide`，从最高频 kernel IP 算出本次 boot 的 KASLR slide；
3. 在本地临时目录重写所有分步脚本的 slide，再上传到设备；
4. 建立 kernel type permissive、清理 AVC 槽、关闭模块签名门；
5. 持有 victim，替换 `cred` 并修正 `init_cred+4`；
6. 等待 `rootsockd`，启动 chroot sshd；
7. 触碰 `/data/local/tmp/gl_park`，让各写线程进入长休眠。
8. 链路成功后把 SELinux 全局状态恢复为 Enforcing，并校验 `/sys/fs/selinux/enforce=1`。

步骤中若任一 `MATCH` 超时，脚本会失败退出。它不会自动重启设备。

## 使用 root 通道

```bash
adb shell /data/local/tmp/rootc 'id'
./dist/vroot 'id'
./dist/vroot -f local-script.sh
```

`vroot` 会自动建立 `adb forward tcp:39001 tcp:39001` 并读取本次 daemon
生成的 `/data/local/tmp/root_token`。需要时可设置 `VIVO_ADB_SERIAL`、
`VIVO_ROOT_PORT` 或 `VROOT_TOKEN_FILE`。

## SukiSU Nova Manager

GhostLock 恢复出 `rootc` 后，可以加载与本次内核匹配的 LKM：

```bash
bash lkm/sukisu-pd2157/reload_after_reboot.sh 154 \
  lkm/sukisu-pd2157/kernelsu-pd2157.ko --dry-run
bash lkm/sukisu-pd2157/reload_after_reboot.sh 154 \
  lkm/sukisu-pd2157/kernelsu-pd2157.ko
```

加载脚本从本次 `perf_slide` 计算 `kln` 和 `sys_call_table`，上传并校验模块
SHA-256，通过 `rootc` 执行 `insmod`，最后确认 boot ID 未变化、stage 为 154、
`/proc/modules` 状态为 `Live`。脚本不重启设备，也不调用 `rmmod`。

兼容层补充了 vendor 4.19 缺失的 Manager `setresuid` 回调：当 Manager 切换到
已注册 UID 时，在 `TWA_RESUME` task work 中清理 seccomp 并安装
`[ksu_driver]`。运行验证脚本位于 `tools/ksu/`，例如：

```bash
adb shell /data/local/tmp/rootc -f /data/local/tmp/manager-verify.sh
adb shell /data/local/tmp/rootc -f /data/local/tmp/manager-stability-test.sh
```

仓库中的 LKM 补上了 `kernel <-> system_server` 与
`kernel <-> servicemanager` 的最小 Binder 规则；当前 boot 已验证 5/5
规则插入；logcat 无 `FAILED BINDER TRANSACTION`/`DeadSystemException`，
`/proc/kmsg` 无 `BR_FAILED_REPLY` 或权限失败。

## Ubuntu 24.04 chroot

rootfs 需从 Ubuntu Base 24.04 arm64 另行下载，解包到：

```text
/data/local/tmp/chrootubuntu
```

`chroot/config/` 是原机的参考配置，包括 SSH 2222（监听 0.0.0.0）、sudo、
APT 源、`policy-rc.d` 和时区（Asia/Shanghai，`/etc/localtime` 指向
`/usr/share/zoneinfo/Asia/Shanghai`）。仓库示例使用通用账户 `ubuntu`；使用前按
设备账号修改用户名、`authorized_keys` 和必要配置。
解包与首次安装需要 root，可在链跑通后通过 `rootc` 完成。

链恢复时会自动执行：

```bash
/data/local/tmp/chrootubuntu-ssh.sh start
```

手动状态检查：

```bash
adb shell /data/local/tmp/rootc '/data/local/tmp/chrootubuntu-ssh.sh status'
```

## 边界与注意事项

- **每个地址只对一个 boot 有效**。不要把诊断日志中的 slide 或 victim 地址
  写回仓库脚本。
- hold/幽灵锁进程必须保留；链路完成后的线程由 park 文件停在 `sleep`，不要
  直接杀掉整组进程。
- per-type permissive 只覆盖 `kernel` 域及其子进程。把 `0` 写入
  `/sys/fs/selinux/enforce` 是整机 permissive，属于额外调试动作；本链依靠
  `permissive_map` 和 AVC 清理，并不要求全局关闭 SELinux。
- SELinux 缓存不会随策略位自动刷新；`np_avc25`、`np_avc85`、`np_avc69`
  必须按顺序执行。
- reboot 后 `/data/local/tmp` 的文件通常保留，但内核状态全部丢失；重新跑
  `scripts/redo_chain.sh` 即可重建本次 boot 的状态。
- 已加载的 LKM 不要用普通 `rmmod` 卸载；部分初始化路径在旧版 vendor 内核上
  曾触发硬重启。需要切换 stage 时，重启后只加载目标 stage。
- 当前 LKM 未启用 KPM。SukiSU Nova 的 KPM 后端依赖 KernelPatch 运行时
  supercall；仅设置 `CONFIG_KPM=y` 不足以在原厂内核上工作。
- 仅用于本人设备的研究和恢复。应用完整性、银行类检测和 SELinux 状态会
  与正常系统不同。

## 许可

Apache-2.0。上游归属和本地修改见 [NOTICE](NOTICE) 与 [LICENSE](LICENSE)。
