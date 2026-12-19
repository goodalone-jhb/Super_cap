#ifndef SUPERCAP_APP_H
#define SUPERCAP_APP_H

#include <stdint.h>

typedef enum
{
    SC_STATE_CALIBRATING,
    SC_STATE_DIAGNOSTIC,
    SC_STATE_READY,
    SC_STATE_POWER_WAIT,
    SC_STATE_BOOTSTRAP,
    SC_STATE_RUNNING,
    SC_STATE_FAULT,
    SC_STATE_OVERVOLTAGE_RECOVERY,
    SC_STATE_INPUT_RECOVERY
} SC_State;

typedef enum
{
    SC_FAULT_NONE,
    SC_FAULT_CONFIGURATION,
    SC_FAULT_ADC,
    SC_FAULT_SAMPLE_TIMEOUT,
    SC_FAULT_ZERO_CALIBRATION,
    SC_FAULT_INPUT_VOLTAGE,
    SC_FAULT_OUTPUT_OVERVOLTAGE,
    SC_FAULT_INPUT_OVERCURRENT,
    SC_FAULT_REVERSE_CURRENT,
    SC_FAULT_TIMING,
    SC_FAULT_DEBUGGER,
    SC_FAULT_SUPPLY,
    SC_FAULT_CPU,
    SC_FAULT_INPUT_POWER_LOSS
} SC_Fault;

typedef struct
{
    uint32_t state;
    uint32_t fault;
    uint32_t sample_count;
    uint32_t pulse_count;
    uint32_t current_limited;
    uint32_t max_isr_cycles;
    uint32_t switch_raw;
    uint32_t switch_enabled;
    uint32_t sd_high;
    uint32_t input_power_loss;
    uint32_t can_stop_pending; /* 掉电报文等待入队或发送确认。 */
    uint32_t can_stop_sent; /* TXBTO 确认成功；不代表应用层已执行 stop。 */
    uint32_t can_stop_error; /* 入队失败、发送取消、bus-off 或确认超时。 */
    uint32_t can_started;
    uint32_t can_bitrate_hz;
    uint32_t can_stop_queued;
    uint32_t can_last_error_code; /* 3=缺少总线 ACK。 */
    uint32_t can_bus_off;
    uint32_t can_tx_error_count;
    uint32_t can_status_queued; /* 周期报文累计入队数，不代表接收确认。 */
    uint32_t can_status_sent; /* 周期报文累计 TXBTO 成功数。 */
    uint32_t can_status_errors; /* 周期报文发送错误/超时数。 */
    uint32_t adc_input_current;
    uint32_t adc_output_voltage;
    uint32_t adc_input_voltage;
    float zero_counts;
    float input_v;
    float output_v;
    float input_a;
    float reference_v;
    float pulse_fraction; /* Normalized total PWM duty request. */
    uint32_t reverse_current_confirm_ticks; /* 功率启用时连续平均反向超限的控制周期数。 */
    uint32_t input_inrush_active; /* POWEN 打开后的预充窗口，期间不允许 PWM。 */
    uint32_t current_pause_active; /* 普通超流导致的可恢复停脉冲状态，不等于故障。 */
    uint32_t current_limit_events; /* 普通超流暂停的累计触发次数。 */
    uint32_t sustained_overcurrent_ticks; /* 连续平均超流控制周期数。 */
    uint32_t last_isr_cycles; /* 最近一次完整执行的 ADC 中断主体耗时。 */
    uint32_t isr_over_budget_count; /* ADC 中断主体超过统计预算的累计次数，默认不锁存故障。 */
    uint32_t pulse_window_ns; /* 最近一次发出的定时器窗口；实际栅极有效导通时间更短。 */
    uint32_t pulse_busy_skips; /* 前一个单脉冲仍执行时跳过的 ADC 发脉冲槽累计数。 */
    uint32_t pwm_frequency_hz; /* 连续 PWM 模式下的定时器频率；不表示示波器实测频率。 */
    uint32_t pwm_duty_permille; /* 最近成对提交的指令占空比，实际 Vgs 脉宽受死区影响。 */
    uint32_t pwm_update_count; /* 连续模式 CCR 成对更新次数；pulse_count 此模式只记录启动次数。 */
    uint32_t pwm_update_deferred; /* 距更新边界过近，CCR 写入推迟到下一 ADC 中断的次数。 */
    uint32_t adc_sync_partial_events; /* ADC1/ADC2 注入序列分先后完成的次数；等待两路齐备后再处理。 */
    uint32_t current_limit_raw_events; /* 原始 ADC 触发暂停次数，只统计每次暂停的入口。 */
    uint32_t current_limit_average_events; /* 1 ms 平均电流触发暂停次数。 */
    uint32_t current_limit_last_raw; /* 最近原始触发点的 ADC 电流码。 */
    uint32_t current_limit_threshold_raw; /* 本次零点校准推导的 30 A 阈值码。 */
    float current_limit_last_filtered_a; /* 最近暂停入口处的滤波电流，非瞬时峰值。 */
    uint32_t fault_restart_count; /* 本次连续软件故障恢复序列中的复位次数。 */
    uint32_t previous_fault; /* 最近一次自动复位的故障原因。 */
    float control_average_a;
    float control_peak_a;
    float current_target_a;
    float ramp_v_per_s;
    float discharge_v_per_s;
    float discharge_duty;
    float before_power_a;
    float before_pwm_a;
    float start_min_a;
    float bank_slope_v_per_s;
    float bank_net_w;
    float measured_input_w;
    uint32_t bank_window_count;
    uint32_t pwm_sync_fault; /* 1=从机启动超时，2=错过首窗口，3=运行中失步。 */
    uint32_t pwm_sync_polls;
    uint32_t pwm_sync_tim1_cnt;
    uint32_t pwm_sync_tim8_cnt;
    uint32_t bank_pause_events;
    uint32_t bank_paused_ms;
    uint32_t bank_max_duty_ms;
    uint32_t adc_window_samples; /* 最近一个 1 ms 控制窗口实际取得的 ADC 样本数。 */
    uint32_t adc_window_min_samples; /* 启动后观测到的最小窗口样本数。 */
    uint32_t adc_window_max_samples; /* 启动后观测到的最大窗口样本数。 */
    uint32_t adc_empty_windows; /* 没有新样本的控制窗口计数。 */
    uint32_t adc_sample_gap_events; /* 相邻 ADC 中断间隔超过 1.5 个采样周期的次数。 */
    uint32_t adc_max_sample_gap_cycles; /* 相邻 ADC 中断最大间隔（170 MHz 周期）。 */
    uint32_t control_tick_count; /* TIM7 1 kHz 控制节拍累计次数。 */
    uint32_t last_control_cycles; /* 最近一次控制节拍 ISR 执行周期数。 */
    uint32_t max_control_cycles; /* 历史最大控制节拍 ISR 执行周期数。 */
    uint32_t control_over_budget_count; /* 控制节拍 ISR 超过诊断预算的次数。 */
} SC_Status;

extern volatile SC_Status g_supercap_status;
extern volatile uint32_t g_supercap_fault;

typedef struct
{
    uint32_t state;
    uint32_t failed_step;
    uint32_t vrefint_cal;
    uint32_t adc1_vrefint;
    uint32_t vref_mv_from_cal;
    uint32_t adc1_pa0_short;
    uint32_t adc1_pa0_long;
    uint32_t adc2_pa0_long;
    uint32_t pa0_mv_from_cal;
    uint32_t gpioa_moder;
    uint32_t gpioa_pupdr;
    uint32_t adc_common_ccr;
    uint32_t vrefbuf_csr;
    uint32_t adc1_cfgr;
    uint32_t adc1_cfgr2;
    uint32_t adc1_gcomp;
    uint32_t adc1_difsel;
    uint32_t adc1_calfact;
    uint32_t adc1_jsqr;
    uint32_t adc1_smpr1;
    uint32_t adc1_smpr2;
    uint32_t adc2_cfgr;
    uint32_t adc2_cfgr2;
    uint32_t adc2_calfact;
    uint32_t adc2_jsqr;
    uint32_t zero_failure_flags;
    uint32_t zero_min;
    uint32_t zero_max;
    uint32_t zero_average;
    uint32_t idle_vref_mv;
    uint32_t zero_valid;
    uint32_t zero_updates;
    uint32_t zero_resets;
    uint32_t calibration_phase; /* 0=等待 VREF+ 稳定，1=零点采样窗口。 */
    uint32_t vref_stable_ms; /* 当前 VREF+ 稳定窗口累计毫秒数。 */
    uint32_t zero_window_samples; /* 零点采样窗口已累计的有效 ADC 样本数。 */
} SC_ADCDiagnostic;

extern volatile SC_ADCDiagnostic g_supercap_adc_diagnostic;

void SuperCap_Init(void);
void SuperCap_Boot(void);
void SuperCap_Process(void);
void SuperCap_SafetyTick(void);
void SuperCap_EmergencyStop(SC_Fault fault);
uint32_t SuperCap_ADCInterrupt(void);
void SuperCap_ControlTimerISR(void);

#endif
