#!/system/bin/sh

logcat -d -v brief 2>/dev/null | \
    grep -Ei 'KernelSU|KsuCli|sukisu|seccomp|libsu|install result|driver install|could not retrieve|Created process|cost=' | tail -200
