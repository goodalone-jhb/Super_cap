#ifndef SUPERCAP_CONFIG_H
#define SUPERCAP_CONFIG_H

#define SC_PROFILE_BENCH 0       /* 台式电源低功率测试配置。 */
#define SC_PROFILE_BATTERY_3S 1  /* 3S 锂电池正式配置。 */

#ifndef SC_PROFILE
#define SC_PROFILE SC_PROFILE_BATTERY_3S /* 当前使用的参数组：3S 电池、30 A 阈值、22 V 输出。 */
#endif

#if SC_PROFILE == SC_PROFILE_BENCH
#define SC_INPUT_NOMINAL_VOLTAGE_V 10.0f /* 台式电源标称输入电压，仅作配置记录。 */
#define SC_INPUT_CURRENT_LIMIT_A 1.0f   /* 正式软件输入限流值；电压诊断模式忽略。 */
#define SC_OUTPUT_TARGET_VOLTAGE_V 22.0f /* 输出目标电压。 */
#elif SC_PROFILE == SC_PROFILE_BATTERY_3S
#define SC_INPUT_NOMINAL_VOLTAGE_V 11.1f /* 3S 电池标称电压，仅作配置记录。 */
#define SC_INPUT_CURRENT_LIMIT_A 30.0f  /* 正式软件输入限流值。 */
#define SC_OUTPUT_TARGET_VOLTAGE_V 22.0f /* 超级电容输出目标电压。 */
#else
#error Unsupported supercapacitor configuration profile
#endif

#ifndef SC_BENCH_VOLTAGE_ONLY_TEST
#define SC_BENCH_VOLTAGE_ONLY_TEST 0 /* 1=仅电压闭环测试，0=恢复零点校准、电流环和过流保护。 */
#endif
#ifndef SC_LOAD_CAPABLE_PULSES
#define SC_LOAD_CAPABLE_PULSES (SC_BENCH_VOLTAGE_ONLY_TEST == 0) /* 1=可变脉宽、允许连续电感电流的带载模式；0=原稀疏退磁测试模式。 */
#endif
#ifndef SC_HARDWARE_PWM_ENABLE
#define SC_HARDWARE_PWM_ENABLE SC_LOAD_CAPABLE_PULSES /* 1=四管对角连续 PWM；0=回退旧软件启动的 Q3/Q5 单脉冲。 */
#endif
#define SC_POWER_PWM_FREQUENCY_HZ 100000UL /* 连续功率 PWM 频率，与 ADC 采样和 1kHz 控制环分别配置。 */
#define SC_POWER_PWM_MAX_DUTY_PERMILLE 800UL /* 用户决定先试 800‰（GPT 要求先做硬件测量的前置条件未完成）。 */
#define SC_POWER_PWM_MAX_CORRECTION_PERMILLE 150UL /* 电压 PI 相对理想前馈占空比的最大正向修正；负向可降至零占空比。 */
#define SC_POWER_PWM_MIN_WINDOW_NS 1100UL /* 小于此窗口的请求禁发，由电压积分逐步提高请求；避免死区吞掉极窄脉冲。 */
#define SC_POWER_PWM_UPDATE_GUARD_NS 1500UL /* CCR 成对写入前距周期边界的最小裕量，避免两路跨不同更新事件。 */
#define SC_PWM_SYNC_POLL_LIMIT 8UL /* 等待 TIM8 硬件触发的最大轮询次数，TIM1 停计数时仍能退出。 */
#define SC_PWM_START_GUARD_TICKS 48UL /* 首次开放两路 MOE 前，为寄存器写入额外保留的计数。 */
#define SC_POWER_PWM_PERIOD_TICKS (SC_TIMER_CLOCK_HZ / SC_POWER_PWM_FREQUENCY_HZ)
#define SC_POWER_PWM_MAX_WINDOW_NS (1000000000ULL * SC_POWER_PWM_MAX_DUTY_PERMILLE / SC_POWER_PWM_FREQUENCY_HZ / 1000UL)
#if SC_LOAD_CAPABLE_PULSES != 0
#define SC_PULSE_SLOT_DIVIDER 2UL /* 带载模式每两个 ADC 槽最多允许一次脉冲，为 ISR 转换/执行延迟留出定时器复位时间。 */
#else
#define SC_PULSE_SLOT_DIVIDER 1UL /* 旧低能量模式保持逐 ADC 槽调度。 */
#endif
#if SC_BENCH_VOLTAGE_ONLY_TEST != 0
#define SC_OUTPUT_RAMP_V_PER_S 0.5f /* 电压诊断模式的输出上升速度。 */
#define SC_PULSE_WINDOW_NS 600UL /* 输入高侧单脉冲窗口，单位 ns。 */
#define SC_TEST_PULSE_FRACTION_LIMIT 0.08f /* 电压诊断模式的最大脉冲请求。 */
#else
#define SC_OUTPUT_RAMP_V_PER_S 1.0f /* 正式模式的输出参考斜率。 */
#if SC_LOAD_CAPABLE_PULSES != 0
#define SC_PULSE_WINDOW_NS 10000UL /* 带载模式最大定时器脉冲窗口，单位 ns；实际 Vgs 脉宽还受死区、驱动延迟影响。 */
#else
#define SC_PULSE_WINDOW_NS 1100UL /* 正式模式的单脉冲窗口，单位 ns。 */
#endif
#define SC_TEST_PULSE_FRACTION_LIMIT 1.0f /* 正式模式允许的最大脉冲请求。 */
#endif
#define SC_PULSE_MIN_WINDOW_NS 1100UL /* 带载模式最小窗口；更小请求用最小窗口配合跳脉冲，避免窄脉冲被死区吞掉。 */
#define SC_PULSE_BUSY_SKIP_SAMPLES 2UL /* 带载模式允许因 ISR 相位抖动跳过的忙周期数；持续忙仍按原定时器故障处理。 */
#ifndef SC_POWER_STAGE_ENABLE
#define SC_POWER_STAGE_ENABLE 1 /* 1=允许拨码开关启用功率级，0=仅采样诊断。 */
#endif
#ifndef SC_ENABLE_SWITCH_ACTIVE_HIGH
#define SC_ENABLE_SWITCH_ACTIVE_HIGH 1 /* 1=拨码高电平为 ON，0=低电平为 ON。 */
#endif
#define SC_ALLOW_DEBUG_POWER 0 /* 1=允许调试器连接时运行功率级；建议保持 0。 */
#define SC_INPUT_MIN_VOLTAGE_V 8.5f /* 允许启动和运行的最低输入电压。 */
#define SC_INPUT_MAX_VOLTAGE_V 13.5f /* 允许启动和运行的最高输入电压。 */
#define SC_CURRENT_HEADROOM_A 0.25f /* 电流环距离硬限流值的预留量。 */
#define SC_INPUT_INRUSH_IGNORE_MS 100UL /* POWEN 打开后的输入母线预充时间；PWM 关闭，暂不按电流瞬态锁存故障。 */
#define SC_OVERCURRENT_PAUSE_MS 5UL /* 普通正向超流后暂停后续功率脉冲的最短时间，可自动恢复。 */
#define SC_CURRENT_RECOVERY_MARGIN_A 0.5f /* 平均电流低于限流阈值减此余量后才允许恢复脉冲。 */
#define SC_SUSTAINED_OVERCURRENT_MS 100UL /* 持续限流计数显示上限；达到后仍维持限流，不锁存停机。 */
#define SC_SUSTAINED_OVERCURRENT_TICKS ((SC_CONTROL_FREQUENCY_HZ * SC_SUSTAINED_OVERCURRENT_MS + 999UL) / 1000UL) /* 限流持续时间遥测的饱和值。 */
#define SC_REVERSE_CURRENT_TRIP_A 0.5f /* 功率启用后用每控制周期平均电流判定反向，不按单个 ADC 点锁存。 */
#define SC_REVERSE_CURRENT_CONFIRM_MS 5UL /* 平均反向电流连续超限确认时间，避免单点噪声误停。 */
#define SC_REVERSE_CURRENT_CONFIRM_TICKS ((SC_CONTROL_FREQUENCY_HZ * SC_REVERSE_CURRENT_CONFIRM_MS + 999UL) / 1000UL) /* 确认控制周期数，向上取整。 */
#ifndef SC_REVERSE_CURRENT_PROTECTION_ENABLE
#define SC_REVERSE_CURRENT_PROTECTION_ENABLE 1 /* 连续反向读数触发 fault 8，按故障恢复流程重试。 */
#endif
#define SC_OUTPUT_REGULATION_MARGIN_V 0.0f /* 输出闭环参考上限相对目标值的余量；0 表示按目标电压进入恒压调节。 */
#define SC_OUTPUT_OVERVOLTAGE_V 23.0f /* 输出过压检测阈值；当前分压量程接近此值，触发计数会限制在 ADC 轨边界。 */
#define SC_OVERVOLTAGE_RECOVERY_MARGIN_V 0.3f /* 过压后恢复阈值低于过压阈值的回差。 */
#define SC_OVERVOLTAGE_RECOVERY_DELAY_MS 500UL /* 输出降至恢复阈值以下后，连续等待此时间再重启。 */
#define SC_OVERVOLTAGE_RECOVERY_V (SC_OUTPUT_OVERVOLTAGE_V - SC_OVERVOLTAGE_RECOVERY_MARGIN_V) /* 过压恢复电压阈值。 */
#define SC_VOLTAGE_KP 0.25f /* 输出电压 PI 比例增益，作用于总占空比修正。 */
#define SC_VOLTAGE_KI_PER_S 2.0f /* 输出电压 PI 积分增益，单位 1/s。 */
#define SC_CURRENT_KP 0.00035f /* 增量 PI 对输入电流变化的反馈，占空比/A。 */
#define SC_CURRENT_KI_PER_S 0.20f /* 每安培误差每秒累加的占空比。 */
#define SC_CURRENT_DUTY_RISE_PER_S 1.5f /* 每毫秒最多增加 0.15 个百分点。 */
#define SC_CURRENT_DUTY_FALL_PER_S 6.0f /* 正常调节每毫秒最多回退 0.6 个百分点，硬保护直接关断。 */
#define SC_CURRENT_PEAK_RELEASE_A_PER_S 5.0f /* 峰均差预留量的释放速率，单位 A/s。 */
#define SC_CURRENT_PEAK_MARGIN_RATIO 0.10f /* 峰均差额外预留上限占基础目标的比例，单点保护独立生效。 */
#ifndef SC_CURRENT_PAUSE_DUTY_BACKOFF
#define SC_CURRENT_PAUSE_DUTY_BACKOFF 0.020f /* 每次原始峰值暂停，在1kHz控制侧把内部占空比请求回退20‰；保留30A硬保护。 */
#endif
#ifndef SC_LOW_VOLTAGE_PEAK_LIMIT_A
#define SC_LOW_VOLTAGE_PEAK_LIMIT_A 27.0f /* 低电压软峰值目标：距离30A原始保护留3A余量（台架起始值，待验证）。 */
#endif
#ifndef SC_LOW_VOLTAGE_PEAK_FADE_START_V
#define SC_LOW_VOLTAGE_PEAK_FADE_START_V 18.0f /* 输出电压达到此值时软峰值目标完全退出，恢复原有目标。 */
#endif
#ifndef SC_LOW_VOLTAGE_PEAK_FADE_BAND_V
#define SC_LOW_VOLTAGE_PEAK_FADE_BAND_V 2.0f /* 软峰值目标在(起始值-带宽)到起始值之间线性淡出；16V以下全量。 */
#endif
#define SC_LOW_VOLTAGE_RAMP_RATIO 0.6f /* 输出从零到输入电压，斜率和占空比增速从此比例恢复到 1。 */
#define SC_BOOST_RAMP_START_V 16.0f /* 开始按电流余量加速的输出电压。 */
#define SC_BOOST_RAMP_FULL_V 18.0f /* 达到最高参考斜率的输出电压。 */
#define SC_BOOST_RAMP_MAX_V_PER_S 2.0f /* 输入电流有余量时的参考斜率上限。 */
#define SC_BOOST_RAMP_TAPER_V 0.5f /* 接近恒压目标时逐步撤销加速的电压区间。 */
#define SC_RAMP_CURRENT_BAND_A 0.5f /* 剩余电流低于此值时逐步减缓参考推进。 */
#define SC_DISCHARGE_WINDOW_MS 10UL /* 滤波输出电压的差分窗口，单位 ms。 */
#define SC_DISCHARGE_DEADBAND_V_PER_S 0.5f /* 忽略此速度以内的压降。 */
#define SC_DISCHARGE_LEAD_MS 12.0f /* 按下降速度预估未来压降，设为 0 关闭补偿。 */
#define SC_START_CAPTURE_MS 100UL /* 记录进入运行后此时间内的最小毫秒平均电流。 */
#define SC_BANK_CELL_F 200.0f /* 单体标称电容量，单位 F。 */
#define SC_BANK_SERIES_COUNT 9UL /* 单串电容组串联节数。 */
#define SC_BANK_ENERGY_WINDOW_MS 500UL /* 电容储能变化的平均功率统计窗口。 */
#define SC_ASSIST_OFF 0
#define SC_ASSIST_SHADOW 1
#define SC_ASSIST_ACTIVE 2
#ifndef SC_ASSIST_MODE
#define SC_ASSIST_MODE SC_ASSIST_ACTIVE /* 用户明确要求先实装原版新算法；GPT 修前建议先做 SHADOW 验证，本次按用户决定切 ACTIVE。 */
#endif
#define SC_ASSIST_ENABLED ((SC_ASSIST_MODE != SC_ASSIST_OFF) && (SC_PROFILE == SC_PROFILE_BATTERY_3S) && !SC_BENCH_VOLTAGE_ONLY_TEST)
#define SC_ASSIST_APPLIED (SC_ASSIST_ENABLED && SC_ASSIST_MODE == SC_ASSIST_ACTIVE)
#define SC_ASSIST_PERIOD_MS 20UL /* 能量观测器更新间隔，控制环仍为 1 kHz。 */
#define SC_ASSIST_FAST_MS 100UL /* 短窗估算净功率。 */
#define SC_ASSIST_SLOW_MS 300UL /* 长窗确认持续亏电。 */
#define SC_ASSIST_EFFICIENCY 0.90f /* 输入功率折算到母线的初始效率假设。 */
#define SC_ASSIST_LOAD_ALPHA 0.20f /* 负载估计低通系数。 */
#define SC_ASSIST_OBSERVER_ALPHA 0.06f /* 能量预测向端电压对应能量的校正比例。 */
#define SC_ASSIST_STEP_V 0.15f /* 单窗口端电压突变超过此值时停止补偿并重新积累历史。 */
#define SC_ASSIST_POWER_TOL_W 35.0f /* 净充电功率高于可用功率的容差。 */
#define SC_ASSIST_RIPPLE_A 12.0f /* 实测电感峰均差约5.7～9.9A；先按12A验证SHADOW观测器，GPT复核。 */
#define SC_ASSIST_MIN_V 12.0f /* 低压段不追加补偿。 */
#define SC_ASSIST_CV_BAND_V 1.0f /* 接近恒压目标时逐渐退出补偿。 */
#define SC_ASSIST_RECOVERY_S 10.0f /* 按能量缺口估算补能功率的时间尺度。 */
#define SC_ASSIST_DEFICIT_W 100.0f /* 持续亏电达到此功率时使用最大亏电权重。 */
#ifndef SC_ASSIST_BASE_WEIGHT
#define SC_ASSIST_BASE_WEIGHT 0.30f /* 基础功率补偿权重。 */
#endif
#ifndef SC_ASSIST_ENERGY_WEIGHT
#define SC_ASSIST_ENERGY_WEIGHT 0.30f /* 归一化能量缺口的权重系数。 */
#endif
#ifndef SC_ASSIST_DROP_WEIGHT
#define SC_ASSIST_DROP_WEIGHT 0.30f /* 持续亏电附加权重。 */
#endif
#define SC_ASSIST_MAX_WEIGHT 0.90f /* 最大功率补偿权重。 */
#define SC_ASSIST_RISE_PER_S 3.0f /* 功率权重每秒最大上调量。 */
#define SC_ASSIST_FALL_PER_S 15.0f /* 功率权重每秒正常回退量，保护和卸载可直接清零。 */
#define SC_ASSIST_KP2 0.10f /* 仅正电压缺口参与平方补偿，占空比/V²。 */
#define SC_ASSIST_POWER_KP 0.00002f /* 输入功率误差比例增益，占空比/W。 */
#define SC_ASSIST_POWER_KI 0.00004f /* 有限积分增益，占空比/(W·s)。 */
#define SC_ASSIST_INT_MAX 0.001f /* 功率积分最多提供 0.1 个占空比百分点。 */
#define SC_ASSIST_MAX_DUTY 0.005f /* 两项合计最多修正 0.5 个占空比百分点。 */
#if SC_ASSIST_MODE < 0 || SC_ASSIST_MODE > 2 || SC_ASSIST_PERIOD_MS < 1 || SC_ASSIST_FAST_MS < SC_ASSIST_PERIOD_MS || SC_ASSIST_SLOW_MS <= SC_ASSIST_FAST_MS || SC_ASSIST_SLOW_MS / SC_ASSIST_PERIOD_MS > 64 || SC_ASSIST_FAST_MS % SC_ASSIST_PERIOD_MS || SC_ASSIST_SLOW_MS % SC_ASSIST_PERIOD_MS
#error Invalid assist mode or observation windows
#endif
#if SC_BANK_SERIES_COUNT == 0 || SC_BANK_ENERGY_WINDOW_MS == 0
#error Invalid capacitor bank configuration
#endif
#define SC_DISCHARGE_MAX_DUTY 0.005f /* 额外电压环请求最多增加 0.5 个百分点。 */
#define SC_DISCHARGE_TICKS ((SC_DISCHARGE_WINDOW_MS * SC_CONTROL_FREQUENCY_HZ + 999UL) / 1000UL)
#define SC_RAMP_TRACKING_WINDOW_V 0.1f /* 输出跟踪参考值的允许窗口。 */
#define SC_MEASUREMENT_FILTER_ALPHA 0.2f /* 测量一阶滤波系数，范围 0 到 1。 */
#define SC_STARTUP_SETTLE_MS 100UL /* ADC 启动自检前的模拟电路稳定等待时间。 */
#define SC_ZERO_SETTLE_MS 2000UL /* VREF+ 连续稳定后才开始取平均，失稳重新计时。 */
#define SC_ZERO_VREF_MIN_MV 3150UL /* 允许归零的 VREF+ 下限，单位 mV。 */
#define SC_ZERO_VREF_MAX_MV 3450UL /* 允许归零的 VREF+ 上限，单位 mV。 */
#define SC_ZERO_VREF_DRIFT_MV 60UL /* 相对稳定窗口起点的允许偏移，超出后重新校准。 */
#define SC_ZERO_STEP_COUNTS 12UL /* 1 ms 电流均值相对采集窗口起点或有效零点的最大码差。 */
#define SC_ZERO_CALIBRATION_DURATION_MS 1000UL /* 功率级关闭时的零点采样窗口；完成前不允许输出。 */
#define SC_ZERO_CALIBRATION_SAMPLES ((SC_ADC_SAMPLE_FREQUENCY_HZ * SC_ZERO_CALIBRATION_DURATION_MS + 999UL) / 1000UL) /* 按采样频率推导样本数，默认约 1 秒。 */
#ifndef SC_ZERO_VALIDATE_NOMINAL
#define SC_ZERO_VALIDATE_NOMINAL 1 /* 1=按当前基准核对零电流电压，异常时保持关断并重新采样。 */
#endif
#ifndef SC_ZERO_VALIDATE_SPREAD
#define SC_ZERO_VALIDATE_SPREAD 0 /* 0=极差超限只记录、不阻止归零；1=极差超限锁存故障 4。 */
#endif
#define SC_ZERO_TOLERANCE_V 0.10f /* 仅 SC_ZERO_VALIDATE_NOMINAL=1 时用于标称零点偏差检查。 */
#define SC_ZERO_MAX_SPREAD_COUNTS 12UL /* 零点 ADC 极差诊断阈值；是否阻止启动由 SC_ZERO_VALIDATE_SPREAD 决定。 */
#define SC_SWITCH_DEBOUNCE_MS 50UL /* 拨码开关消抖时间。 */
#define SC_POWER_SETTLE_MS 20UL /* 输入功率路径打开后的稳定等待时间。 */
#define SC_BOOTSTRAP_MS 1UL /* 栅极驱动自举预充时间。 */
#define SC_SAMPLE_TIMEOUT_MS 3UL /* ADC 采样超时保护阈值。 */
#define SC_TELEMETRY_INTERVAL_MS 250UL /* 串口状态输出周期。 */
#define SC_ADC_RAIL_MARGIN_COUNTS 5UL /* ADC 接近满量程或零点时的异常余量。 */
#define SC_INPUT_DROP_THRESHOLD_V 1.0f /* 相邻控制周期输入电压突降超过此值即触发掉电事件。 */
#define SC_INPUT_RECOVERY_DELAY_MS 500UL /* 输入恢复到允许范围并连续稳定此时间后自动重启。 */
#define SC_INPUT_RECOVERY_MARGIN_V 0.2f /* 输入异常恢复需进入 8.7～13.3 V，避免在工作边界反复重启。 */
#define SC_FAULT_RESTART_DELAY_MS 2000UL /* ADC、采样超时、校准、定时等故障关断后等待，再复位重做初始化与校准。 */
#define SC_SUPPLY_RECOVERY_DELAY_MS 500UL /* PVD 恢复正常后连续等待此时间，再允许故障复位重试。 */

#define SC_CAN_ENABLE 1 /* 1=启动 CAN，周期上报状态并发送急停事件。 */
#define SC_CAN_REPORT_IDENTIFIER 0x000UL /* 正常/急停统一标准帧 ID；总线中不要由其他发送节点复用。 */
#define SC_CAN_STOP_IDENTIFIER SC_CAN_REPORT_IDENTIFIER /* 急停沿用同一 ID，通过数据标志区分。 */
#define SC_CAN_STATUS_IDENTIFIER SC_CAN_REPORT_IDENTIFIER /* 周期状态沿用同一 ID，默认 10 Hz。 */
#define SC_CAN_REPORT_DATA_LENGTH 8UL /* 电压、电流、标志、状态、故障码及序号，共 8 字节。 */
#define SC_CAN_STATUS_INTERVAL_MS 100UL /* 周期状态上报间隔，默认 10 Hz；不是 ADC 采样周期。 */
#define SC_CAN_VOLTAGE_SCALE 100.0f /* 输出电压编码为无符号 16 位，单位 0.01 V。 */
#define SC_CAN_CURRENT_SCALE 100.0f /* 输入采样电流编码为有符号 16 位，单位 0.01 A。 */
#define SC_CAN_FLAG_MEASUREMENT_VALID 0x01U /* 位 0：零点校准完成且电压/电流测量有效。 */
#define SC_CAN_FLAG_RUNNING 0x02U /* 位 1：功率级状态为 RUNNING。 */
#define SC_CAN_FLAG_EMERGENCY_STOP 0x04U /* 位 2：急停/故障已锁存，接收端必须优先处理。 */
#define SC_CAN_FLAG_CURRENT_LIMITED 0x08U /* 位 3：控制器正在限制输入电流。 */
#define SC_CAN_FLAG_FAULT 0x10U /* 位 4：故障码非零。 */
#define SC_CAN_KERNEL_CLOCK_HZ 170000000UL /* FDCAN PCLK1 输入时钟，外设 ClockDivider 固定为 1。 */
#define SC_CAN_BITRATE_HZ 1000000UL /* Classic CAN 标称速率，接收端也须设为 1 Mbps。 */
#define SC_CAN_NOMINAL_PRESCALER 10UL /* 时间量子分频；170MHz/10/(1+13+3)=1Mbps。 */
#define SC_CAN_NOMINAL_SEG1 13UL /* 同步段后的第一时间段，采样点约 82.35%。 */
#define SC_CAN_NOMINAL_SEG2 3UL /* 采样点后的第二时间段。 */
#define SC_CAN_NOMINAL_SJW 3UL /* 重同步跳转宽度，不得大于 SEG2。 */
#define SC_CAN_STOP_TIMEOUT_MS 100UL /* 掉电报文入队/确认的总等待上限，不阻塞主循环。 */

#define SC_CONTROLLER_OUTPUT_MIN_V 0.0f /* 控制器参考电压下限。 */
#define SC_CONTROLLER_FRACTION_MIN 0.0f /* 脉冲请求下限。 */
#define SC_CONTROLLER_FRACTION_MAX 1.0f /* 正式模式脉冲请求上限。 */
#define SC_VOLTAGE_INTEGRAL_INITIAL 0.0f /* 电压积分器初值。 */
#define SC_PULSE_REQUEST_SCALE 65536.0f /* 浮点脉冲请求转换为 16 位累加器的比例。 */
#define SC_PULSE_ACCUMULATOR_THRESHOLD 65536UL /* 脉冲累加器溢出阈值。 */

#define SC_INDUCTANCE_H 0.0000047f /* 功率电感标称值。 */
#define SC_INDUCTANCE_MIN_RATIO 0.7f /* 计算峰值时使用的最小电感比例。 */
#if SC_LOAD_CAPABLE_PULSES != 0
#define SC_ESTIMATED_PEAK_LIMIT_A 45.0f /* 最大窗口对应的理论电流增量预算，不是实测峰值限流；连续电流须叠加起始电流。输入限流仍为 30A。 */
#else
#define SC_ESTIMATED_PEAK_LIMIT_A 6.0f /* 原零电流起步测试脉冲的理论电流增量预算。 */
#endif
#define SC_PULSE_LEAD_NS 1500UL /* 输出低侧提前建立时间，单位 ns。 */
#define SC_OUTPUT_LOW_LEAD_NS 200UL /* 输出低侧相对输入脉冲的提前量，单位 ns。 */
#define SC_DRIVER_UNCERTAINTY_NS 300UL /* 驱动器传播延迟不确定量，单位 ns。 */
#define SC_DEMAG_MIN_V 0.25f /* 退磁时间估算使用的最小电感电压。 */
#define SC_DEMAG_TIME_MARGIN 2.0f /* 退磁时间安全倍数。 */
#define SC_PULSE_QUIET_US 20UL /* 脉冲之间的额外静默时间。 */
#ifndef SC_ISR_OVERRUN_FAULT_ENABLE
#define SC_ISR_OVERRUN_FAULT_ENABLE 0 /* 0=中断耗时超预算仅统计，不停机；1=超预算锁存故障 9。 */
#endif
#define SC_ISR_BUDGET_PERCENT 90UL /* 中断耗时统计门槛；100kHz 时为 9us，默认超过此值不触发停机。 */

#define SC_TIMER_CLOCK_HZ 170000000UL /* 定时器时钟频率。 */
#define SC_POWER_PWM_UPDATE_GUARD_TICKS ((SC_POWER_PWM_UPDATE_GUARD_NS * (SC_TIMER_CLOCK_HZ / 1000000UL) + 999UL) / 1000UL)
#define SC_PWM_FREQUENCY_HZ 100000UL /* PWM 定时器基础频率。 */
#define SC_PWM_PRESCALER 0UL /* PWM 定时器预分频值。 */
#define SC_PWM_PERIOD_TICKS (SC_TIMER_CLOCK_HZ / SC_PWM_FREQUENCY_HZ - 1UL) /* PWM 周期。 */
#define SC_PWM_DEADTIME_DTG 85UL /* 高低侧死区寄存器值。 */
#define SC_ADC_SAMPLE_FREQUENCY_HZ SC_PWM_FREQUENCY_HZ /* ADC 注入采样频率。 */
#define SC_CONTROL_FREQUENCY_HZ 1000UL /* 电压/电流控制环频率。 */
#define SC_ADC_INJECTED_RANKS_ADC1 4UL /* 4 个注入 rank = PA0 成对 + VOPAMP1 成对，规避通道切换干扰。 */
#define SC_ADC_INJECTED_RANKS_ADC2 2UL /* 2 个注入 rank = PA6 成对，读 JDR1、丢弃 JDR2。 */
#define SC_ADC_START_DISCARD_WINDOWS 5UL /* 注入组启动或重启后丢弃的控制窗口数，覆盖软件 STOP 后的首转换异常。 */
#define SC_ZERO_VREF_SAMPLE_MS 20UL /* 待机校准时 VREFINT 采样间隔；期间注入组停止，避免规则/注入混用。 */
#define SC_CONTROL_TIMER_PRESCALER 169UL /* TIM7: 170 MHz / (169+1) = 1 MHz。 */
#define SC_CONTROL_TIMER_PERIOD 999UL /* TIM7: 1 MHz / (999+1) = 1 kHz 控制节拍。 */
#define SC_CONTROL_TIMER_PRIORITY 2UL /* 低于 ADC1_2(1)，高于 SysTick(15)。 */
#define SC_CONTROL_BUDGET_PERCENT 50UL /* 控制中断耗时诊断门槛，占 1 ms 周期的百分比；仅统计。 */
#define SC_ADC_PHASE_SWEEP_ENABLE SC_HARDWARE_PWM_ENABLE /* 交替使用长短采样周期，降低固定相位采样偏差。 */
#define SC_ADC_HALF_SAMPLES (SC_ADC_SAMPLE_FREQUENCY_HZ / SC_CONTROL_FREQUENCY_HZ / 2UL)
#define SC_ADC_PERIOD_TICKS (SC_TIMER_CLOCK_HZ / SC_ADC_SAMPLE_FREQUENCY_HZ)
#if SC_ADC_PHASE_SWEEP_ENABLE
#if SC_ADC_HALF_SAMPLES < 50 || SC_ADC_HALF_SAMPLES * 2UL * SC_CONTROL_FREQUENCY_HZ != SC_ADC_SAMPLE_FREQUENCY_HZ || SC_POWER_PWM_PERIOD_TICKS % SC_ADC_HALF_SAMPLES != 0 || SC_POWER_PWM_FREQUENCY_HZ != SC_ADC_SAMPLE_FREQUENCY_HZ
#error Invalid ADC phase sweep timing
#endif
#define SC_ADC_PHASE_STEP_TICKS (SC_POWER_PWM_PERIOD_TICKS / SC_ADC_HALF_SAMPLES)
#else
#define SC_ADC_PHASE_STEP_TICKS 0UL
#endif

#define SC_ADC_REFERENCE_V 3.3f /* ADC 使用的 VREF+ 标称电压。 */
#define SC_ADC_FULL_SCALE 4095UL /* 12 位 ADC 满量程码。 */
#define SC_ADC_DIAGNOSTIC_SAMPLES 32UL /* ADC 启动诊断的有效平均样本数。 */
#define SC_ADC_DIAGNOSTIC_TIMEOUT_MS 5UL /* ADC 单次诊断转换超时时间。 */
#define SC_CURRENT_SHUNT_OHM 0.0005f /* 电流采样电阻阻值。 */
#define SC_CURRENT_AMPLIFIER_GAIN 20.0f /* INA240 增益。 */
#ifndef SC_CURRENT_POLARITY
#define SC_CURRENT_POLARITY (-1.0f) /* -1=正向电流使 ADC 电压下降，+1=上升；同时影响换算与保护方向。 */
#endif
#define SC_CURRENT_ZERO_NOMINAL_V 1.65f /* INA240 零电流输出的标称电压。 */
#define SC_INPUT_DIVIDER_TOP_OHM 100000.0f /* 输入电压采样分压上臂。 */
#define SC_INPUT_DIVIDER_BOTTOM_OHM 24000.0f /* 输入电压采样分压下臂。 */
#define SC_OUTPUT_DIVIDER_TOP_OHM 120000.0f /* 输出电压采样分压上臂。 */
#define SC_OUTPUT_DIVIDER_BOTTOM_OHM 20000.0f /* 输出电压采样分压下臂。 */

#define SC_FAULT_LED_CYCLE_MS 4000UL /* 故障码 LED 重复周期。 */
#define SC_FAULT_LED_SLOT_MS 240UL /* 故障码每一闪的时间槽。 */
#define SC_FAULT_LED_ON_MS 120UL /* 每个故障码脉冲的点亮时间。 */
#define SC_STATUS_LED_BLINK_MS 500UL /* 正常待机时 LED 闪烁半周期。 */
#define SC_TELEMETRY_BUFFER_SIZE 192UL /* 串口状态字符串缓冲区大小。 */
#define SC_TELEMETRY_UART_TIMEOUT_MS 30UL /* 单次串口发送超时。 */
#define SC_DISPLAY_MILLI_SCALE 1000.0f /* 浮点状态转毫单位时的比例。 */
#define SC_DISPLAY_ZERO_SCALE 10.0f /* 零点状态转十分之一计数显示时的比例。 */

#if (SC_TIMER_CLOCK_HZ % SC_PWM_FREQUENCY_HZ) != 0
#error PWM frequency must divide the timer clock exactly
#endif

#if (SC_ADC_SAMPLE_FREQUENCY_HZ % SC_CONTROL_FREQUENCY_HZ) != 0
#error Control frequency must divide the ADC sample frequency exactly
#endif

#if SC_ISR_BUDGET_PERCENT < 1 || SC_ISR_BUDGET_PERCENT > 95
#error ADC ISR budget must be between one and 95 percent to retain timing margin
#endif

#if SC_ISR_OVERRUN_FAULT_ENABLE != 0 && SC_ISR_OVERRUN_FAULT_ENABLE != 1
#error ISR overrun fault enable must be zero or one
#endif

#if SC_POWER_STAGE_ENABLE != 0 && SC_POWER_STAGE_ENABLE != 1
#error SC_POWER_STAGE_ENABLE must be zero or one
#endif

#if SC_BENCH_VOLTAGE_ONLY_TEST != 0 && SC_BENCH_VOLTAGE_ONLY_TEST != 1
#error SC_BENCH_VOLTAGE_ONLY_TEST must be zero or one
#endif

#if SC_LOAD_CAPABLE_PULSES != 0 && SC_LOAD_CAPABLE_PULSES != 1
#error SC_LOAD_CAPABLE_PULSES must be zero or one
#endif

#if SC_HARDWARE_PWM_ENABLE != 0 && SC_HARDWARE_PWM_ENABLE != 1
#error SC_HARDWARE_PWM_ENABLE must be zero or one
#endif

#if SC_HARDWARE_PWM_ENABLE != 0 && (SC_LOAD_CAPABLE_PULSES == 0 || SC_BENCH_VOLTAGE_ONLY_TEST != 0)
#error Hardware PWM requires loaded operation with current control
#endif

#if SC_POWER_PWM_FREQUENCY_HZ < 1 || SC_TIMER_CLOCK_HZ % SC_POWER_PWM_FREQUENCY_HZ != 0
#error Hardware PWM frequency must divide the timer clock
#endif

#if SC_POWER_PWM_MAX_DUTY_PERMILLE < 1 || SC_POWER_PWM_MAX_DUTY_PERMILLE > 800
#error Hardware PWM duty limit must be between one and 800 permille
#endif

#if SC_POWER_PWM_MAX_CORRECTION_PERMILLE < 1 || SC_POWER_PWM_MAX_CORRECTION_PERMILLE > SC_POWER_PWM_MAX_DUTY_PERMILLE
#error Hardware PWM correction must be positive and no greater than maximum duty
#endif

#if SC_POWER_PWM_MIN_WINDOW_NS >= SC_POWER_PWM_MAX_WINDOW_NS || SC_POWER_PWM_MIN_WINDOW_NS <= SC_PWM_DEADTIME_DTG * 1000000000ULL / SC_TIMER_CLOCK_HZ
#error Hardware PWM minimum must exceed timer deadtime and remain below maximum
#endif

#if SC_PWM_SYNC_POLL_LIMIT < 1 || SC_PWM_SYNC_POLL_LIMIT > 32 || SC_PWM_START_GUARD_TICKS < 48 || (SC_PWM_START_GUARD_TICKS + SC_PWM_DEADTIME_DTG) >= SC_POWER_PWM_MIN_WINDOW_NS * SC_TIMER_CLOCK_HZ / 1000000000ULL
#error Invalid PWM startup timing
#endif

#if SC_POWER_PWM_UPDATE_GUARD_NS < 500 || SC_POWER_PWM_UPDATE_GUARD_NS * 2ULL * SC_POWER_PWM_FREQUENCY_HZ >= 1000000000ULL
#error Hardware PWM update guard must leave a usable update interval
#endif

#if SC_LOAD_CAPABLE_PULSES != 0 && (SC_PULSE_MIN_WINDOW_NS < 1 || SC_PULSE_MIN_WINDOW_NS > SC_PULSE_WINDOW_NS)
#error Loaded pulse minimum must be positive and must not exceed the maximum window
#endif

#if SC_PULSE_SLOT_DIVIDER < 1 || SC_PULSE_SLOT_DIVIDER > 10
#error Pulse slot divider must be between one and ten
#endif

#if SC_PULSE_BUSY_SKIP_SAMPLES < 1 || SC_PULSE_BUSY_SKIP_SAMPLES > 10
#error Busy pulse skip allowance must be between one and ten sample periods
#endif

#if (SC_PULSE_WINDOW_NS + SC_PULSE_LEAD_NS) * SC_ADC_SAMPLE_FREQUENCY_HZ >= SC_PULSE_SLOT_DIVIDER * 1000000000ULL
#error Maximum pulse timer duration must fit within the divided ADC scheduling interval
#endif

#if SC_PULSE_WINDOW_NS * SC_TIMER_CLOCK_HZ / 1000000000ULL > (0xFFFFFFFFUL / 65536UL)
#error Pulse request multiplication would overflow
#endif

#if SC_CAN_ENABLE != 0 && SC_CAN_ENABLE != 1
#error SC_CAN_ENABLE must be zero or one
#endif

#if SC_ENABLE_SWITCH_ACTIVE_HIGH != 0 && SC_ENABLE_SWITCH_ACTIVE_HIGH != 1
#error SC_ENABLE_SWITCH_ACTIVE_HIGH must be zero or one
#endif

#if SC_PULSE_LEAD_NS <= SC_OUTPUT_LOW_LEAD_NS
#error Pulse lead must exceed the output low-side lead
#endif

#if SC_ZERO_CALIBRATION_SAMPLES < 2
#error At least two zero-calibration samples are required
#endif

#if SC_ZERO_VREF_MIN_MV < 1 || SC_ZERO_VREF_MAX_MV <= SC_ZERO_VREF_MIN_MV || SC_ZERO_VREF_DRIFT_MV < 1 || SC_ZERO_STEP_COUNTS < 1
#error Invalid zero calibration reference or drift limits
#endif

#if SC_CONTROL_FREQUENCY_HZ != 1000UL || SC_ZERO_CALIBRATION_SAMPLES % (SC_ADC_SAMPLE_FREQUENCY_HZ / SC_CONTROL_FREQUENCY_HZ) != 0
#error Zero calibration requires whole 1 ms blocks
#endif

#if SC_ADC_INJECTED_RANKS_ADC1 != 4UL || SC_ADC_INJECTED_RANKS_ADC2 != 2UL
#error This refactor expects 4 injected ranks on ADC1 and 2 on ADC2 (paired-channel errata workaround)
#endif

#if SC_ZERO_VREF_SAMPLE_MS < 1UL || SC_ZERO_VREF_SAMPLE_MS > SC_ZERO_SETTLE_MS
#error Invalid VREF sample interval
#endif

#if SC_CONTROL_TIMER_PRESCALER > 65535UL || SC_CONTROL_TIMER_PERIOD > 65535UL || SC_CONTROL_TIMER_PERIOD < 1UL
#error Invalid control timer divider
#endif

#if SC_CONTROL_BUDGET_PERCENT < 1UL || SC_CONTROL_BUDGET_PERCENT > 95UL
#error Invalid control ISR budget percent
#endif

#if (SC_ADC_INJECTED_RANKS_ADC1 * 60UL) >= (SC_TIMER_CLOCK_HZ / SC_ADC_SAMPLE_FREQUENCY_HZ / 4UL)
#error ADC1 paired-channel injected sequence does not fit in one 100 kHz slot
#endif

#if (SC_ADC_INJECTED_RANKS_ADC2 * 60UL) >= (SC_TIMER_CLOCK_HZ / SC_ADC_SAMPLE_FREQUENCY_HZ / 4UL)
#error ADC2 paired-channel injected sequence does not fit in one 100 kHz slot
#endif

#if SC_ZERO_VALIDATE_NOMINAL != 0 && SC_ZERO_VALIDATE_NOMINAL != 1
#error SC_ZERO_VALIDATE_NOMINAL must be zero or one
#endif

#if SC_ZERO_VALIDATE_SPREAD != 0 && SC_ZERO_VALIDATE_SPREAD != 1
#error SC_ZERO_VALIDATE_SPREAD must be zero or one
#endif

#if SC_ZERO_SETTLE_MS < 1 || SC_ZERO_SETTLE_MS > 60000
#error Zero-calibration settling time must be between one and 60000 milliseconds
#endif

#if SC_REVERSE_CURRENT_CONFIRM_MS < 1 || SC_REVERSE_CURRENT_CONFIRM_MS > 1000
#error Reverse current confirmation time must be between one and 1000 milliseconds
#endif

#if SC_REVERSE_CURRENT_PROTECTION_ENABLE != 0 && SC_REVERSE_CURRENT_PROTECTION_ENABLE != 1
#error SC_REVERSE_CURRENT_PROTECTION_ENABLE must be zero or one
#endif

#if SC_INPUT_INRUSH_IGNORE_MS < 1 || SC_INPUT_INRUSH_IGNORE_MS > 1000
#error Input precharge interval must be between one and 1000 milliseconds
#endif

#if SC_OVERCURRENT_PAUSE_MS < 1 || SC_OVERCURRENT_PAUSE_MS > 1000
#error Overcurrent pulse pause must be between one and 1000 milliseconds
#endif

#if SC_SUSTAINED_OVERCURRENT_MS < 1 || SC_SUSTAINED_OVERCURRENT_MS > 1000
#error Sustained overcurrent timeout must be between one and 1000 milliseconds
#endif

#if SC_ZERO_CALIBRATION_DURATION_MS < 1 || SC_ZERO_CALIBRATION_DURATION_MS > 10000
#error Zero-calibration window must be between one and 10000 milliseconds
#endif

#if SC_ZERO_CALIBRATION_SAMPLES > (0xFFFFFFFFULL / (SC_ADC_FULL_SCALE + 1ULL))
#error Zero-calibration accumulator would overflow
#endif

#if SC_ADC_DIAGNOSTIC_SAMPLES < 1 || SC_ADC_DIAGNOSTIC_SAMPLES > 1024
#error ADC diagnostic sample count must be between one and 1024
#endif

#if SC_CAN_STOP_IDENTIFIER > 0x7FFUL || SC_CAN_STATUS_IDENTIFIER > 0x7FFUL
#error CAN standard identifier must fit in 11 bits
#endif

#if SC_CAN_STOP_IDENTIFIER != SC_CAN_STATUS_IDENTIFIER
#error CAN emergency and status reports must use the same identifier
#endif

#if SC_CAN_REPORT_DATA_LENGTH != 8UL
#error CAN report payload must contain eight bytes
#endif

#if SC_CAN_STATUS_INTERVAL_MS < 1
#error CAN status interval must be positive
#endif

#if SC_CAN_NOMINAL_PRESCALER < 1 || SC_CAN_NOMINAL_PRESCALER > 512 || SC_CAN_NOMINAL_SEG1 < 2 || SC_CAN_NOMINAL_SEG1 > 256 || SC_CAN_NOMINAL_SEG2 < 2 || SC_CAN_NOMINAL_SEG2 > 128
#error CAN nominal timing parameters are outside hardware limits
#endif

#if SC_CAN_NOMINAL_SJW < 1 || SC_CAN_NOMINAL_SJW > SC_CAN_NOMINAL_SEG2
#error CAN SJW must be between one and SEG2
#endif

#if SC_CAN_KERNEL_CLOCK_HZ != (SC_CAN_BITRATE_HZ * SC_CAN_NOMINAL_PRESCALER * (1UL + SC_CAN_NOMINAL_SEG1 + SC_CAN_NOMINAL_SEG2))
#error CAN nominal timing does not match the configured bitrate
#endif

#if SC_CAN_STOP_TIMEOUT_MS < 1
#error CAN stop timeout must be positive
#endif

#endif
