# 超级电容项目：CubeMX 配置清单

日期：2026-11-16。依据本项目网表、STM32G431 DS12589、RM0440、INA240 和 EG2126 V1.1 数据手册核对。

## 当前状态

用户已按修改的 `Super_cap.ioc` 重新生成 C 代码，随后应用层已接入。最新测试步骤、故障码和实现边界见 `docs/CONTROL_AND_BRINGUP.md`。
`supercap_config.h` 已被应用引用。用户暂时通过外部5V网络进行低功率假负载测试，当前 `SC_POWER_STAGE_ENABLE=1`、软件过流阈值1 A、外部电源限流1.5 A。外部5V接入前必须拆除U5或断开L1，隔离损坏芯片SW引脚；不接电容组。
下文保留 CubeMX 的基础初始化配置；应用运行后会把 ADC 触发改成 TIM6，并把 TIM1/TIM8 改为受限单脉冲方式，因此运行时寄存器不再等同于下表的周期互补 PWM 设置。没有板上实测验证。

## 参数

| 项目 | 当前调试配置 | 后续 3S 配置 |
| --- | --- | --- |
| 输入标称电压 | 12 V | 11.1 V |
| 输入软件限流 | 1 A | 30 A |
| 输出目标 | 12 V | 22 V |
| 给定斜率 | 1 V/s | 1 V/s |

在 `Core/Inc/supercap_config.h` 集中修改；默认选择台式电源配置。时钟、频率和死区宏不会自动改变 CubeMX，修改时须同步核对 `.ioc`。
限流优先于电压斜率，不能承诺输入功率不足时仍保持实际 1 V/s。理想公式为 `Pout=C*Vout*dVout/dt`；12 V、1.5 A 输入最多 18 W，输出 12 V 时维持 1 V/s，忽略损耗也要求等效电容不超过 1.5 F。需要确认电容容量、初始电压和负载。

## 引脚核对

芯片 STM32G431CBT6，LQFP48。

| 网名 | MCU 脚号 | MCU 引脚 / 功能 |
| --- | --- | --- |
| ADC_I | 8 | PA0 / ADC1_IN1 |
| ADC_V | 11 | PA3 / OPAMP1 正输入 |
| ADC_INPUT | 14 | PA6 / ADC2_IN3 |
| HIN1 | 30 | PA8 / TIM1_CH1 |
| LIN1 | 2 | PC13 / TIM1_CH1N |
| HIN2 | 39 | PA15 / TIM8_CH1 |
| LIN2 | 15 | PA7 / TIM8_CH1N |
| SD | 28 | PB14 / 输出，高电平关断 |
| POWEN | 16 | PB0 / 输出，高电平允许输入 |
| POW_ON_SIG | 17 | PB1 / 开关输入，已有外部下拉 |
| USER | 18 | PB2 / 蓝灯，低电平点亮 |
| CAN_STB | 29 | PB15 / CAN 待机控制 |

输出采样走 `PA3 -> OPAMP1 内部跟随器 -> ADC1 VOPAMP1`。已删除原来的第二路规则通道 ADC1_IN2，改为注入组内部通道。PA1 与 PA2 在网表中相连，均配置为模拟状态，不能配置为会驱动该网络的外设；内部输出模式不使用外部 PA2 输出引脚。

电流采样 R1=0.5 mΩ、INA240A1 增益 20，REF2 接 3.3 V、REF1 接地，零点约 1.65 V。IN- 在输入侧，IN+ 在变换器侧，因此正向电流使采样电压下降：`Iin=(Vzero-Vadc)/(20*0.0005)`。真实零点须在功率级关闭并稳定后校准。3.3 V、12 位 ADC 的电流分辨率约 0.0806 A/LSB，1.5 A 仅约 19 个码，需要误差裕量。
输入分压为 100k/24k，比例 5.1667；输出为 120k/20k，比例 7。输出分压等效阻抗加 R18、C25 的时间常数约 1.8 ms，过压检测不能忽略延迟。

## 1. 时钟和 GPIO

保持 SYSCLK=170 MHz，APB1/APB2 不分频，TIM1/TIM8 输入时钟均为 170 MHz；保留 SWD。
PB14 标记 SD，推挽输出，默认 High；PB0 标记 POWEN，推挽输出，默认 Low。两者均 No pull、低速。
PB1 标记 POW_ON_SIG，输入、No pull；PB2 标记 USER，输出默认 High；PB15 标记 CAN_STB，输出默认 High；PA1 保持 Analog、No pull。
生成代码须先写 SD=High、POWEN=Low，再配置输出模式；GPIO 初始化在 TIM/ADC/OPAMP 之前。复位或未供电阶段的安全状态仍取决于硬件。

## 2. OPAMP1

Follower Internally Connected，正输入 PA3，Internal Output 为 Enable，Factory trimming，Timer controlled mux 关闭。PA1、PA2 保持模拟状态。应用层之后还需要校准并启动 OPAMP。

## 3. TIM1

选择 PWM Generation CH1 CH1N，PA8/PC13。

| 配置 | 数值 |
| --- | --- |
| Clock Source / Counter Mode | Internal Clock / Up |
| Prescaler / Period / Repetition Counter | 0 / 1699 / 0 |
| Clock Division / Auto-reload preload | DIV1 / Enable |
| CH1 mode / Pulse | PWM mode 1 / 0 |
| CH1、CH1N polarity | High、High |
| CH1、CH1N idle state | Reset、Reset |
| Fast Mode | Disable |
| Dead Time / DTG | 85 |
| Off-state Run、Off-state Idle | Enable、Enable |
| Automatic Output | Disable |
| Break、Break2 | Disable，当前没有保护信号接线 |
| TRGO / Master-Slave Mode | Update Event / Enable |

这对应 100 kHz 和 500 ns 定时器死区。死区是起始验证值，须按实际栅极和开关波形调整；也须确认 PC13 边沿。保留通道比较预装载。Pulse=0 不等于互补输出都为低，SD 须保持关断，不能直接开放输出。

## 4. TIM8

把当前 Output Compare 改为 PWM Generation CH1 CH1N，PA15/PA7。时基、PWM、极性、空闲状态、预装载和死区与 TIM1 相同。
Slave Mode=Reset Mode，Trigger Source=ITR0（TIM1_TRGO，RM0440 表 267），TIM8 TRGO=Reset，Master-Slave Mode=Disable。
TIM1/TIM8 都不开更新中断。应用须在 SD 关断期间先准备从定时器，再启动主定时器，完成同步。

## 5. ADC1

- ADC1/ADC2 独立模式，ADC12 同步时钟 /4，即 42.5 MHz；12 bits、Right alignment、Continuous Disable。
- 规则组保持 Software start，删除 PA1/IN2 规则扫描；若必须保留一个规则通道，保留 PA0/IN1，应用不启动规则组。
- 注入组 Injected Number of Conversions=2，Rank 1=ADC_CHANNEL_1（PA0），Rank 2=ADC_CHANNEL_VOPAMP1（内部 OPAMP1 输出）。
- 两个 Rank 的 Sampling Time 均为 47.5 cycles。
- Injected External Trigger=TIM1 TRGO，Rising。
- Auto Injected、Injected Discontinuous、Injected Queue 都 Disable；DMA 和硬件过采样暂不启用。

两次注入转换约 2.82 μs，小于 10 μs PWM 周期。

## 6. ADC2

独立模式，同步时钟 /4，12 bits、Right alignment、Continuous Disable；规则组 Software start，应用不启动规则组。
Injected Number of Conversions=1，Rank 1=ADC_CHANNEL_3（PA6），Sampling Time=47.5 cycles。
Injected External Trigger=TIM1 TRGO，Rising；Auto Injected、Injected Discontinuous、Injected Queue 都 Disable；DMA 和硬件过采样暂不启用。
应用在 ADC1 序列结束后读取三路数据，还须检查 ADC2 确已完成，不能使用旧输入电压。

## 7. NVIC 和生成

开启 ADC1 and ADC2 global interrupt（ADC1_2_IRQn），抢占优先级 1；PVD 保持 0，SysTick 保持 15。应用只给 ADC1 开注入序列完成中断，ADC2 无中断注入启动。
USART1 PA9/PA10 建议 115200、8N1，控制中断中不得阻塞打印。CAN GPIO 初始化仍保持 STB 高，应用启动 FDCAN 后会拉低；FDCAN1 使用 Classic CAN、1 Mbps（PCLK1=170MHz，ClockDivider=1、Prescaler=10、SEG1=13、SEG2=3、SJW=3），Tx Queue 模式，正常/急停统一标准 ID=0、DLC=8，具体见 CAN_PROTOCOL.md。Toolchain 保持 CMake，Keep User Code 开启。
生成后确认 TIM8 已从 OC MSP 切换到 PWM MSP，并正确开启 TIM8 时钟。

## 首次功率调试约束

1. EG2126 的 SD 高电平关断；手册 LIN 引脚说明存在文字矛盾，按第 9/10 页真值表 HIN/LIN 均高有效，开放输出前仍须实测确认。
2. EG2126 AVDD/PVDD 来自输入母线。12 V 有利于驱动，但高侧自举 Vgs、MOS 允许值和开关时间须实测；高侧不能无条件长期 100% 导通，程序须安排自举预充和刷新。
3. 网表未构成硬件逐周期过流关断；EG2126 内置比较器也没有连接为过流到 SD 的保护链路。软件限流不能等同电感峰值保护。
4. R1 前分出部分辅助供电，采样不等于电源端全部电流；总输入限流必须预留辅助耗电、采样误差和动态裕量并实测。
5. 4.7 μH 电感在 12 V 下约为 2.55 A/μs；板上输入电容仍能提供瞬时大电流，台式电源平均限流不能独立保护半桥。
6. 首次电源限流建议从 0.3～0.5 A 开始，验证后再放宽，保持低于用户指定的 3 A。先验证 SD、死区、关断电平，再做受限功率试验。
7. 后续应用需要默认禁能、零点校准、受控自举、限流优先、积分防饱和、ADC 异常关断和锁存故障。生成 CubeMX 代码后仍需实现与验证，不能直接连接大容量电容试充。
