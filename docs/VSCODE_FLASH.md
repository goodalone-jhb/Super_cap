# VS Code 烧录与调试

最新状态：用户要求暂用外部5V继续低功率假负载测试，当前固件 `SC_POWER_STAGE_ENABLE=1`、软件限流1A。外部5V连接前必须拆除U5或断开L1隔离损坏的SW引脚。不接电容组，SW1下电问题仍未修复。见 `docs/MT2492_POWER_OFF_REVIEW.md` 和 `docs/CONTROL_AND_BRINGUP.md`。

在 VS Code 中直接打开 `Super_cap` 项目文件夹，确保根目录可见 `.vscode`、`CMakeLists.txt` 和 `Super_cap.ioc`。
配置使用本机已有的 ARM GCC、CMake、MinGW Make、STM32CubeProgrammer、OpenOCD 和 Cortex-Debug 扩展，不需要安装新的烧录扩展。

## 图形菜单烧录

1. 接好 ST-Link 的 SWDIO、SWCLK、GND，确认板子正常供电，先断开超级电容和输出负载。
2. 在 VS Code 顶部菜单选择“终端 → 运行任务…”。
3. 在任务列表中选择 **`烧录并运行（ST-Link）`**。
4. 等待构建、下载和校验成功；成功后会复位运行。

任务会先配置并构建最新源代码，构建失败时不会继续烧录。
若 VS Code 提示构建失败后仍要继续，选择中止，不要使用旧固件继续。
也可按 Ctrl+Shift+B 单独构建。

## F5 烧录并调试

1. 打开左侧“运行和调试”（Ctrl+Shift+D）。
2. 从顶部下拉框选择 `STM32: 烧录并调试 (ST-Link)`。
3. 点击绿色三角按钮或按 F5。
4. 先构建，再通过 OpenOCD 下载，最后停在 `main` 入口；此时外设尚未初始化。
5. 按 F5 继续，或在需要查看的位置设置断点；Shift+F5 结束调试。

结束调试不能当成硬件关断操作。以后运行功率控制程序时，不要随意暂停 CPU 或设置断点，定时器可能继续输出；本配置尚未实现调试暂停时的功率级保护。
不要同时运行 CubeProgrammer 和调试会话，两者会争用 ST-Link。

## 文件与路径

- `.vscode/tasks.json`：构建和烧录任务，下载后校验并复位运行，SWD 速度为 1000 kHz；烧录任务标记为 VS Code 测试任务。
- `.vscode/launch.json`：Cortex-Debug/OpenOCD 调试配置。
- `.vscode/extensions.json`：扩展建议。
- 构建和下载统一使用 `build/vscode/Super_cap.elf`，避免下载其它目录中的旧文件。
- 可执行文件路径按本机安装位置配置；换电脑后需调整上述 JSON 中的工具路径。
- 任务使用独立的 `build/vscode` 目录，不依赖当前 CMake 扩展选中的构建目录。

应用已接入采样、控制和故障处理，当前因硬件故障保持纯采样配置。硬件修复后恢复功率模式时，烧录前拨码 OFF，使用“烧录并运行”，校准完成后须 OFF 稳定再 ON 才启动。F5 只用于停功率后的状态排查，默认禁止调试器连接时启能。最新状态见 `docs/CONTROL_AND_BRINGUP.md`，烧录成功不代表已经完成功率验证。
