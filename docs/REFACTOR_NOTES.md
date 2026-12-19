# 超电重构版说明（第一版）

日期：2026-12-19  
基线：`Super_cap` 仓库 `main@734d91f0`（固件 V1.0.10，`6b19df3`）复制到本目录后重构。  
状态：**编译通过，未烧录，未实板验证**。重构版默认关闭 V1.0.9 新补偿（`SC_ASSIST_MODE=SC_ASSIST_OFF`），先恢复稳定控制链路与可靠采样，再逐步重新引入新算法。

## 设计目标与依据

- 先保证 100 kHz ADC 采样和原始保护不被其他任务挤占。
- 修复电流采样链路的几个具体风险：注入组通道切换干扰、规则/注入转换混用、软件 STOP 后首转换异常、采样窗口按固定 100 点平均。
- 把 1 kHz 基础控制从 ADC 中断移出，独立定时器运行；慢速功率观测不再进入 ADC 中断。
- 保留 V1.0.8 的稳定控制核心：参考斜坡 + 电压前馈/PI + 放电斜率补偿 + 增量电流 PI/动态峰均余量 + 30 A 可恢复暂停。V1.0.9 补偿代码保留但默认不编译进控制路径。

## 主要改动

### 1. 中断与时序拆分

| 层级 | 实现 | 优先级/频率 |
| --- | --- | --- |
| ADC 快路径 | `ADC1_2_IRQHandler` → `SuperCap_ADCInterrupt()`：读取注入结果、即时轨/过压检查、原始 30 A 暂停、窗口累计、相位扫描、ADC 中断耗时统计；只在存在待写 PWM 占空比时做轻量 CCR 补写 | 最高，100 kHz（`ADC1_2_IRQn` 优先级 1） |
| 基础控制 | 独立 `TIM7` 更新中断 → `SuperCap_ControlTimerISR()` → `SC_ControlTick()`：窗口快照、测量滤波、校准状态机、电压/电流控制、状态机、PWM 更新 | 中，1 kHz（TIM7 优先级 2，低于 ADC，高于 SysTick 15） |
| 慢任务/维护 | `SuperCap_Process()` 主循环：CAN、遥测、LED、故障复位重试 | 最低，非实时 |
| 新功率补偿 | `SC_ASSIST_MODE` 默认 `OFF`，不执行观测器；如以后设为 `SHADOW/ACTIVE`，它在 1 kHz 控制节拍中执行，不再进入 ADC 中断 | 可选 |

补充：

- 取消原先把 1 kHz 控制塞进第 100 个 ADC 中断的做法。
- ADC 中断入口记录 `last_isr_cycles`/`max_isr_cycles`/`isr_over_budget_count`，并新增相邻 ADC 中断间隔超 1.5 个采样周期的 `adc_sample_gap_events`/`adc_max_sample_gap_cycles`。
- 控制中断新增 `control_tick_count`/`last_control_cycles`/`max_control_cycles`/`control_over_budget_count`。
- PWM 占空比由 1 kHz 控制拍计算；若 TIM1 接近更新边界不能立即写 CCR，则置 `pwm_update_pending` 并由 ADC 快路径在安全窗口补写。**不能只在 1 kHz 重试**，因为 TIM7 与 TIM1 频率为精确 100:1，固定在边界内时会每次都失败。
- ADC 窗口按实际样本数求平均（不再假设计算窗口固定 100 点），并统计 `adc_window_samples`/`adc_window_min_samples`/`adc_window_max_samples`/`adc_empty_windows`。
- `SC_StartInjectedSampling()` 在使能 ADC 后显式调用 `LL_ADC_INJ_StartConversion(ADC1/ADC2)` 置位 JADSTART，再启动 TIM6；ADC2 保持 `ScanConvMode=ADC_SCAN_ENABLE` 才能配置 2 个注入 rank。

### 2. ADC 电流采样链路修复

参考 ST 官方资料：

- [AN5346 — STM32G4 ADC use tips and recommendations](https://www.st.com/resource/en/application_note/an5346-stm32g4-adc-use-tips-and-recommendations-stmicroelectronics.pdf)：G4 ADC 输入多路开关在转换中切换会干扰正在进行的转换；多通道应用可将每个通道成对扫描，只取每对第一个结果。
- [STM32G431xx/441xx 勘误表 DM00502298](https://www.st.com/resource/en/errata_sheet/dm00502298-stm32g431xx441xx-device-errata-stmicroelectronics.pdf)：注入数据可能写入错误 `JDRx`（JADSTP 时机）、规则/注入转换混用可能转错通道/返回零等。
- [AN2834 — How to optimize ADC accuracy in STM32 MCUs](https://www.st.com/resource/en/application_note/cd00211314.pdf)：参考电压、源阻抗、采样时间、电源/地噪声对精度的影响。

实现：

1. **成对注入序列（通道切换干扰 workaround）**
   - ADC1 注入 4 个 rank：`PA0(电流) → PA0(丢弃) → VOPAMP1(输出电压) → VOPAMP1(丢弃)`，读取 `JDR1` 和 `JDR3`。
   - ADC2 注入 2 个 rank：`PA6(输入电压) → PA6(丢弃)`，读取 `JDR1`。
   - 每次 100 kHz 触发，ADC1 4×(47.5+12.5)=240 个 ADC 周期（约 5.65 µs），ADC2 120 个周期（约 2.82 µs），均小于 9.8 µs 最短触发周期；有效结果仍为 100 kHz。
   - `main.c` 的 `MX_ADC1_Init`/`MX_ADC2_Init` 和 `Super_cap.ioc` 同步修改；`SC_ConfigurationValid()` 校验注入序列长度。
2. **不再混合规则/注入转换**
   - 删除 V1.0.10 在注入采样运行期间用 ADC1 规则通道测 VREFINT 的逻辑（`SC_StartIdleReference`/`SC_CheckIdleZero`）。
   - 校准阶段：先停止注入采样，使用 ADC1 规则通道（软件触发、单次转换）每 20 ms 读 VREFINT，连续 2 s 稳定（3150–3450 mV、相对锚点漂移 ≤60 mV）后，停止规则转换并启动注入组，再进入约 1 s 零点窗口。
   - 正常运行后不做规则/注入混用；零点在启动/关断/故障复位后重新校准，运行中冻结。
3. **STOP 后首转换异常处理**
   - 停止注入组前先停 TIM6，等待约 2000 个 CPU 周期（11.8 µs，长于 4-rank 序列）再发 JADSTP，然后等 JADSTART 清零再禁 ADC。
   - 启动注入后丢弃前 `SC_ADC_START_DISCARD_WINDOWS=5` 个控制窗口；零点窗口只累计后续有效样本。
4. **失败处理与等待**
   - VREF 读到 0/满轨视为“基准尚未就绪”，继续等待而不再当 ADC 故障停机；只有转换超时或稳定窗口/零点检查失败才按原逻辑处理（标称零点失败默认持续重采不锁故障 4，与原 V1.0.10 一致）。
   - 开关在零点/基准校准期间拨到 ON：清零进度并要求拨回 OFF（软件故障复位保留的恢复资格除外）。
5. **可见诊断**
   - 新增/保留字段：`g_supercap_adc_diagnostic` 的 `calibration_phase`（0=VREF等待，1=零点窗口）、`vref_stable_ms`、`zero_window_samples`、`idle_vref_mv`、`zero_valid/zero_failure_flags`、`adc1_jsqr` 等。
   - `SC_Status` 新增 ADC/控制时序统计字段，可通过 ST-Link 读取；CAN 协议未变。

### 3. 其他保持或修改

- `SC_ASSIST_MODE` 默认从 `SHADOW` 改为 `OFF`。V1.0.9 代码仍在，若改成 `SHADOW` 只在 TIM7 控制拍计算，不再占用 ADC 中断；未实板验证前不建议改 `ACTIVE`。
- 中断拆分后控制节拍仍为 1 kHz；原控制参数、CAN 帧格式、保护阈值、故障码、上电/恢复流程尽量保持 V1.0.10 行为。
- 保留 `SuperCap_SafetyTick()` 的采样超时保护；故障后软件自动复位重试行为保持原样（测试时故障后请先拨 OFF）。
- 原上游文档和 `docs/PROJECT_CONTEXT.md` 保留，重构说明以本文为准。
- 已知行为差异：简化校准后，READY 待机期间不再像 V1.0.10 那样滚动更新零点和周期复查 VREF+；校准只在启动、运行中关断、故障复位后重新执行。若需长时间待机后立即上功率，应先在 OFF 状态等待校准完成；这是后续可单独验证恢复的功能。
- ADC 轨检查/过压触发在 `CALIBRATING` 状态跳过（功率级关闭，避免软件 STOP 后的首转换异常误报）；校准完成进入 READY 后恢复。

## 构建与验证

工具链（本机 STM32Cube 附带）：

- CMake 4.3.1、Ninja 1.13.2、`arm-none-eabi-gcc` 14.3.1（`gnu-tools-for-stm32/14.3.1+st.2`）。

构建结果（2026-12-19，Debug 配置，`supercap_app.c`/`supercap_control.c` 按工程设置 `-O2`）：

```text
RAM:   3752 B / 32 KB (11.45%)
FLASH: 50836 B / 128 KB (38.78%)
```

产物：

- `build/vscode/Super_cap.elf`
- `build/vscode/Super_cap.hex`
- `build/vscode/Super_cap.bin`

验证范围：

- 已通过 CMake + GCC 构建，`-Wall` 无警告；另外用 `-Wextra -Wshadow -Wdouble-promotion -Wfloat-conversion` 对 `supercap_app.c`/`supercap_control.c` 做过 `SC_ASSIST_MODE=0/1` 语法检查，均通过。
- **未做**：未烧录、未用 ST-Link/示波器/逻辑分析仪验证、未实板测试；不能把编译通过当成功能或安全验证。
- `Super_cap.ioc` 已同步 ADC 注入序列；以后若用 CubeMX 重新生成，请核对 `main.c` 中 4+2 注入 rank 和 `SuperCap_Init` 的直接寄存器配置是否保留。

## 下次上板先验证什么

1. 先保持 OFF、使用限流电源/低能量；上电顺序先建立 5V/VREF+ 再确认 MCU，观察校准是否在约 3.2 s 内完成：`calibration_phase` 从 0 到 1，`vref_stable_ms≈2000`，`idle_vref_mv` 与万用表 VREF+ 一致，`zero_valid=1`，`zero_counts` 约 2054–2066（PA0≈1.64–1.65 V、VREF+≈3.27 V），空载电流接近 0。
2. 用 ST-Link 读：`adc_window_samples`（应接近 100）、`adc_empty_windows=0`（该项从注入启动后才计数，不包含 VREF 等待阶段）、`adc_sample_gap_events=0`（或极少）、`max_isr_cycles` 应远低于 1499（最短采样周期 1666 周期的 90%），`isr_over_budget_count=0`、`max_control_cycles` 远低于 85000、`control_over_budget_count=0`、`pwm_update_deferred` 是否偶发但能通过 pending 重试收敛。
3. 待机稳定后用万用表和示波器对照 PA0、VREF+、5V、3.3V；再在低功率下观察 D4 测量有效位、current_limit_*、fault、previous_fault，任何 fault 8/过流先拨 OFF。
4. 测量链和时序确认正常后，再单独验证 V1.0.9（先 SHADOW，再 ACTIVE），不要在同一个测试里同时调新补偿和硬件修复。
5. 功率级维修后的 Vgs、死区、首脉冲、反向能量路径仍按原安全要求先做硬件验证；重构固件不替代这些验证。
6. 注意 fault 8 反向电流门槛约 -0.5 A，按当前换算只相当于约 6.2 个 ADC 码；即使软件链路修复，硬件/地弹/基准噪声仍需实测确认不超过这个余量。
