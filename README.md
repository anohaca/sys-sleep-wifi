# sys-sleep-wifi 实验版

将安装包内的 atmosphere 目录合并到 SD 卡根目录，保留原有文件，重启 Atmosphère。若已有同名程序目录，请先核对是否冲突。停用时关机，移走 atmosphere/contents/4200000053574946 后重启。异常退出导致 Wi-Fi 未恢复时可在系统设置手动开启。

## 亮屏确认版

收到 ReadySleep 时读取 Wi-Fi 开关并关闭，保留第一次成功读取的状态。正常运行时每秒查询一次内屏状态。已观察到亮屏后，若内屏关闭且处于掌机模式，即使没有休眠事件也会执行相同逻辑。单纯插入底座不触发关闭。

休眠阶段等待 PSC 事件，不主动唤醒设备。ReadyAwaken 或 Awake 只恢复检查，不开启 Wi-Fi。监控期间每 250 ms 读取一次 lbl 的内屏开关状态，连续两次 Enabled 才允许恢复。过渡状态、查询失败及屏幕关闭均不会触发开启。后台检测到 Wi-Fi 重新开启会要求再次关闭，仍可能短暂联网。深度休眠或系统暂停本进程期间无法轮询。恢复时最多尝试 9 次，不保证重新连接到原路由器。插件不使用蓝牙服务或飞行模式。

本版以主机内屏为准，不检测电视亮屏。底座休眠后若内屏保持关闭，Wi-Fi 也会保持关闭，直到内屏亮起。系统开关读数不等同于实际射频或屏幕光输出。原状态只保存在内存中。异常退出、关机或重启可能需要手动重新开启 Wi-Fi。

使用 PSC AcknowledgeEx、自选模块号 126 和 NIFM、FS、LBL 依赖。服务初始化或注册失败会退出。同步 IPC 可能拖延休眠。尚未验证真机兼容性，请保留可离线访问 SD 卡的方式。

## 在 Apple Silicon Mac 构建和验证

使用 Homebrew LLVM 21、LLD 21、LZ4、系统 cc、Python 3 和 zip。首次构建准备依赖如下，已有 build/deps 时跳过克隆。

```sh
mkdir -p build/deps
git clone https://github.com/switchbrew/libnx.git build/deps/libnx
git -C build/deps/libnx checkout 846b36ed45ee65afaafc683edc77cb115b58c689
git clone https://github.com/switchbrew/switch-tools.git build/deps/switch-tools
git -C build/deps/switch-tools checkout 22756068dd0ed6ff9734c59cb4f99ebd3f62555b
python3 -m pip install --target build/python unicorn==2.1.4
bash build.sh
PYTHONPATH=build/python python3 test.py
```

使用 libnx 的部分源文件和独立入口，构建脚本检查 ELF 无动态重定位。测试从 ZIP 读取 PFS0 和 NPDM，解压 NSO 并核对分段校验值，然后在 Unicorn 中执行 ARM64 指令。内核、服务管理器、PSC、FSP、LBL、OMM 和 NIFM 均由测试替身模拟。

## 真机日志

SD 卡根目录 sys-sleep-wifi.log 追加记录。方括号是系统计数器换算的毫秒值，不是当地时间。OK 表示调用成功或状态事件，ERROR 后为原始 Horizon Result。重点对照以下记录。

- START lbl、START omm、START register 分别记录屏幕服务、运行模式和电源事件注册结果。
- PSC 记录电源阶段，SNAPSHOT 记录首次读取的开关，SLEEP disable 记录关闭请求。
- PANEL off、enabling、on、disabling、unknown 表示内屏状态变化。后台唤醒可出现 PSC Awake 和 PANEL off。
- GUARD re-disable 表示监控期间发现 Wi-Fi 再次开启并请求关闭。VERIFY 记录每次设置后的开关回读。
- LIT restore-on 表示连续两次确认内屏亮起后请求恢复。LIT confirmed 表示再次读取的开关与原状态相符。LIT retry-limit stop 表示已停止重试，未确认恢复成功。

休眠时缓存日志，在后台或正常唤醒后写入。未唤醒就断电会丢失缓存。文件超过 1 MiB 前清空重写，写入失败时最多暂存 8 KiB，缓冲满后丢弃旧记录。若 SM、文件服务或 SD 卡不可用，可能没有日志。不记录网络名称、密码或地址。
