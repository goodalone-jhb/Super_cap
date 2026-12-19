# Super_cap 项目记忆与开发交接

## 接手先看

**记录截至 2026-12-19，固件 V1.0.10，Git 基线 `main@6b19df3`。** 这份记录将对话、网表、代码、离线回放和 ST-Link 实测合并整理，按当时的版本和测试条件解释结果。下次会话先看本节、最近一次试验和待办，再按任务查后文。

- **最近一次实板测试触发了故障 8。** 3S 电池供电，未接 CAN。拨码 ON 时曾运行到约 21.8 V，随后发现 `fault_restart_count=1`、`previous_fault=8`，固件已自动复位并再次发波。没有抓到触发前连续 5 ms 的电流波形，真实反灌与采样误差仍待区分。
- **最后一次只读快照**为 SW2 OFF、状态 2、当前故障 0、SD 高、两路 MOE 关闭、占空比 0，输入约 11.19 V，输出仍有 2.52 V，显示输入电流约 0.006 A。这个记录只描述当时的状态，后续接线、残压和上电状态需要重新核实。
- **零点失配已有修复和部分实板验证。** 旧版把 2606 码保存为零点，供电稳定后约 2059 码被换算成 +44 A。新版正常供电待机实测 2059.8 码附近，电流约 ±0.01 A。先上 MCU、后上 5V 的完整异常时序通过主机回放，尚缺同样顺序的新版实板复测。
- **尚未解决**高压带载掉电、运行中电流准确度、近 22 V 电压大幅跳动、反向电流触发原因、ADC 中断超预算和曾烧毁驱动器的根因。最新一次试验中用户只确认“已接电容组或负载”，没有确认具体接了哪一种、负载功率、容量及初压。
- **控制器仍为影子模式**。新功率补偿参与计算，实际 PWM 用原电压环、输入电流环和斜率前馈。`SC_ASSIST_SHADOW` 仍允许功率输出。用户此前要求保留现有电流内环、参考斜率和 360 W 处理方式，另有新要求时以新要求为准。
- 本次只整理文档。上次程序已由用户烧录，读回的 53,100 字节与当时 `build/vscode/Super_cap.elf` 导出的镜像一致。以后改代码、重编译或重刷后重新核对。

## 2026-12-19 重构版（工作区 `超电/`，未实板验证）

- 本目录是从 `main@734d91f0`（V1.0.10）复制到 `超电/` 后做的第一版重构；尚未烧录、未实板测试。详细说明在 `docs/REFACTOR_NOTES.md`。
- 中断拆分：100 kHz ADC ISR 只做注入结果读取、即时保护、原始过流暂停和窗口累计；1 kHz 控制搬到独立 TIM7（优先级 2，低于 ADC 优先级 1）；主循环负责 CAN/遥测/故障重启；V1.0.9 补偿默认 `SC_ASSIST_MODE=OFF`，不再进入 ADC 中断。
- ADC：按 AN5346 将注入通道成对扫描（ADC1 4 rank：PA0×2 + VOPAMP1×2；ADC2 2 rank：PA6×2），只取每对第一个结果；停止注入组后才用 ADC1 规则通道测 VREFINT，避免规则/注入混用；启动/重启丢弃 5 个控制窗口；窗口均值按实际样本数计算；增加 `adc_gap`、`adc_window_*`、`control_over_budget_count` 等诊断。
- 校准：注入停止时等待 VREF+ 稳定 2 s（3150–3450 mV、漂移≤60 mV），再启动注入做约 1 s 零点窗口；标称零点失败默认持续重采不锁故障 4；开关在校准中拨 ON 会清零进度。
- PWM：1 kHz 控制拍计算占空比；边界保护失败时由 ADC 快路径补写 CCR，避免 TIM7 与 TIM1 精确 100:1 锁相时永久推迟。
- GPT-6.3 Astra（high）只读复核发现两处启动阻断并已修复：ADC2 `ScanConvMode` 需为 `ADC_SCAN_ENABLE` 才能保留 2 个注入 rank；直接启动注入组后需显式置位两路 `JADSTART` 再启动 TIM6。同时修正 guard 循环回绕、启动自检在 VREF 未就绪时误报 fault 2、校准窗口空窗计数、前 5 窗仍触发轨保护、TIM7 清除新过流暂停的竞态，以及使能临界区复核过压/拨码 OFF pending 标志。
- 构建：CMake + Ninja + arm-none-eabi-gcc 14.3.1 Debug 通过；RAM 3752 B（11.45%），FLASH 50852 B（38.80%）；产物 `build/vscode/Super_cap.elf/.hex/.bin`。额外 `-Wextra` 等警告检查通过（默认离线和 SHADOW 配置语法均通过）。
- 已知差异：READY 待机不再滚动更新零点/复查 VREF+，仅在启动、关断、故障复位后校准；fault 8 门槛约 6.2 个 ADC 码，硬件噪声需实测确认。
- 实板烧录记录（2026-12-19）：用户连接 ST-Link 后，已用 STM32CubeProgrammer v2.23.0 经 SWD 将 `build/vscode/Super_cap.elf` 下载到 STM32G43x/G44x（Device ID 0x468，NVM 128 KB），下载并校验成功，软件复位运行；连接时目标电压 3.27 V。尚未记录复位后的校准、CAN/ST-Link 运行数据。
- 实板热连接只读（2026-12-19，SW2 OFF，负载断开）：校准成功，状态 2（READY）、fault=0、zero_valid=1、zero_updates=1、zero_resets=0；首次复位时自检 VREF 尚未建立（`vref_mv_from_cal=2399 mV`、`adc1_pa0_short/long≈2624`），随后 `idle_vref_mv=3304 mV`、`zero_counts≈2059.4`，证明 MCU 先上电、5V/VREF+ 后建立的路径下校准没有沿用错误零点。`zero_failure_flags=2`（原始极差约 27 码，默认仅记录不拒校）。`max_isr_cycles=476`、`isr_over_budget_count=0`、`max_control_cycles=2493`、`control_over_budget_count=0`；但发现 `adc_sample_gap_events≈4/s`、最大间隔 4089 周期，定位为 `SuperCap_Process`/`SC_QueueCANReport` 在关中断状态拷贝 328 字节 `SC_Status` 的 `memcpy` 导致。
- 已修复上述临界区：遥测快照不再关中断拷贝整结构；CAN 上报只关中断拷贝所需字段，`HAL_FDCAN_AddMessageToTxFifoQ` 移出关中断区。重编译 FLASH 50836 B，重新烧录校验成功。再次热连接只读（复位后约 5 s，SW2 OFF）：状态 2、fault=0、`calibration_phase=1`、`vref_stable_ms=2000`、`idle_vref_mv=3309 mV`、`zero_counts=2059.43`、`zero_valid=1`、`zero_resets=0`、`zero_average=2059`、原始极差 32 码（flags=2 仅记录）；`input_v=11.22 V`、`output_v=0.007 V`、`input_a≈0.002 A`；`adc_window_samples=100`（min 98/max 100）、`adc_empty_windows=0`、`adc_sample_gap_events=0`、`adc_max_sample_gap_cycles=1745`；`max_isr_cycles=473`、`isr_over_budget_count=0`、`last_control_cycles=1370`、`max_control_cycles=2485`、`control_over_budget_count=0`。CAN 未接总线时 `can_last_error_code=3`、发送错误计数增加，属预期；`DHCSR.C_DEBUGEN=0`。
- 空载功率上电（SW2 ON，输出端未接超级电容/大负载，仅板上输出电容）：约 1 分钟后状态 5（RUNNING）、fault=0、`switch_raw=1/switch_enabled=1/sd_high=0`，100 kHz PWM 占空比约 65%～67%，`pwm_sync_fault=0`，`pwm_update_deferred` 约 2.6% 但均收敛；`output_v` 在约 20.7～21.8 V 间缓慢摆动、`reference_v=22.0 V`，输入 11.18 V，平均输入电流约 0.43～0.45 A、1 ms 窗口峰值约 5.7～6.8 A；`current_limit_raw_events=0`、`current_limit_average_events=0`、`current_pause_active=0`，`current_limited` 标志常为 1（非 30 A 限流触发）；`max_isr_cycles=611`、`isr_over_budget_count=0`、`adc_sample_gap_events=0`、最大采样间隔 1839 周期、窗口 100（min 98/max 100）、空窗 0、`max_control_cycles=4171`、`control_over_budget_count=0`。此轮未接超级电容组，空载摆动可能与输出电容很小/无负载环路特性有关；下一步需在 OFF 后接超级电容或安全负载验证带载稳压。
- 超级电容组充电验证（2026-12-19，3S 输入约 11.2 V，SW2 OFF 时校准，电容初压 7.73 V 后拨 ON）：状态 5（RUNNING）、fault=0；充电到 17.41 V 时输入已跌至 10.19 V、输入平均电流约 9.01 A、1 ms 窗口峰值 21.40 A、斜坡 1.707 V/s，期间 `current_limit_raw_events` 累计 26 次（原始码触及 1687/阈值 1688，最近一次入口滤波电流 14.20 A），`current_limit_average_events=0`、`current_pause_active=0`、无故障；随后充到 22.00 V 并保持：`output_v=22.001 V`、`reference_v=22.0 V`、输入电压恢复 10.95 V、输入平均电流降至约 0.95 A、控制峰值约 6.09 A，原始限流暂停累计 28 次且无新增，`bank_pause_events=0`。全程 `max_isr_cycles=629`、`isr_over_budget_count=0`、`adc_sample_gap_events=0`、最大采样间隔 1870 周期（11.0 µs）、窗口 100（min 98/max 100）、空窗 0、`max_control_cycles=4157`、`control_over_budget_count=0`；`fault_restart_count=1/previous_fault=11` 为上下电留下的历史记录，当前 fault=0。零点 `zero_valid=1`、`zero_counts≈2059.6`、原始极差约 26 码（flags=2 仅记录）。结论：重构版 OFF 基线空载及 22 F 超级电容从 7.73 V 充到 22.0 V 均成功，PWM/稳压/保护/采样时序正常，电流换算在充电过程中有合理响应；带 100 W 负载的掉压问题尚待下一步复测。
- CAN/战斗界面链路（2026-12-19）：C 板未上电时因无 ACK，FDCAN 进入 bus-off 且固件无自动 bus-off 恢复；复位 MCU 后 bus-off 清除，C 板上电后 `can_status_sent` 持续增长（10 Hz 周期帧），`can_bus_off=0`、`can_last_error_code=0`、`can_tx_error_count=0`，`CAN_STB` 为低（收发器正常模式）。`can_status_errors` 仍约 1 次/秒（成功约 85%～90%），ST-Link 长时间静置后仍出现，原因待查（可能是软件超时/中止或 C 板/数传侧偶发未 ACK）；需在战斗界面确认掉帧情况，后续可查 CAN 服务或加 bus-off/错误恢复。CAN 在线时 `adc_sample_gap_events` 仍为 0，未观测到 CAN 影响 ADC。
- 超级电容已接近满电（约 21.1 V）时 SW2 ON 且未接外部负载：状态 5（RUNNING）、fault=0、`output_v=21.9999 V`、`reference_v=22.0 V`、输入 11.08 V、输入平均电流约 0.45 A、1 ms 峰值约 7.17 A、占空比约 67.2%，`current_limit_raw_events=0`、`current_limit_average_events=0`、`current_pause_active=0`；`zero_valid=1`、`zero_failure_flags=0`（极差约 11 码）、`zero_counts≈2057.9`；`max_isr_cycles=521`、`isr_over_budget_count=0`、`adc_sample_gap_events=0`、最大采样间隔 1778 周期、窗口 100（min 98/max 100）、空窗 0、`max_control_cycles=4042`、`control_over_budget_count=0`。重构版 OFF 基线的空载、超级电容充电、22 V 恒压保持和在线 CAN 基线均通过；尚缺 100 W 带载掉压复测。
- 战斗界面截图确认（2026-12-19）：C-BOARD ONLINE、CAN 0x000 LIVE、超级电容 22.00 V / 100%、输入电流 +0.38 A、运行、无故障，界面 packet loss 0%。固件内 `can_status_errors` 仍约 1 次/秒但界面无丢包，推测是固件状态帧缓冲/超时统计的内部计数问题（后续可优化），不影响当前显示与状态链路。重构版 OFF 基线验证完成（校准/零点/ADC/中断时序/PWM/7.73→22 V 充电/22 V 恒压/CAN/战斗界面）；未做 100 W 带载掉压复测。
- C 板+车电机带载测试（2026-12-19，用户手动操作电机，测试后只读快照）：用户反馈稳定性正常、不再抽搐，但较大负载仍掉压（旧问题）。测试结束后只读快照为状态 5 RUNNING、fault=0、`output_v=22.0005 V`、`reference_v=22.0 V`、输入 10.84 V、输入平均电流 1.02 A、控制峰值 6.94 A、占空比约 67.6%，`current_limit_raw_events=0`、`current_limit_average_events=0`、`current_pause_active=0`；ADC 零点/时序正常：`zero_valid=1`、`zero_failure_flags=0`（极差 11 码）、`zero_counts≈2058.1`、`adc1_pa0_short/long≈2059`、`adc2_pa0_long≈2059`、`idle_vref_mv≈3309 mV`、`max_isr_cycles=521`、`adc_sample_gap_events=0`、最大间隔 1774 周期、`max_control_cycles=4042`、超预算 0。此次快照是卸载后恢复态，未捕捉到掉压瞬间的占空比/参考/限流数据，下一步需在电机加载保持期间连续只读记录。
- SHADOW 切换（2026-12-19）：烧录前 GPT-6.3 Astra（high）只读复核给出有条件 GO；建议直接做 SHADOW 带载测试（只计算不改 PWM），同时观察掉压和 assist 输出；注意 3 A 纹波清窗、输出≥22 V 或单窗口跳变>0.15 V 会清历史但保留 energy_j、暂停时重置参考；预计控制 1 kHz/TIM7 预算充足，ADC 优先级更高可抢占。已备份 OFF 构建到 `build/off_baseline/`，把 `Core/Inc/supercap_config.h` 的 `SC_ASSIST_MODE` 改为 `SC_ASSIST_SHADOW`，重编译 FLASH 52620 B、RAM 3952 B，`-Wall -Wextra` 严格检查通过，烧录并校验/复位成功。新 ELF 符号：`controller=0x20000514`（SC_Assist 196 B，energy_j offset148、fast_w 152、slow_w 156、load_w 160、target_w 164、scheduled_weight 168、weight 172、integral 176、correction 180、preview 184、current_ceiling 188、voltage_request 192）；`g_supercap_adc_diagnostic=0x20000634`、`g_supercap_fault=0x200006c4`、`g_supercap_status=0x200006c8`。复位后只读：READY、fault=0、SW2 OFF、zero_valid=1、flags=0（极差12码）、idle_vref=3306 mV、max_isr=473、gap=0、maxgap=1745、max_control=2497（READY 未调控制器，assist 尚全 0）；当前 C 板未提供 ACK，CAN 暂时无 ACK，不影响 ST-Link 测试。下一步：SW2 ON 进入 RUNNING 后确认 SHADOW 字段更新及控制时序，再在电机加载期间连续采样掉压与 assist 数据。
- SHADOW 运行与带载掉压关键快照（2026-12-19，SW2 ON，未额外加载时）：RUNNING/fault=0，输入 10.62 V、输出 21.89 V、参考 21.97 V、输入平均电流 2.84 A（峰值 11.36 A、峰均差 8.5 A），`pulse_fraction=0.75`、`bank_max_duty_ms=500`、`current_limited=0`、`current_limit_raw/average_events=0`；SHADOW 时序正常（`max_isr=611`、gap=0、maxgap=2046、`max_control=3771`、超预算0），但 `assist.state=4`（UNCERTAIN）、`ticks/blocks=0`，`fast/slow/load/target/weight/integral/correction` 全 0，原因是峰均差 8.5 A ≥ `SC_ASSIST_RIPPLE_A=3.0 A`，每个控制拍都清窗；GPT 之前警告的纹波清窗问题已实际复现。
- 带电机负载掉压快照（2026-12-19，连续采样脚本因 ST-Link 读取异常只拿到单点，但抓到关键状态）：状态 RUNNING/fault=0；`output_v=17.70 V`、`reference_v=22.0 V`、输入 9.98 V、输入平均电流 5.47 A（峰值 14.75 A）、输入功率约 54.9 W、`bank_slope≈-0.125 V/s`（电容放电约 49.3 W）、**`pulse_fraction=0.75`（75% 最大占空比）、`pwm_duty_permille=750`、`bank_max_duty_ms=500`**、`current_limited=0`、`current_limit_raw/average_events=0`、`current_pause_active=0`；SHADOW `assist.state=4`（UNCERTAIN）、权重/补偿仍为 0（加载时峰均差约 9.3 A>3 A）。关键结论：这次掉压时电压环**已经把占空比推到 75% 上限**，不是电流限流，也不是 PI 没往上推；新补偿最终同样受 `maximum_duty=0.75` 限幅，ACTIVE 即使打开也无法超过 75% 上限，必须先解决最大占空比/调制/功率级转换能力或输入电压问题；同时 SHADOW 观测器需先处理峰均差清窗门限才能用于评估。
- 电机停后快照（2026-12-19）：RUNNING/fault=0，输出已回升到约 21.14 V（参考 22 V）、输入 10.12 V、输入平均电流约 2.75 A、峰值约 9.6 A，仍处于 `pulse_fraction=0.75 / pwm_duty_permille=750`、`bank_max_duty_ms=500`，持续以最大占空比给电容充电；SHADOW 仍 `state=4 (UNCERTAIN)`、`blocks=0`、`weight/correction=0`。说明在较低输入电压下 75% 最大占空比本身已不足以在 22 V 附近维持 100 W 负载；带载掉压时电压环没有剩余占空比余量。
- 换新 3S 电池后的带载复测（2026-12-19，50秒/100秒后台 ST-Link 连续采样成功，267/325 点，SW2 ON、C 板供电、电机负载）：无负载 CV：`Vout=22.00 V`、`Vin=11.17 V`、平均输入电流约0.92 A、峰值约6.6 A、占空比667‰。加载后约1.4 s内维持22 V、输入电流约2.8 A、占空比升到702～718‰；t≈3.2 s 起占空比到 **750‰ 上限**后输出电压持续下降，约40 s 时降到最低 **17.96 V**；期间输入电压从11.17 V降到约10.68 V，输入平均电流升到约8.4 A、1 ms峰值约18.3 A，`current_limited=0`、`current_limit_raw/average_events=0`（累计仍为8/0，无新增）、`current_pause_active=0`、fault=0；卸载后占空比仍750‰，输出缓慢回升（约20.97 V @ t≈63.6 s，输入约10.96 V、平均3.3 A）。全程 ADC/时序正常（`max_isr=611`、`max_control≤3866`、超预算0）。结论：新电池下输入未塌到旧电池的9.98 V（最低10.68 V），但占空比仍先顶到75%上限并直接导致输出掉压；这是软件占空比上限/有效转换余量瓶颈，不是30 A限流；SHADOW因峰均差8.5～9.9 A>3 A仍全零（UNCERTAIN）。
- GPT 复核后分步修改（2026-12-19）：第一步备份 `build/shadow750_backup/`，仅把 `SC_ASSIST_RIPPLE_A` 3.0→12.0 A，重编译 FLASH 52616 B/RAM 3952 B 并烧录（SW2 OFF，READY/fault0）。SW2 ON 后低电压大电流充电阶段因峰值接近 30A、峰均差可达20A 仍会清窗；等待约12 s 到输出约21 V、平均3.25 A/峰值10.03 A（峰均差6.8 A<12A）后确认 SHADOW 正常工作：`assist.state=1 (TRACKING)`、`ticks=9`、`blocks=15`、`energy_j≈4146 J`、`fast_w≈32.5 W`、`slow_w≈34.0 W`、`load_w≈0.19 W`、`target_w≈137.1 W`、`scheduled_weight≈0.369`、`weight≈0.155`；`correction=0`、`preview/current_ceiling/voltage_request=0.75`（占空比仍受750‰上限时无 duty_room，SHADOW不改PWM）；`max_isr=605`、`gap_events=0`、最大间隔约2045周期、`max_control=4323`、超预算0。该版备份到 `build/shadow750_ripple12_backup/`。
- 第二步按 GPT 复核单独把 `SC_POWER_PWM_MAX_DUTY_PERMILLE` 从750‰改为775‰，重编译 FLASH 52624 B/RAM 3952 B，严格警告检查通过，SW2 OFF 下烧录校验复位成功：READY(2)、fault=0、SW2 OFF、CAN正常、`zero_valid=1`、`zero_failure_flags=0`（极差11码）、`idle_vref=3306mV`、`max_isr≈477`、`max_control`未进入控制器；输入约11.19V，超级电容约21.4V。下一步：SW2 ON 空载确认 775‰/SHADOW/时序，再短时递增加载复测掉压并观察占空比是否超过750‰、输出电压/温升/Vgs等。
- 775‰ SHADOW 带载复测（2026-12-19，后台 ST-Link 连续采样 309 点，C板供电、电机负载，SW2 ON）：空载 CV：`Vout=22.00 V`、`Vin=11.06 V`、平均电流≈1.0 A、峰值≈5.7 A、占空比≈674‰；加载后占空比升到 **774‰**（`pulse_fraction=0.775`，新上限775‰），输出最低 **19.96 V**（此前750‰时最低17.96 V，抬升约2 V）；输入最低约 **10.70 V**（从11.08→10.70 V），输入平均电流最高约 **8.35 A**、1 ms峰值最高约 **17.0 A**；全程 `current_limited=0`、`current_limit_raw/average_events` 新增0、`current_pause_active=0`、fault=0、ADC/控制时序正常。卸载后输出恢复到22.00 V、占空比回落到约674‰。SHADOW 12A阈值在加载期间正常累积：state在 TRACKING/DRAINING 间切换，blocks=15，`load_w≈74～110 W`、`target_w≈140～200 W`、`scheduled_weight≈0.32～0.62`、`weight≈0.09～0.16`；`correction≈0`（占空比仍顶在775‰上限、duty_room≈0，SHADOW不改PWM），到22V恒压时进入CV并清零。结论：提高最大占空比到775‰真实改善了掉压（同电机负载下输出最低从17.96V升到19.96V），但仍会顶到新上限，重载掉压尚未完全解决；下一阶段需先做温升/Vgs/效率观察，再让 GPT 复核是否继续分步提高占空比上限或改调制/硬件，并评估在出现 duty_room 后开启 ACTIVE。
- GPT-6.3 Astra（high）对775‰复测复核（2026-12-19）：PWM指令封顶仍是明确控制约束，2 V改善且无限流事件，但不足以断言是唯一主因或排除功率级/电池内阻/热限制；在代码前馈口径下 Vin=10.70V 时19.96V/22V理想占空比约651‰/673‰（比775‰低124‰/102‰），但非实机有效裕量；100kHz周期10µs下775‰/800‰分别留2.25µs/2.0µs关断窗，DTG=85约500ns；配置理论电流增量预算约33.0A→34.1A，SC_ESTIMATED_PEAK_LIMIT_A=45A不是实测保护，825‰会被编译期拒绝。结论：GO 仅限保持 SHADOW 做硬件测量；NO-GO 继续升占空比或启用 ACTIVE。下一步先在775‰实测高低侧相对源极Vgs、真实死区与自举刷新、板端输入/输出电流与电池压降、效率、MOS/电感/驱动/分流器温升；确认安全后才可只改 supercap_config.h 参数分步试 800‰ 并复测，且需再次复核；SHADOW 的 target_w/load_w 波动需与已知负载/独立功率测量对照，correction=0符合duty_room耗尽。
- 用户决定跳过GPT硬件前置测量，改最大占空比到800‰（备份775版本 build/shadow775_ripple12_backup，重编译 FLASH 52624 B/RAM 3952 B，严格警告通过；SW2 OFF 下烧录校验复位；因上电时C板无ACK，CAN进入bus-off，ST-Link功能正常）。800‰ SHADOW 带载复测（2026-12-19，后台连续采样459点，90s）：空载CV Vout=22.00V/Vin=11.07~11.11V/I≈0.5~0.8A/峰值≈5.8~6.1A/占空比≈671‰；加载后占空比到800‰（pf=0.800，bank_max_duty_ms=500），输出最低约 **21.04 V**（775‰时19.96V、750‰时17.96V，继续改善约1V），输入最低约10.63V，输入平均电流最高约9.48A、峰值最高约19.75A；`current_limited=0`、average限流0、无暂停、无fault；raw限流事件累计51次（均在采样开始前的低电压大电流充电阶段，加载/卸载期间无新增）。卸载瞬间输出过冲最高22.315V，短暂进入状态7（OVERVOLTAGE_RECOVERY）约0.4s后自动恢复RUNNING/22.00V，无锁存fault（需注意突然卸载的过冲/恢复行为）。SHADOW加载期间正常 tracking/draining：blocks=15、load_w≈97~116W、target_w≈149~164W、weight≈0.03~0.06（峰均差约10.8A接近12A阈值，confidence低）、correction≈0（仍顶800‰无duty_room）。ADC/时序全程正常（max_isr605、max_control≤4902、gap_events=0）。下一步：SW2 OFF，检查MOS/电感/驱动/分流器温升并补硬件测量；CAN因上电时无ACK处于bus-off，需C板供电后复位MCU恢复；825‰会被编译期拒绝，暂不再提高上限或ACTIVE。
- 低电压充电抽搐现象（2026-12-19，用户报告+只读快照）：低电压充电阶段（约<18V）仍有频繁“抽搐撞限流”，18V以上明显好转、20V以上基本看不到。只读快照（约21.3V、SW2 ON、RUNNING/fault0）：duty/pf=800‰、输入约10.63V、平均输入约8.88A、峰值约18.7A、`current_limit_events/raw_events=37`、`current_limit_average_events=0`、`current_pause_active=0`、`current_limited=0`；SHADOW state=TRACKING/blocks=15，correction=0（顶800无duty_room）。此前800‰ 90s日志中 `raw_events` 在采样前低电压充电段累计51次，加载/卸载期间无新增；更早低电压大电流快照曾见输出15.6V、输入10.53V、平均9.37A、峰值29.94A、raw暂停≈13、average限流0。推测低电压抽搐主要来自**原始单点30A峰值暂停**（每次暂停5ms并重置控制器/参考，反复恢复造成抽搐），而非30A平均限流；低电压时充电/电压环需求大、占空比顶800、电感峰均差/峰值高，高电压接近CV时电流和峰值下降所以消失。与高/低电压共用800占空比上限有间接关系（800允许低V时更大电流/更高峰值），但直接触发是raw峰值保护；当前未改代码，后续需与GPT讨论降低低V充电需求/峰均差、软暂停/迟滞/滤波或原始峰值保护策略，且不能与重载掉压修复混淆。
- 低电压抽搐修前 GPT 复核与实现（2026-12-19）：GPT-6.3 Astra（high）确认主因判断成立并给 GO，建议保留 raw 30A 立即停 PWM、不去抖/滤波；暂停期间 RUNNING 已初始化时不逐拍 `SC_ControllerReset`，冻结参考/电压积分/峰值/斜坡状态，仅按新增 `current_limit_raw_events` 在1kHz侧把内部 `pulse_fraction` 每次回退20‰，恢复时同步 `previous_input_a=average_input_a` 由现有1.5‰/ms斜率爬回；启动/POWER_WAIT/故障/开关关闭仍走原 reset。另在配置加入 `SC_CURRENT_PAUSE_DUTY_BACKOFF=0.020f`、`SC_LOW_VOLTAGE_PEAK_LIMIT_A=27.0f`、`SC_LOW_VOLTAGE_PEAK_FADE_START_V=18.0f`、`SC_LOW_VOLTAGE_PEAK_FADE_BAND_V=2.0f`；`SC_ControllerStep` 用 `measured_ripple=clamp(peak-avg,0,base_target)`、`w=clamp((18-Vout)/2,0,1)`、`target=(1-w)*old_target+w*clamp(27-measured_ripple,0,base_target)`，16V以下软峰值目标全量、18V以上完全恢复旧目标；高V重载800‰行为不变。已改 supercap_app.c/supercap_control.c/supercap_config.h，编译通过（FLASH 52924 B、RAM 3952 B，严格警告检查通过），尚未烧录（等待 SW2 OFF）和实板验证；修后需再让 GPT 复核测试数据。
- 低电压修复实板与 GPT 修后复核（2026-12-19）：修复版已烧录（build/lowv_pause_fix；新 RAM 地址 controller=0x20000518/diag=0x20000638/fault=0x200006c8/status=0x200006cc）。用户从约14V充电到22V后反馈“改善很多了，但仍在撞限流，有一点点抽搐”。实板累计（充到22V后只读）：state RUNNING/fault0、Vout≈22.00V、raw_events/current_limit_events=278、pulse_count=279、average_events=0、current_limited=0、max_isr≈580、gap_events=0；本次低V充电时间序列日志未成功保存，只有累计值。GPT-6.3 Astra 修后复核：确认暂停冻结/回退有效（279启动与278raw事件吻合、平均限流0），但17V淡出段仍混入旧目标（例：均值9.37A/峰值29.94A时混合目标16.6A，仍有+7.2A余量），且软峰值27A只能让均值目标缓慢下降（约0.4‰/ms），raw是单采样先触发；结论 GO 仅限先采当前版本低压分段基线，NO-GO 直接烧下一版/ACTIVE。建议：安全用受控负载把超级电容放到约14V，分段记录14–16/16–18/18–22V的时间/Δraw/s/bank_paused_ms及1ms峰值、duty、reference等；若≤16V仍频发先将 `SC_LOW_VOLTAGE_PEAK_LIMIT_A` 27→25A；若主要在16–18V淡出段则优先在控制侧对上升增量限速（按 `w` 与峰值误差额外限制，18V以上原样），保留ADC 30A即停与20‰回退，改前改后均复核，高V重载800‰须回归不劣。
- 用户复测低电压修复后反馈“基本完全解决了，目测问题不大”（未再提供分段日志）；当前保持 build/lowv_pause_fix（800‰ SHADOW + 12A ripple + 暂停冻结/20‰回退 + 低压软峰值27A）。新算法仍 ONLY SHADOW 观察，未 ACTIVE；改进版算法（常驻带符号平方项+慢速功率PI+死区/不对称限幅等）尚未实装。下一步计划先用中轻载制造 duty_room 验证 SHADOW 的 correction 输出，再决定是否实现/调整算法，ACTIVE 仍需 GPT 复核。
- 栅极驱动/输入电容与800‰上限复核（2026-12-19，DSH+GPT-6.3 Astra只读，详见 docs/GATE_DRIVE_INPUT_CAP_REVIEW.md）：工作区找不到旧实测板网表 `Netlist_主控板V2_2026-11-16.tel`（.gitignore忽略*.tel，全目录搜索无文件），旧板无法定论；目前最新可读工程为 PCB_Review/OutputBoost-4L，按PCB源重建网络确认是**双路同步Boost**（2×2.2µH MTP2920-2R2MC、4×IPT012N08N5(TOKMAS)、U6/U7 UCC21540ADWKR、10V驱动轨、外串2.2Ω 0603、Cboot 1.1µF、12V0输入仅6×10µF/50V 1206+2×100nF标称60.2µF、无输入电解；C1 470µF在输出）。估算：UCC21540峰值4A拉/6A灌，回路限制实际约1.9~2.4A拉/2.35~3.1A灌，Qg240nC的MOS平均24mA/MOS、门极驱动约0.96W@100kHz，驱动峰值本身够用；外串2.2Ω 0603约0.12W/颗偏紧；Cboot压降约0.22V/周期；500ns死区下低侧实际导通D=800‰约1.5µs、825‰约1.25µs、850‰约1.0µs、875‰约0.75µs，高占空比先受最小低侧脉宽/自举刷新/死区/开关损耗限制而非拉灌电流。输入电容仅标称60µF且X5R在12V偏压会降容、无纹波电流规格：假定两相180°交错、2.2µH、100kHz、D≈0.455~0.514时输入纹波约4~6App/1.2~1.4Arms（约40µF有效时65~72mVpp）；不交错则约50~56App/14~15Arms，远不够；高占空比D=0.8即使交错约34.5App/11.2Arms；100W轻载每相平均5A已接近/进入DCM需重算。GPT建议新板当前NO-GO提高800‰；旧板需补旧网表/原理图；新板需确认是否打样、两相交错控制计划、实际开关频率、实际MOS料号，并需示波器/温升验证；当前旧板固件与新Boost板不兼容，不能直接套用800设置。
- 旧实测板补充型号（2026-12-19）：用户确认旧板驱动=EG2126、MOS=IPT012N08N5(TOKMAS)；GPT旧板复核：门极平均电流≈96mA、驱动功率≈1.15W@12V不构成单独否决；但±2A峰值对Qg240nC约120ns理想充放电，且旧网表、门极电阻、自举电容/二极管、C36/C26/四颗钽电容参数与Vgs/死区/自举/纹波/温升波形缺失，无法认定旧板800‰可安全提高；建议维持800‰、暂不烧录，先补旧网表/原理图BOM并实测后再决定。
- 旧板实际网表补齐（2026-12-19，Netlist_主控板V2_2026-12-19.tel 用户提供）：U3 EG2126、四颗功率MOS Q3–Q6=IPT012N08N5(TOKMAS)，门极电阻 R22/R21/R13/R20=2.2Ω；自举 C11/C12=100nF + R10/R11=2.2Ω + D1/D2 FR107W（U3.28/24到SW1/SW2）；Q1/Q2 为LM74502驱动的背靠背输入隔离MOS（R23=2.2Ω）；主功率母线12V2输入电容仅 C26=100µF/50V电解(140mA@120Hz，曾20A炸毁)+C27–C30=4×10µF/50V 1206+C9/C10=2×1µF+C7=100nF，标称约142µF；C36=2200µF接POW（经SS54 D4、SW1到LOGIC_POW控制支路），不在12V2主功率输入母线。计算：Qg240nC由100nF自举供电每周期压降2.4V，12V经FR107W后高侧驱动约8.4–8.8V，需核对EG2126 UVLO/Vgs；EG2126 ±2A对4颗Qg240nC平均96mA/1.15W@12V本身够但峰值/开关速度/自举是边际；输入陶瓷仅4×10µF且C26低纹波曾炸。结论维持NO-GO升825+，保持800不烧录；详见 docs/GATE_DRIVE_INPUT_CAP_REVIEW.md 第7节。
- ACTIVE 实装（2026-12-19，用户明确要求覆盖GPT修前NO-GO意见）：备份当前 SHADOW 低电压修复版到 `build/shadow800_lowvfix_backup`；仅把 `supercap_config.h` 的 `SC_ASSIST_MODE` 从 `SC_ASSIST_SHADOW` 改为 `SC_ASSIST_ACTIVE`，其余保持800‰、RIPPLE12A、30A双保护、暂停冻结/20‰回退、低压软峰值27A、ADC时序；GPT修前复核为选C（先SHADOW验证，直接ACTIVE NO-GO，改进版暂缓），本次按用户决定先实装V1.0.9原版ACTIVE（未实现改进版架构）。严格编译通过 FLASH 52736 B/RAM 3952 B；SW2 OFF 下烧录校验复位成功。烧录后板子处于刚复位 CALIBRATING（3S/5V尚未上电），待上电校准后确认 READY/zero/timing/CAN 再SW2 ON测试；ACTIVE撤掉旧放电斜率补偿，重点观察中轻载/阶跃是否振荡、掉压加剧、冲流、卸载过冲和低压充电抽搐复发，异常立即卸载并SW2 OFF回退 shadow800_lowvfix_backup。
- ACTIVE 首次带载测试（2026-12-19，后台采样380点，用户多次加/卸电机负载，SW2 ON）：加载窗口均把占空比推到800‰，`assist.correction` **全程为0**、`integral=0`（ACTIVE实际没有产生补偿），`weight≈0.18~0.24`、`load_w≈80~106W`、`target_w≈115~160W`；输入平均最高约10.07A、1ms峰值最高约15.0A，输出加载时约21.4~21.86V；raw/average限流事件均0、无暂停、无低压软限/ADC时序异常（max_isr≈620、max_control≤4845、超预算0、gap0）。但多次卸载瞬间进入**状态7（过压恢复）**（Vout最高约22.29V，至少5次）；t≈60.2s出现**fault=8反向电流故障**（状态6，Iavg≈-5.64A），随后`fault_restart_count=1/previous_fault=8`；当前读取为RUNNING/fault0，但输出约21.76V、占空比800‰、输入平均约9.2A（可能仍有负载/未完全卸载，需用户确认）。结论：V1.0.9原版ACTIVE在当前重载工况没有任何补偿作用（correction=0），且出现反向电流故障8与多次过压恢复；不符合预期，建议回退到 `build/shadow800_lowvfix_backup`（SHADOW）或待改进版算法在SHADOW验证后再实装；先卸载并SW2 OFF确认安全。
- 用户反馈 ACTIVE 后“掉压问题好了很多”；复核日志：第一段稳定加载（约t=22.5~32.5s）Vout≈21.83~21.86V、输入平均≈9.5A、峰值≈14~15A、占空比800‰、correction=0；而此前SHADOW 800‰重载最低21.04V、峰值最高19.75A。差异可能来自 ACTIVE 关闭了旧放电斜率补偿 `SC_UpdateDischarge`（相当于去掉了原先拉低占空比的项），而非新算法 correction 出力（correction仍全程0）；也可能与本次负载/电流波形不同有关，需同工况对照。当前板子 RUNNING/CV22V/fault0；仍需注意本次出现的多次状态7过压恢复和fault8反向电流（见上条），建议下一次慢卸载/受控负载复测确认改善可重复且不再触发反向故障。
- 改进版新算法实现与上机前GPT复核（2026-12-19）：GPT-6.3 Astra（high）结论：改进版实现与SW2 OFF编译烧录校验GO；现有条件直接接3S电机测试NO-GO，要求独立限流+可缓卸负载并落实状态6/7/8须OFF才允许重新使能。已按GPT实现：`SC_AssistCorrection` 快速项 `e=max(reference_v-output_v-0.02,0)`、`fast=0.10e²`不乘权重；低压门控 `g=clamp((Vout-18)/1,0,1)`；死区/无余量清c和I；慢速项仅当blocks=15且TRACKING/DRAINING且scheduled_weight>0时用 `w·max(0,2e-5·error_w+I)`，KI=4e-5、I上限0.001；`c=min(g·taper·(fast+slow),0.005,max(duty_room,0),上拍c+0.0005)`，下降立即、受限禁正积；保持ACTIVE禁用旧斜率项/不加负阻尼/不改preview路径；暂停时`SC_AssistReset`单独重置观测器但不重置控制器参考/积分；状态7/8恢复及fault重启都增加`SC_ReadEnableSwitch()==0`门控。保留12A纹波门限、暂停冻结/20‰回退、27A软峰、30A双保护、800‰和ADC时序。严格编译FLASH 53560 B/RAM 3952 B；SW2 OFF烧录校验复位成功，备份build/improved800_lowvfix_backup；烧录后READY(2)/fault0/zero_valid=1(idle_vref3306mV)/CAN正常/时序正常。待确认独立限流+可缓卸负载后SW2 ON空载确认，再做轻载短时缓卸测试，异常立即SW2 OFF回退active800_lowvfix_backup/shadow800_lowvfix_backup。
- 改进版实板测试与回退（2026-12-19）：用户反馈“掉压问题回退了”；只读发现板子因卸载过压进入状态7（OVERVOLTAGE_RECOVERY），且新加的“状态6/7/8必须SW2 OFF才允许再使能”门控使SW2 ON时一直锁在状态7、输出关闭（约19.84V），所以体感为掉压/无输出；不是稳态算法对比结果。用户要求回退到改进版之前；已SW2 OFF 烧录 `build/active800_lowvfix_backup`（V1.0.9原版ACTIVE+低电压修复+800‰），校验复位成功：READY(2)/fault0/SW2 OFF/zero_valid=1(idle_vref3306mV)/CAN正常/时序正常。改进版固件保留在 `build/improved800_lowvfix_backup`，改进版源码改动仍保留在工作区；回退版恢复原状态7自动恢复行为。
- 掉压回退原因澄清（2026-12-19 用户反馈）：之前判断改进版掉压回退，实际是电池电量快耗尽、电压不足给不出大电流；回退版在低电量电池上同样严重掉压。换满电新电池后，**改进版之前的原版 ACTIVE 已能做到几乎 0 掉压**。因此当前回退版为已验证可用基线；改进版的边际提升主要限瞬态/置信度/回退结构，重载顶800‰/输入功率不足时仍无能力突破硬件上限；后续有条件时需满电电池同负载A/B测试，确认是否值得采用。
- 下次上板先验证：校准约 3.2 s、`D5=2/D6=0/D4 bit0=1`、`zero_counts≈2054–2066`、`max_isr_cycles` 远低于 1499、`isr_over_budget_count=0`、`adc_sample_gap_events=0`（空窗统计从注入启动后才计数）、`max_control_cycles` 低于 85000；然后做 OFF/SHADOW 对照；不要在测量链未确认前启用 ACTIVE 或调新补偿。

## 最近一次实板试验

### 测试条件和结果

用户已更换 EG2126 和两颗低侧 MOS。用 3S 电池接入，ST-Link 以 Hot Plug 分次只读，用户手动控制 SW2，未接 CAN。以下时间来自电脑采样命令，单位为时分秒和毫秒，行间有长间隔。读数为固件快照，未同步采集示波器或独立电流表。

1. **待机**时两路 PWM 关闭，Vin 约 11.23 V，TOCAP 先后读到约 0.78 V、0.13 V。供电已建立，零点有效。用户随后打开功率级。
2. **运行**初次读到约 4.09 V。随后滤波 Vout 在 0.35 s 左右从 16.980 V 到 15.815 V，再到 17.287 V。参考到 22 V 后仍读到 21.348、19.774、20.914、21.803 V。同期输入读数接近 11.1 V，滤波电流很小。此段 `current_limit_events`、`current_limit_raw_events` 均为 0，部分帧 `current_limited=1`。这两个现象可以同时出现。
3. **采样空档后**，累计采样数从约 6879 万回到约 74 万，状态又为 5，`fault_restart_count=1`、`previous_fault=8`，Vout 从 6.48 V 再次上升。固件记录支持反向电流判据触发并自动重启。快照中的 −0.128 A 是滤波值，无法据此还原触发时的毫秒均值。
4. **最后三次**均已关断，`previous_fault=8` 保留。此时 `reference_v=8.468` 是上次控制残留值，不能用来判断当前发波。读状态、SD、POWEN、MOE 和占空比。
5. **中断耗时**在复位前最大 2804 个 170 MHz 周期，约 16.49 µs。01:07:29.497 至 01:07:30.823，超预算计数增加 1308 次，原始采样增加 130775 个。复位后最大又到 2745 周期。当前预算为最短采样周期的 90%，超预算只统计。要区分偶发长中断、每毫秒控制计算和 20 ms 观测更新，尚未确定丢样量或触发故障的因果关系。

### 快照摘录

表内电压单位 V，电流单位 A。I 为滤波输入支路电流，峰为对应控制周期采到的输入峰值。D 为指令千分比，限为 `current_limited`，前错为 `previous_fault`，超预算为当前启动周期累计次数。各行当前故障均为 0。

| 电脑时间 | 状态 | Vin | Vout | 参考 | I | 峰 | D | 限 | 前错 | 超预算 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 01:07:29.497 | 5 | 11.096 | 16.980 | 17.141 | 1.082 | 6.323 | 608 | 1 | 0 | 50448 |
| 01:07:29.844 | 5 | 11.118 | 15.815 | 17.213 | 0.908 | 6.887 | 596 | 1 | 0 | 50777 |
| 01:07:30.161 | 5 | 11.102 | 17.287 | 17.278 | 0.926 | 5.517 | 582 | 0 | 0 | 51097 |
| 01:07:30.493 | 5 | 11.094 | 17.330 | 17.344 | 1.121 | 4.469 | 581 | 0 | 0 | 51428 |
| 01:07:30.823 | 5 | 11.100 | 16.810 | 17.406 | 1.115 | 7.612 | 621 | 1 | 0 | 51756 |
| 01:08:11.888 | 5 | 11.118 | 21.348 | 22.000 | -0.128 | 7.129 | 632 | 1 | 0 | 92784 |
| 01:08:12.235 | 5 | 11.082 | 19.774 | 22.000 | 1.238 | 8.015 | 661 | 1 | 0 | 93128 |
| 01:08:12.567 | 5 | 11.068 | 20.914 | 22.000 | 1.339 | 8.337 | 675 | 1 | 0 | 93458 |
| 01:08:12.897 | 5 | 11.060 | 21.803 | 22.000 | 1.358 | 8.821 | 684 | 1 | 0 | 93791 |
| 01:08:58.689 | 5 | 11.175 | 6.479 | 6.483 | 0.170 | 2.014 | 367 | 0 | 8 | 4271 |
| 01:08:59.057 | 5 | 11.174 | 6.785 | 6.785 | 0.180 | 2.256 | 377 | 0 | 8 | 4631 |
| 01:08:59.392 | 5 | 11.171 | 7.060 | 7.061 | 0.237 | 2.739 | 387 | 0 | 8 | 4956 |
| 01:09:55.182 | 2 | 11.192 | 2.560 | 8.468 | 0.007 | 0.253 | 0 | 0 | 8 | 48237 |
| 01:09:55.522 | 2 | 11.192 | 2.539 | 8.468 | 0.007 | 0.253 | 0 | 0 | 8 | 48237 |
| 01:09:55.838 | 2 | 11.192 | 2.519 | 8.468 | 0.006 | 0.334 | 0 | 0 | 8 | 48238 |

**数据解释要点**

01:08:12.235 的 500 ms 统计给出 `bank_slope_v_per_s≈−5.266`、`bank_net_w≈−2419`、`measured_input_w≈10.63`。算法假设 22.22 F 直接接在采样端。该段实际接线未确认，端压包含动态压降与开关噪声，不能据此认定电容组实际放出了 2.4 kW。重放历史时按匹配的 ELF 解码，曾有早期解析把结构偏移 236/240/244 当成斜率及功率，已纠正为该版 244/248/252。不要用早期错位的功率值。

## 后续排查顺序

1. **先确定工况。** 记录最后试验输出接的是整组电容、假负载、机器人、组合还是仅板上电容，检查 TOCAP 与电容组实际端子是否同电位，记录初压、负载和电池端独立电流。若 22.22 F 确实接入，数百毫秒内跳动 1～2 V 值得优先核对。
2. **先查测量与时序。** 比较 PA0、PA3、VREF+、输入分压和独立仪表，区分待机、POWEN 接通后、PWM 发波后三段。分别测原始 ADC 中断、1 kHz 控制和观测更新耗时。优先在主机或隔离功率的环境对比 OFF/SHADOW，核对中断是否跨过下一采样边界。
3. **补齐故障前数据。** 建议加入触发前后短环形缓冲或保留区，保存原始/平均电流、零点、Vin/Vout、参考、PWM、反向确认计数和 ISR 周期。当前急停会清理部分计数，软件复位还会丢失绝大部分 RAM。ST-Link 轮询和 10 Hz CAN 无法覆盖连续 5 ms 的触发过程。这是建议，尚未实施。
4. **硬件复核。** 维修后的半桥需要验证各管相对源极的 Vgs、实际死区、启动首脉冲、关断和反向能量路径。用户现有普通接地探头只能做合适的对地测量，高侧 Vgs 需要合适的差分或隔离测量。避免把接地夹接到浮动开关节点。优先外部限流、低能量、隔离大电容完成排查。输入接通的 100 ms 窗口内软件电流保护有盲区。
5. **再评估高压掉电。** 输入仪表和 ADC 一致后，比较电压请求、电流上限、斜坡停顿、占空比封顶及暂停事件。确认是哪一项限制功率，再决定是否更改控制器或启用新补偿。保持最近讨论确定的内环和影子模式，直到有新的设计决定。
6. **独立验证比赛约束。** 用户说明裁判检测位于 3S 电池输出端，瞬时放电功率上限 360 W。这里记录用户给出的条件。当前代码按输入支路限流，未实现独立电池端 360 W 限功率。满电 12.6 V × 30 A = 378 W，还需考虑逻辑侧耗电。300 W 以上负载的持续能量平衡取决于输入电压、真实限流及效率。

## 需求和协作方式

- 目标是比赛用 3S 电池经四开关非反相 Buck-Boost 为超级电容供电，兼顾机器人带载时补能、意外掉电通知和可恢复保护。电容组由 9 颗 2.7 V、200 F 串联，标称等效 22.22 F，额定电压之和 24.3 V。目标 22 V 时按标称值约 5.38 kJ。总压不能反映每颗单体电压，单体均衡方式未记录。
- 最早要求输入小于 30 A、固定 1 V/s。后来改为输入限流优先、动态参考斜率，基础仍为 1 V/s。用户更重视比赛可恢复性，希望普通过流先限流、过压和输入掉电可自恢复。长期目标为高电压区尽量维持可用输入功率。
- 中文交流，先说实测值、结论和下一步。可调参数集中用带中文说明的宏。README 写当前功能、使用方法、迭代方向与版本日志。只讨论时保留方案，不提前改固件。用户通常自己拨开关和烧录，要求读 ST-Link 时以读取为范围。
- 常用 Windows PowerShell、VS Code、STM32CubeMX、ST-Link、PCAN-USB、逻辑分析仪、示波器、万用表和限流学生电源。板上没有专用复位按键，优先 ST-Link 或 CAN 诊断，少依赖串口。
- 本文档用于新会话和压缩后接续。历史操作只描述当时的接线和动作，当前实板状态以当次确认和读数为准。

## 工程与板级记忆

- 固件工程：Super_cap.ioc，STM32G431CBT6，170 MHz。功率级为四开关非反相 Buck-Boost；EG2126 双半桥驱动、6 颗 N-MOS（Q1–Q6）、4.7 μH 主电感、INA240A1 采集输入支路，PA0 为 ADC 电流通道，PA3 为 TOCAP 输出电压通道，PA6 为输入分压。
- 功率开关：PB1 / POW_ON_SIG 控制开关，PB0 / POWEN 控背靠背输入 MOS 驱动 U6，PB14 / SD 接 EG2126 高有效关断。TIM1/TIM8 互补 PWM，100 kHz，死区 DTG=85（按时钟约500 ns）。HIN1/LIN1 在 PA8/PC13，HIN2/LIN2 在 PA15/PA7。PWM 对角组合见 README。
- 电源网：CN1 的 12V0 是功率输入。12V0 经背靠背输入 MOS 到 12V1，再经过分流电阻到 12V2；12V2 给 EG2126 U3、主功率电容和风扇接口。控制电源 SW1 将电池送到 U5 MT2492 生成5V，U9 LP5907 从5V生成3.3V，U11 REF3033 从5V给VREF+。综合网表在 Netlist_主控板V2_2026-11-16.tel；文件受 .gitignore 的 *.tel 排除，在工作区为本地文件，提交前须确认。
- U6=LM74502 控制背靠背输入隔离 MOS。用户确认EG2126 U3 从背靠背 MOS 后的 12V2 取电。功率级关闭、风扇未插时风扇接口测过1.44V，后来接负载确认是高阻漏电/虚电，漏电根因未知。ST-Link当时实测POWEN=0、SD=1、HIN/LIN全低、PWM关闭。
- 5V轨历史故障：拨板上SW1下电烧毁MT2492 U5两次；第二次实板按剪掉SW1接地未用脚的网表运行。网表分析发现U5 VIN缺少本地去耦：C36=2200μF位于开关前，不能代替U5 VIN-GND本地陶瓷电容；C1是LM74502电荷泵电容，不是U5去耦。参考 docs/MT2492_POWER_OFF_REVIEW.md。用户之后实测5V=4.96V、VREF+=3.27V、PA0=1.64V；本轮5V轨正常。
- 电流采样标称参数：R1=0.5mΩ，INA240增益20，固件电流极性SC_CURRENT_POLARITY=-1，设定正向输入电流使PA0/ADC码降低；理论约6.04 counts/A，零点附近1码约0.165A。PA0=1.64V、VREF=3.27V时理论码约2054，而旧校准曾保存2606，显示不同参考/上电状态下的零点失配严重。
- PCB源文件、BOM、叠层渲染和DRC检查在PCB_Review/OutputBoost-4L/。Netlist_*.tel因忽略规则不提交；进行网表分析须说明实际使用本地哪个快照，避免只按元件布局图推断电气连接。
- VREF+由REF3033独立供电，标称3.3V。固件用STM32内部VREFINT出厂校准估计实际参考，必须与表笔测量交叉验证。

## 重要开发历程（README / Git 和本对话）

README完整、逐条版本日志以README末尾为权威。主要里程碑如下：

| 版本 | 日期 | 变化 |
| --- | --- | --- |
| V1.0 | 2026-12-10 | 建立3S输入、22V充电、1V/s、30A、电压/输入电流双环、100kHz四管连续PWM和ID0的CAN基线。 |
| V1.0.1 | 2026-12-12 | 23V输出过压，回差0.3V、稳定500ms后恢复；30A过流改可恢复PWM暂停；输入电压异常可恢复。 |
| V1.0.2 | 2026-12-12 | 删除21.9V停PWM硬门槛，目标22V进入连续CV调节。 |
| V1.0.3 | 2026-12-12 | 修正四管调制关系；电压请求经电流环限制，最大占空75%。 |
| V1.0.4–1.0.6 | 2026-12-18 | 输入越界/掉电恢复、故障自动重启、增量电流PI/动态峰均差余量、负载斜率补偿和测量变量。 |
| V1.0.7 | 2026-12-18 | 四管带载连续PWM，1kHz窗口能量读数；加入启动电流统计和反向电流保护。 |
| V1.0.8 | 2026-12-18 | TIM1/TIM8同步首脉冲验证；记录ISR预算。 |
| V1.0.9 | 2026-12-19 | 新增双窗储能观测、动态权重和非线性功率补偿；默认SHADOW，不接管PWM。 |
| V1.0.10 | 2026-12-19 | 修复待机零点失配：VREF稳定门控、零点滚动更新和限流码同步更新，运行后冻结；调试器检查移到POWEN之前。 |

实测与用户约束的跨版本背景：

1. 早期用学生电源做低功率、空载PWM测试；用户要求可调临界值做成宏，遇CubeMX时清楚列出用户操作。用户之后以3S电池、外部电容组/机器人负载为目标。
2. U5在SW1断电时损坏两次；后续外接5V并分析背靠背MOS。不是可以单归因为软件的问题。
3. CAN经历过“无波形”、连线/收发器排查并后来恢复；SIT1042GQTK曾出现H=4.3V/L=0.4V的异常共模测量，之后用户说调好了。CAN无人应答时ST-Link报无ACK不代表MCU TX没有活动；未接PCAN时没有ACK合理。
4. 10Ω/100W电阻接输出时TOCAP曾约0.08V，断开后空载可升压；之后针对BOOST/Buckboost占空比和带载性能反复改调制。早期示波器记录过100kHz及部分对地占空比，但对应旧固件、测量点和工况，不代表当前波形。
5. 在输入电流约20A测试中C26炸毁。C26当时描述为50V、100μF、140mA@120Hz，布局靠输入四颗钽电容/MOS。综合网表显示C26接12V2-GND，电解需核对纹波额定；实际纹波/过热机理未确认。用户问过用10μF电解或拆掉仅留钽电容，未形成经验证的最后选型结论。
6. 用户报告输出充至约21V时电压由21.5V一带回落到15V并伴随风扇停顿；过压最后配置为23V并启用自恢复。CAN帧必须按docs/CAN_PROTOCOL.md当前版本解码，旧示例和故障码不能盲目套用。
7. 用户关注18V以上100W+负载时电容组掉电，并提过300W负载及比赛电池端360W瞬时放电规则。算法讨论过P²/LQI/LQR、虚高端电压、能量估计和功率环动态权重。之后用户要求保持现有1V/s和电流内环不变，做状态/能量观测前馈+滤波动态权重，V1.0.9先SHADOW。用户提供比赛裁判检测位置在3S电池输出端；当前固件不含专门的360W电池端功率控制器。
8. 之前带电切换功率级（用户描述电容约7V）损坏EG2126及两颗低侧MOS的G-S。位置描述为驱动芯片9/10或20/21脚附近。用户之后报告更换了EG2126和两只MOS；尚无修复后的完整Vgs/死区波形验证。
9. 之前空载21V回落、过压、过流、反向电流和输入掉电故障反复调试。当前反向保护开关打开，1ms均值连续5ms小于-0.5A会fault8；软件2秒后复位，若SW2仍ON可恢复并再次试启动。用户希望保护可恢复，不等于硬件驱动故障已消除。
10. 需要区分MOS功率路径的开关浪涌和PWM电感电流；当前POWER_WAIT初始100ms输入预充期间关闭PWM，并屏蔽输入电流限制判定，属代码盲区。一次上电或自动重启即意味着功率级再次尝试，不能在fault8复现后把开关留在ON观察太久。
11. 历次开发常通过CAN、LED闪烁、调试寄存器和ST-Link热连接排查；实机操作由用户执行。ST-Link读取前应确认热连接模式，不使用会halt/reset的调试命令，除非用户明确授权。

## 参数快速参考（须以当前代码/ELF再次核实）

- SC_PROFILE_BATTERY_3S；输入范围8.5–13.5V，30A阈值；目标22V，独立过压23V；当前斜率默认低电压折减、基准1V/s、高压加速上限2V/s；四管互补PWM 100kHz、1kHz控制、75%最大命令；ID0 Classic CAN 1Mbps、8字节、100ms状态周期。
- 过流逻辑：约100ms母线预充期不发PWM且跳过电流保护；之后原始样本及毫秒均值过流引起可恢复PWM暂停，阈值30A，恢复余量/时间看宏。反向电流保护默认使能，-0.5A连续5ms进入fault8。
- V1.0.10校准：3.15–3.45V基准、相对锚点漂移≤60mV稳定2s、零点窗口约1s、块均值偏离窗口起点或当前零点≤12码、默认零点标称偏差检查±0.1V、单点极差12码默认仅记录；待机滚动更新有效电流零点和30A原始阈值，功率运行后冻结。
- 新功率补偿当前SC_ASSIST_SHADOW：计算候选但实际PWM仍为旧逻辑。SHADOW仍会运行相关计算和可诊断数据，不代表功率关闭。
- 状态：0校准、1诊断、2待机、3输入等待、4自举、5运行、6一般故障、7输出过压恢复、8输入异常恢复。fault 8反向电流，fault 10调试器功率禁止，fault 13输入掉电。
- 核心RAM观测：g_supercap_status、g_supercap_fault、g_supercap_adc_diagnostic。V1.0.10新增idle_vref_mv、zero_valid、zero_updates、zero_resets。USB-UART只在主循环低频打印；ST-Link可热连接查看。
- 用户已有学生电源、台式示波器（鳄鱼夹/尖头）、万用表、逻辑分析仪、ST-Link、CAN Hardware/PCAN-USB；是否当前连接须问。高侧Vgs不可用仅接地参考的普通探头直接测。

## 接续规则和证据纪律

1. 每轮开发先读本文件和repo AGENTS.md，再读当前代码、git status及适用的技术文档。历史快照记录接线/版本限定，不能推定用户现在仍是相同接线、拨码、负载、电池SOC或器件健康状态。
2. 先确认用户请求边界；“讨论”只分析不动代码；“查看ST-Link”优先只读，不能顺手复位、flash、切换开关或配置输出；上电前不假定功率级安全。
3. 报告结论分类：实测事实 / 由源码确定的行为 / 推测及尚需证据。给ST-Link、CAN、示波器读数标时间、固件、功率开关、输入、输出负载和测点。
4. 不要因为编译通过、零点正确、状态码0、PWM已经输出，就断言功率级安全或可带额定电流。上次报fault8属于电流测量/回路判断触发，不自动证明硬件已损坏，也不自动证明是误报。
5. 用户需要较少防御性语言；仍要短而具体地说明测到的状态、风险相关的代码盲区和可执行下一步。涉及驱动/MOS失效和大电流时，避免鼓励连续自动重试或弱化保护。
6. 有新的改动、烧录、排查数据或决定后，在本文件顶端追加带日期的最新状态/简短条目，保留旧记录；不要让会话压缩丢掉因果和测试约束。
