#include "supercap_app.h"
#include "supercap_control.h"
#include "supercap_config.h"
#include "main.h"
#include <math.h>
#include <stdio.h>

extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern OPAMP_HandleTypeDef hopamp1;
extern TIM_HandleTypeDef htim1;
extern TIM_HandleTypeDef htim8;
extern UART_HandleTypeDef huart1;
extern FDCAN_HandleTypeDef hfdcan1;

volatile SC_Status g_supercap_status;
volatile uint32_t g_supercap_fault;
volatile SC_ADCDiagnostic g_supercap_adc_diagnostic;

static SC_Controller controller;
static SC_Measurement measurement;
static volatile uint32_t sampling_started;
static volatile uint32_t last_sample_ms;
static uint32_t zero_vref_anchor_mv;
static uint32_t vref_stable_samples;
static uint32_t vref_discard_samples;
static uint32_t vref_sample_divider;
static float zero_window_start;
static uint32_t zero_warmup_windows;
typedef enum
{
    SC_CAL_PHASE_VREF_WAIT,
    SC_CAL_PHASE_ZERO_WINDOW
} SC_CalPhase;
static SC_CalPhase cal_phase;
static uint32_t resume_calibration;
static uint32_t state_ticks;
static float bank_start_v;
static float input_power_sum;
static uint32_t window_start_events;
static uint32_t window_paused_ms;
static uint32_t window_max_duty_ms;
static volatile uint32_t adc1_injected_ready;
static volatile uint32_t adc2_injected_ready;
static volatile uint32_t adc_window_samples;
static volatile uint32_t adc_window_sum_current;
static volatile uint32_t adc_window_sum_output;
static volatile uint32_t adc_window_sum_input;
static volatile uint32_t adc_window_min_current = SC_ADC_FULL_SCALE;
static volatile uint32_t adc_window_max_current;
static uint32_t adc1_pending_current;
static uint32_t adc1_pending_output;
static uint32_t adc2_pending_input;
static volatile uint32_t adc_overvoltage_pending;
static volatile uint32_t adc_switch_off_pending;
static uint32_t adc_phase_count;
static uint32_t adc_gap_valid;
static uint32_t last_adc_isr_cycle;
static volatile uint32_t control_timer_started;
static uint32_t zero_sum;
static uint32_t zero_count;
static uint32_t zero_min = SC_ADC_FULL_SCALE;
static uint32_t zero_max;
static volatile uint32_t calibrated;
static uint32_t filtered;
static uint32_t forward_trip_counts;
static uint32_t reverse_current_ticks;
static uint32_t power_enable_ms;
static uint32_t current_pause_active;
static uint32_t current_pause_last_ms;
static uint32_t current_pause_applied_raw_events;
static uint32_t sustained_overcurrent_ticks;
static uint32_t output_trip_counts;
static uint32_t overvoltage_recovery_below_since_ms;
static uint32_t overvoltage_recovery_timer_active;
static uint32_t input_recovery_in_range_since_ms;
static uint32_t input_recovery_timer_active;
static uint32_t switch_ticks;
static uint32_t switch_previous;
static uint32_t switch_stable;
static uint32_t switch_off_seen;
static uint32_t pulse_accumulator;
static uint32_t pulse_request;
static volatile uint32_t pwm_update_pending;
static volatile uint32_t pwm_pending_window;
static uint32_t cooldown_samples;
static uint32_t remaining_cooldown;
static uint32_t pulse_busy_samples;
static uint32_t pulse_slot_phase;
static char telemetry_buffer[SC_TELEMETRY_BUFFER_SIZE];
static uint32_t input_voltage_valid;
static float previous_input_voltage;
static volatile uint32_t can_stop_pending;
static uint32_t can_started;
static uint32_t can_stop_buffer;
static uint32_t can_stop_wait_started;
static uint32_t can_stop_wait_ms;
static uint32_t can_status_buffer;
static uint32_t can_status_queued_ms;
static uint32_t can_status_last_ms;
static uint8_t can_report_sequence;
static uint32_t fault_since_ms;
static uint32_t supply_good_since_ms;
static uint32_t supply_good_timer_active;
static volatile struct
{
    uint32_t magic;
    uint32_t resume;
    uint32_t count;
    uint32_t fault;
    uint32_t check;
} recovery_boot __attribute__((section(".sc_recovery")));

static uint32_t SC_EnterCritical(void);
static void SC_LeaveCritical(uint32_t previous_mask);
static void SC_OutputsOff(void);
static uint32_t SC_ReadEnableSwitch(void);
static void SC_ResetZeroWindow(void);
static void SC_InvalidateZero(void);
static void SC_SchedulePulse(void);
static void SC_ApplyPendingPwm(void);
static uint32_t SC_PrepareVrefSampling(void);
static uint32_t SC_SampleVrefMv(uint32_t *mv);
static uint32_t SC_StartInjectedSampling(void);
static uint32_t SC_StopInjectedSampling(void);
static void SC_BeginCalibration(void);
static void SC_CalibrationTick(uint32_t samples, uint32_t sum_current_raw,
    uint32_t min_current_raw, uint32_t max_current_raw);
#if SC_HARDWARE_PWM_ENABLE != 0
static void SC_StopHardwarePWM(void);
#endif

#if SC_CAN_ENABLE != 0
typedef struct
{
    uint32_t fault;
    uint32_t input_power_loss;
    uint32_t state;
    uint32_t current_limited;
    float output_v;
    float input_a;
} SC_CANReportSnapshot;

static void SC_PackCANReport(const SC_CANReportSnapshot *snapshot, uint32_t measurement_valid,
    uint32_t emergency, uint8_t sequence, uint8_t *payload)
{
    uint8_t flags = 0U;
    if ((snapshot->fault != SC_FAULT_NONE) || (snapshot->input_power_loss != 0UL))
    {
        emergency = 1UL;
    }
    float voltage = snapshot->output_v;
    float current = snapshot->input_a;
    if ((measurement_valid != 0UL) && isfinite(voltage) && isfinite(current))
    {
        flags |= SC_CAN_FLAG_MEASUREMENT_VALID;
    }
    if (snapshot->state == SC_STATE_RUNNING)
    {
        flags |= SC_CAN_FLAG_RUNNING;
    }
    if (emergency != 0UL)
    {
        flags |= SC_CAN_FLAG_EMERGENCY_STOP;
    }
    if (snapshot->current_limited != 0UL)
    {
        flags |= SC_CAN_FLAG_CURRENT_LIMITED;
    }
    if (snapshot->fault != SC_FAULT_NONE)
    {
        flags |= SC_CAN_FLAG_FAULT;
    }
    float scaled_voltage = voltage * SC_CAN_VOLTAGE_SCALE;
    float scaled_current = current * SC_CAN_CURRENT_SCALE;
    if (!isfinite(scaled_voltage) || !isfinite(scaled_current))
    {
        flags &= (uint8_t)~SC_CAN_FLAG_MEASUREMENT_VALID;
        scaled_voltage = 0.0f;
        scaled_current = 0.0f;
    }
    if ((scaled_voltage < 0.0f) || (scaled_voltage > (float)UINT16_MAX) ||
        (scaled_current < (float)INT16_MIN) || (scaled_current > (float)INT16_MAX))
    {
        flags &= (uint8_t)~SC_CAN_FLAG_MEASUREMENT_VALID;
    }
    scaled_voltage = fminf(fmaxf(scaled_voltage, 0.0f), (float)UINT16_MAX);
    scaled_current = fminf(fmaxf(scaled_current, (float)INT16_MIN), (float)INT16_MAX);
    uint16_t voltage_code = (uint16_t)(scaled_voltage + 0.5f);
    int16_t current_code = (int16_t)(scaled_current + ((scaled_current < 0.0f) ? -0.5f : 0.5f));
    uint16_t current_bits = (uint16_t)current_code;
    payload[0] = (uint8_t)voltage_code;
    payload[1] = (uint8_t)(voltage_code >> 8UL);
    payload[2] = (uint8_t)current_bits;
    payload[3] = (uint8_t)(current_bits >> 8UL);
    payload[4] = flags;
    payload[5] = (uint8_t)snapshot->state;
    payload[6] = (uint8_t)snapshot->fault;
    payload[7] = sequence;
}

static uint32_t SC_ReadCANDiagnostics(void)
{
    FDCAN_ProtocolStatusTypeDef protocol = {0};
    FDCAN_ErrorCountersTypeDef counters = {0};
    if ((HAL_FDCAN_GetProtocolStatus(&hfdcan1, &protocol) != HAL_OK) ||
        (HAL_FDCAN_GetErrorCounters(&hfdcan1, &counters) != HAL_OK))
    {
        return 0UL;
    }
    if (protocol.LastErrorCode != FDCAN_PROTOCOL_ERROR_NO_CHANGE)
    {
        g_supercap_status.can_last_error_code = protocol.LastErrorCode;
    }
    g_supercap_status.can_bus_off = protocol.BusOff;
    g_supercap_status.can_tx_error_count = counters.TxErrorCnt;
    return 1UL;
}

static HAL_StatusTypeDef SC_QueueCANReport(uint32_t identifier, uint32_t emergency)
{
    SC_CANReportSnapshot snapshot;
    uint32_t previous_mask = SC_EnterCritical();
    snapshot.fault = g_supercap_status.fault;
    snapshot.input_power_loss = g_supercap_status.input_power_loss;
    snapshot.state = g_supercap_status.state;
    snapshot.current_limited = g_supercap_status.current_limited;
    snapshot.output_v = g_supercap_status.output_v;
    snapshot.input_a = g_supercap_status.input_a;
    uint32_t measurement_valid = (calibrated != 0UL);
    SC_LeaveCritical(previous_mask);
    uint8_t payload[SC_CAN_REPORT_DATA_LENGTH];
    SC_PackCANReport(&snapshot, measurement_valid, emergency, can_report_sequence, payload);
    FDCAN_TxHeaderTypeDef header = {0};
    header.Identifier = identifier;
    header.IdType = FDCAN_STANDARD_ID;
    header.TxFrameType = FDCAN_DATA_FRAME;
    header.DataLength = FDCAN_DLC_BYTES_8;
    header.ErrorStateIndicator = FDCAN_ESI_ACTIVE;
    header.BitRateSwitch = FDCAN_BRS_OFF;
    header.FDFormat = FDCAN_CLASSIC_CAN;
    header.TxEventFifoControl = FDCAN_NO_TX_EVENTS;
    header.MessageMarker = 0UL;
    previous_mask = SC_EnterCritical();
    uint32_t queue_suppressed = ((emergency == 0UL) &&
        ((can_stop_pending != 0UL) ||
         ((g_supercap_fault != SC_FAULT_NONE) && (g_supercap_fault != snapshot.fault)))) ? 1UL : 0UL;
    SC_LeaveCritical(previous_mask);
    if (queue_suppressed != 0UL)
    {
        return HAL_BUSY;
    }
    HAL_StatusTypeDef result = HAL_FDCAN_AddMessageToTxFifoQ(&hfdcan1, &header, payload);
    if (result == HAL_OK)
    {
        can_report_sequence = (uint8_t)(can_report_sequence + 1U);
    }
    return result;
}
#endif

static uint32_t SC_StartCAN(void)
{
#if SC_CAN_ENABLE != 0
    uint32_t kernel_clock = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_FDCAN);
    uint32_t bit_divisor = hfdcan1.Init.NominalPrescaler *
        (1UL + hfdcan1.Init.NominalTimeSeg1 + hfdcan1.Init.NominalTimeSeg2);
    if ((hfdcan1.Init.ClockDivider != FDCAN_CLOCK_DIV1) ||
        (hfdcan1.Init.TxFifoQueueMode != FDCAN_TX_QUEUE_OPERATION) || (bit_divisor == 0UL) ||
        (kernel_clock != SC_CAN_KERNEL_CLOCK_HZ) ||
        (kernel_clock / bit_divisor != SC_CAN_BITRATE_HZ) ||
        (kernel_clock % bit_divisor != 0UL))
    {
        return 0UL;
    }
    g_supercap_status.can_bitrate_hz = kernel_clock / bit_divisor;
    GPIOB->BSRR = (uint32_t)CAN_STB_Pin << 16UL;
    if ((HAL_FDCAN_ConfigGlobalFilter(&hfdcan1, FDCAN_REJECT, FDCAN_REJECT,
            FDCAN_REJECT_REMOTE, FDCAN_REJECT_REMOTE) != HAL_OK) ||
        (HAL_FDCAN_Start(&hfdcan1) != HAL_OK))
    {
        GPIOB->BSRR = CAN_STB_Pin;
        return 0UL;
    }
    can_started = 1UL;
    g_supercap_status.can_started = 1UL;
#else
    can_started = 0UL;
#endif
    return 1UL;
}

static void SC_ServiceStopCAN(void)
{
#if SC_CAN_ENABLE != 0
    if ((can_stop_pending == 0UL) || (can_started == 0UL))
    {
        return;
    }
    uint32_t now_ms = HAL_GetTick();
    if (can_stop_wait_started == 0UL)
    {
        can_stop_wait_ms = now_ms;
        can_stop_wait_started = 1UL;
    }
    if (SC_ReadCANDiagnostics() == 0UL)
    {
        g_supercap_status.can_stop_error = 1UL;
    }
    if ((can_stop_buffer != 0UL) &&
        ((hfdcan1.Instance->TXBTO & can_stop_buffer) != 0UL))
    {
        can_stop_pending = 0UL;
        g_supercap_status.can_stop_pending = 0UL;
        g_supercap_status.can_stop_sent = 1UL;
        g_supercap_status.can_stop_error = 0UL;
        return;
    }
    if ((g_supercap_status.can_bus_off != 0UL) || (g_supercap_status.can_stop_error != 0UL) ||
        ((uint32_t)(now_ms - can_stop_wait_ms) >= SC_CAN_STOP_TIMEOUT_MS) ||
        ((can_stop_buffer != 0UL) &&
         (((hfdcan1.Instance->TXBCF & can_stop_buffer) != 0UL) ||
          (HAL_FDCAN_IsTxBufferMessagePending(&hfdcan1, can_stop_buffer) == 0UL))))
    {
        if (can_stop_buffer != 0UL)
        {
            (void)HAL_FDCAN_AbortTxRequest(&hfdcan1, can_stop_buffer);
        }
        can_stop_pending = 0UL;
        g_supercap_status.can_stop_pending = 0UL;
        g_supercap_status.can_stop_error = 1UL;
        return;
    }
    if ((can_stop_buffer != 0UL) ||
        ((hfdcan1.Instance->TXFQS & FDCAN_TXFQS_TFQF) != 0UL))
    {
        return;
    }
    if (SC_QueueCANReport(SC_CAN_STOP_IDENTIFIER, 1UL) == HAL_OK)
    {
        can_stop_buffer = HAL_FDCAN_GetLatestTxFifoQRequestBuffer(&hfdcan1);
        g_supercap_status.can_stop_queued = 1UL;
    }
    else
    {
        g_supercap_status.can_stop_error = 1UL;
    }
#endif
}

static void SC_ServiceCAN(void)
{
#if SC_CAN_ENABLE != 0
    if (can_started == 0UL)
    {
        return;
    }
    uint32_t now_ms = HAL_GetTick();
    if ((can_stop_pending != 0UL) && (can_status_buffer != 0UL))
    {
        (void)HAL_FDCAN_AbortTxRequest(&hfdcan1, can_status_buffer);
        can_status_buffer = 0UL;
    }
    SC_ServiceStopCAN();
    if (can_stop_pending != 0UL)
    {
        return;
    }
    if (can_status_buffer != 0UL)
    {
        if ((hfdcan1.Instance->TXBTO & can_status_buffer) != 0UL)
        {
            g_supercap_status.can_status_sent++;
            can_status_buffer = 0UL;
        }
        else if (((hfdcan1.Instance->TXBCF & can_status_buffer) != 0UL) ||
            (HAL_FDCAN_IsTxBufferMessagePending(&hfdcan1, can_status_buffer) == 0UL) ||
            ((uint32_t)(now_ms - can_status_queued_ms) >= SC_CAN_STOP_TIMEOUT_MS))
        {
            (void)HAL_FDCAN_AbortTxRequest(&hfdcan1, can_status_buffer);
            g_supercap_status.can_status_errors++;
            can_status_buffer = 0UL;
        }
    }
    if ((uint32_t)(now_ms - can_status_last_ms) < SC_CAN_STATUS_INTERVAL_MS)
    {
        return;
    }
    can_status_last_ms = now_ms;
    if ((SC_ReadCANDiagnostics() == 0UL) || (g_supercap_status.can_bus_off != 0UL))
    {
        g_supercap_status.can_status_errors++;
        return;
    }
    if ((can_status_buffer != 0UL) ||
        ((hfdcan1.Instance->TXFQS & FDCAN_TXFQS_TFQF) != 0UL))
    {
        return;
    }
    HAL_StatusTypeDef result = SC_QueueCANReport(SC_CAN_STATUS_IDENTIFIER, 0UL);
    if (result == HAL_OK)
    {
        can_status_buffer = HAL_FDCAN_GetLatestTxFifoQRequestBuffer(&hfdcan1);
        can_status_queued_ms = now_ms;
        g_supercap_status.can_status_queued++;
    }
    else if (result != HAL_BUSY)
    {
        g_supercap_status.can_status_errors++;
    }
#endif
}

static void SC_BeginInputRecovery(SC_Fault fault)
{
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    SC_OutputsOff();
    input_recovery_timer_active = 0UL;
    g_supercap_status.input_power_loss = (fault == SC_FAULT_INPUT_POWER_LOSS) ? 1UL : 0UL;
    g_supercap_status.fault = fault;
    g_supercap_status.state = SC_STATE_INPUT_RECOVERY;
    g_supercap_status.pulse_fraction = SC_CONTROLLER_FRACTION_MIN;
    can_stop_pending = 1UL;
    g_supercap_status.can_stop_pending = 1UL;
    state_ticks = 0UL;
}

void SuperCap_Boot(void)
{
    if (((RCC->CSR & RCC_CSR_SFTRSTF) != 0UL) &&
        ((RCC->CSR & RCC_CSR_BORRSTF) == 0UL) &&
        (recovery_boot.magic == 0x53435243UL) &&
        (recovery_boot.check == ~(recovery_boot.magic ^ recovery_boot.resume ^
            recovery_boot.count ^ recovery_boot.fault)))
    {
        switch_off_seen = (recovery_boot.resume == 1UL) ? 1UL : 0UL;
        resume_calibration = switch_off_seen;
        g_supercap_status.fault_restart_count = recovery_boot.count;
        g_supercap_status.previous_fault = recovery_boot.fault;
    }
    recovery_boot.magic = 0UL;
    __HAL_RCC_CLEAR_RESET_FLAGS();
}

static void SC_RestartAfterFault(void)
{
    __disable_irq();
    SC_OutputsOff();
    recovery_boot.magic = 0x53435243UL;
    recovery_boot.resume = ((switch_off_seen != 0UL) &&
        (SC_ReadEnableSwitch() != 0UL)) ? 1UL : 0UL;
    recovery_boot.count = g_supercap_status.fault_restart_count + 1UL;
    recovery_boot.fault = g_supercap_fault;
    recovery_boot.check = ~(recovery_boot.magic ^ recovery_boot.resume ^
        recovery_boot.count ^ recovery_boot.fault);
    __DSB();
    NVIC_SystemReset();
}

static HAL_StatusTypeDef SC_ReadDiagnosticChannel(ADC_HandleTypeDef *adc,
    uint32_t channel, uint32_t sampling_time, volatile uint32_t *average)
{
    ADC_ChannelConfTypeDef config = {0};
    config.Channel = channel;
    config.Rank = ADC_REGULAR_RANK_1;
    config.SamplingTime = sampling_time;
    config.SingleDiff = ADC_SINGLE_ENDED;
    config.OffsetNumber = ADC_OFFSET_NONE;
    HAL_StatusTypeDef result = HAL_ADC_ConfigChannel(adc, &config);
    if (result != HAL_OK)
    {
        return result;
    }
    HAL_Delay(1UL);
    uint32_t total = 0UL;
    for (uint32_t sample = 0UL; sample <= SC_ADC_DIAGNOSTIC_SAMPLES; sample++)
    {
        result = HAL_ADC_Start(adc);
        if (result != HAL_OK)
        {
            break;
        }
        result = HAL_ADC_PollForConversion(adc, SC_ADC_DIAGNOSTIC_TIMEOUT_MS);
        if (result != HAL_OK)
        {
            break;
        }
        uint32_t raw = HAL_ADC_GetValue(adc);
        if (sample != 0UL)
        {
            total += raw;
        }
    }
    HAL_StatusTypeDef stop_result = HAL_ADC_Stop(adc);
    if ((result != HAL_OK) || (stop_result != HAL_OK))
    {
        return HAL_ERROR;
    }
    *average = (total + SC_ADC_DIAGNOSTIC_SAMPLES / 2UL) / SC_ADC_DIAGNOSTIC_SAMPLES;
    return HAL_OK;
}

static uint32_t SC_RunADCDiagnostic(void)
{
    HAL_StatusTypeDef stop1;
    HAL_StatusTypeDef stop2;
    uint32_t adc1_sqr1 = ADC1->SQR1;
    uint32_t adc2_sqr1 = ADC2->SQR1;
    uint32_t adc1_smpr1 = ADC1->SMPR1;
    uint32_t adc1_smpr2 = ADC1->SMPR2;
    uint32_t adc2_smpr1 = ADC2->SMPR1;
    uint32_t adc2_smpr2 = ADC2->SMPR2;
    uint32_t adc_common_ccr = ADC12_COMMON->CCR;
    g_supercap_adc_diagnostic.state = 1UL;
    g_supercap_adc_diagnostic.vrefint_cal = *VREFINT_CAL_ADDR;
    g_supercap_adc_diagnostic.gpioa_moder = GPIOA->MODER;
    g_supercap_adc_diagnostic.gpioa_pupdr = GPIOA->PUPDR;
    g_supercap_adc_diagnostic.adc_common_ccr = adc_common_ccr;
    g_supercap_adc_diagnostic.vrefbuf_csr = VREFBUF->CSR;
    g_supercap_adc_diagnostic.adc1_cfgr = ADC1->CFGR;
    g_supercap_adc_diagnostic.adc1_cfgr2 = ADC1->CFGR2;
    g_supercap_adc_diagnostic.adc1_gcomp = ADC1->GCOMP;
    g_supercap_adc_diagnostic.adc1_difsel = ADC1->DIFSEL;
    g_supercap_adc_diagnostic.adc1_calfact = ADC1->CALFACT;
    g_supercap_adc_diagnostic.adc1_jsqr = ADC1->JSQR;
    g_supercap_adc_diagnostic.adc1_smpr1 = adc1_smpr1;
    g_supercap_adc_diagnostic.adc1_smpr2 = adc1_smpr2;
    g_supercap_adc_diagnostic.adc2_cfgr = ADC2->CFGR;
    g_supercap_adc_diagnostic.adc2_cfgr2 = ADC2->CFGR2;
    g_supercap_adc_diagnostic.adc2_calfact = ADC2->CALFACT;
    g_supercap_adc_diagnostic.adc2_jsqr = ADC2->JSQR;
    HAL_Delay(SC_STARTUP_SETTLE_MS);
    uint32_t step = 1UL;
    uint32_t note_step = 0UL;
    if (SC_ReadDiagnosticChannel(&hadc1, ADC_CHANNEL_VREFINT, ADC_SAMPLETIME_640CYCLES_5,
        &g_supercap_adc_diagnostic.adc1_vrefint) != HAL_OK)
    {
        goto restore;
    }
    step = 2UL;
    if ((g_supercap_adc_diagnostic.vrefint_cal == 0UL) ||
        (g_supercap_adc_diagnostic.vrefint_cal >= SC_ADC_FULL_SCALE) ||
        (g_supercap_adc_diagnostic.adc1_vrefint == 0UL) ||
        (g_supercap_adc_diagnostic.adc1_vrefint >= SC_ADC_FULL_SCALE))
    {
        /* VREF+ may not be established yet when the MCU is powered before
         * the 5 V rail. Record the invalid self-test but keep running: the
         * calibration phase waits for VREF+ to stabilize before zeroing. */
        note_step = 2UL;
        g_supercap_adc_diagnostic.vref_mv_from_cal = 0UL;
    }
    else
    {
        g_supercap_adc_diagnostic.vref_mv_from_cal = __LL_ADC_CALC_VREFANALOG_VOLTAGE(
            g_supercap_adc_diagnostic.adc1_vrefint, LL_ADC_RESOLUTION_12B);
    }
    step = 3UL;
    if (SC_ReadDiagnosticChannel(&hadc1, ADC_CHANNEL_1, ADC_SAMPLETIME_47CYCLES_5,
        &g_supercap_adc_diagnostic.adc1_pa0_short) != HAL_OK)
    {
        goto restore;
    }
    step = 4UL;
    if (SC_ReadDiagnosticChannel(&hadc1, ADC_CHANNEL_1, ADC_SAMPLETIME_640CYCLES_5,
        &g_supercap_adc_diagnostic.adc1_pa0_long) != HAL_OK)
    {
        goto restore;
    }
    step = 5UL;
    if (SC_ReadDiagnosticChannel(&hadc2, ADC_CHANNEL_1, ADC_SAMPLETIME_640CYCLES_5,
        &g_supercap_adc_diagnostic.adc2_pa0_long) != HAL_OK)
    {
        goto restore;
    }
    if (g_supercap_adc_diagnostic.vref_mv_from_cal != 0UL)
    {
        g_supercap_adc_diagnostic.pa0_mv_from_cal =
            g_supercap_adc_diagnostic.adc1_pa0_long *
            g_supercap_adc_diagnostic.vref_mv_from_cal / SC_ADC_FULL_SCALE;
    }
    else
    {
        g_supercap_adc_diagnostic.pa0_mv_from_cal = 0UL;
    }
    step = 0UL;

restore:
    stop1 = HAL_ADC_Stop(&hadc1);
    stop2 = HAL_ADC_Stop(&hadc2);
    if ((stop1 != HAL_OK) || (stop2 != HAL_OK))
    {
        g_supercap_adc_diagnostic.failed_step = 6UL;
        g_supercap_adc_diagnostic.state = 3UL;
        return 0UL;
    }
    ADC1->SQR1 = adc1_sqr1;
    ADC2->SQR1 = adc2_sqr1;
    ADC1->SMPR1 = adc1_smpr1;
    ADC1->SMPR2 = adc1_smpr2;
    ADC2->SMPR1 = adc2_smpr1;
    ADC2->SMPR2 = adc2_smpr2;
    ADC12_COMMON->CCR = adc_common_ccr;
    g_supercap_adc_diagnostic.failed_step = (step == 0UL) ? note_step : step;
    g_supercap_adc_diagnostic.state = (step == 0UL) ? 2UL : 3UL;
    return (step == 0UL) ? 1UL : 0UL;
}

static uint32_t SC_EnterCritical(void)
{
    uint32_t previous_mask = __get_PRIMASK();
    __disable_irq();
    return previous_mask;
}

static void SC_LeaveCritical(uint32_t previous_mask)
{
    __set_PRIMASK(previous_mask);
}

static void SC_SetState(SC_State state)
{
    uint32_t previous_mask = SC_EnterCritical();
    if (g_supercap_fault == SC_FAULT_NONE)
    {
        g_supercap_status.state = (uint32_t)state;
        state_ticks = 0UL;
    }
    SC_LeaveCritical(previous_mask);
}

static uint32_t SC_NanosecondsToTicks(uint32_t nanoseconds)
{
    return (uint32_t)(((uint64_t)SC_TIMER_CLOCK_HZ * nanoseconds) / 1000000000ULL);
}

static uint32_t SC_ReadEnableSwitch(void)
{
    uint32_t pin_high = ((GPIOB->IDR & POW_ON_SIG_Pin) != 0UL) ? 1UL : 0UL;
    return (SC_ENABLE_SWITCH_ACTIVE_HIGH != 0) ? pin_high : (1UL - pin_high);
}

static void SC_ReleaseShutdown(void)
{
    if ((g_supercap_fault == SC_FAULT_NONE) && (calibrated != 0UL) &&
        (sampling_started != 0UL) && (switch_stable != 0UL) &&
        (SC_ReadEnableSwitch() != 0UL))
    {
        GPIOB->BSRR = (uint32_t)SD_Pin << 16UL;
        g_supercap_status.sd_high = 0UL;
    }
    else
    {
        GPIOB->BSRR = SD_Pin;
        g_supercap_status.sd_high = 1UL;
    }
}

static void SC_OutputsOff(void)
{
    GPIOB->BSRR = SD_Pin | ((uint32_t)POWEN_Pin << 16UL);
    g_supercap_status.sd_high = 1UL;
    CLEAR_BIT(TIM1->BDTR, TIM_BDTR_MOE);
    CLEAR_BIT(TIM8->BDTR, TIM_BDTR_MOE);
    TIM1->CCER = 0UL;
    TIM8->CCER = 0UL;
    CLEAR_BIT(TIM1->CR1, TIM_CR1_CEN);
    CLEAR_BIT(TIM8->CR1, TIM_CR1_CEN);
    pulse_request = 0UL;
    pulse_accumulator = 0UL;
    pwm_update_pending = 0UL;
    pwm_pending_window = 0UL;
    remaining_cooldown = 0UL;
    pulse_busy_samples = 0UL;
    pulse_slot_phase = 0UL;
    g_supercap_status.pulse_window_ns = 0UL;
    g_supercap_status.pwm_duty_permille = 0UL;
    reverse_current_ticks = 0UL;
    g_supercap_status.reverse_current_confirm_ticks = 0UL;
    current_pause_active = 0UL;
    sustained_overcurrent_ticks = 0UL;
    g_supercap_status.input_inrush_active = 0UL;
    g_supercap_status.current_pause_active = 0UL;
    g_supercap_status.sustained_overcurrent_ticks = 0UL;
    g_supercap_status.current_limited = 0UL;
    g_supercap_status.current_target_a = 0.0f;
    g_supercap_status.ramp_v_per_s = 0.0f;
    g_supercap_status.discharge_v_per_s = 0.0f;
    g_supercap_status.discharge_duty = 0.0f;
}

static uint32_t SC_PowerSequenceActive(void)
{
    return ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING)) ||
        (g_supercap_status.state == SC_STATE_OVERVOLTAGE_RECOVERY) ||
        (g_supercap_status.state == SC_STATE_INPUT_RECOVERY);
}

static void SC_BeginOvervoltageRecovery(void)
{
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    SC_OutputsOff();
    input_recovery_timer_active = 0UL;
    g_supercap_status.input_power_loss = 0UL;
    overvoltage_recovery_timer_active = 0UL;
    overvoltage_recovery_below_since_ms = 0UL;
    g_supercap_status.fault = SC_FAULT_NONE;
    g_supercap_status.state = SC_STATE_OVERVOLTAGE_RECOVERY;
    state_ticks = 0UL;
}

void SuperCap_EmergencyStop(SC_Fault fault)
{
    uint32_t previous_mask = SC_EnterCritical();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    SC_OutputsOff();
    CLEAR_BIT(TIM6->CR1, TIM_CR1_CEN);
    CLEAR_BIT(ADC1->IER, ADC_IER_JEOSIE | ADC_IER_JEOCIE | ADC_IER_JQOVFIE | ADC_IER_OVRIE);
    CLEAR_BIT(ADC2->IER, ADC_IER_JEOSIE | ADC_IER_JEOCIE | ADC_IER_JQOVFIE | ADC_IER_OVRIE);
    if (control_timer_started != 0UL)
    {
        CLEAR_BIT(TIM7->CR1, TIM_CR1_CEN);
        control_timer_started = 0UL;
    }
    adc_overvoltage_pending = 0UL;
    adc_switch_off_pending = 0UL;
    sampling_started = 0UL;
    if (g_supercap_fault == SC_FAULT_NONE)
    {
        fault_since_ms = HAL_GetTick();
        supply_good_timer_active = 0UL;
        g_supercap_fault = (uint32_t)fault;
        can_stop_pending = 1UL;
        g_supercap_status.can_stop_pending = 1UL;
    }
    g_supercap_status.fault = g_supercap_fault;
    g_supercap_status.state = SC_STATE_FAULT;
    g_supercap_status.pulse_fraction = SC_CONTROLLER_FRACTION_MIN;
    if (fault == SC_FAULT_CPU)
    {
        SC_RestartAfterFault();
    }
    SC_LeaveCritical(previous_mask);
}

static uint32_t SC_ConfigurationValid(void)
{
#if SC_HARDWARE_PWM_ENABLE != 0
    float worst_increment = SC_INPUT_MAX_VOLTAGE_V *
        (float)(SC_POWER_PWM_MAX_WINDOW_NS + SC_DRIVER_UNCERTAINTY_NS) * 1.0e-9f /
        (SC_INDUCTANCE_H * SC_INDUCTANCE_MIN_RATIO);
#else
    float worst_increment = SC_INPUT_MAX_VOLTAGE_V *
        (float)(SC_PULSE_WINDOW_NS + SC_DRIVER_UNCERTAINTY_NS) * 1.0e-9f /
        (SC_INDUCTANCE_H * SC_INDUCTANCE_MIN_RATIO);
#endif
    return (HAL_RCC_GetPCLK1Freq() == SC_TIMER_CLOCK_HZ) &&
        (HAL_RCC_GetPCLK2Freq() == SC_TIMER_CLOCK_HZ) &&
        (htim1.Init.Prescaler == SC_PWM_PRESCALER) &&
        (htim8.Init.Prescaler == SC_PWM_PRESCALER) &&
        (htim1.Init.Period == SC_PWM_PERIOD_TICKS) &&
        (htim8.Init.Period == SC_PWM_PERIOD_TICKS) &&
        ((TIM1->BDTR & TIM_BDTR_DTG) == SC_PWM_DEADTIME_DTG) &&
        ((TIM8->BDTR & TIM_BDTR_DTG) == SC_PWM_DEADTIME_DTG) &&
        ((ADC1->JSQR & ADC_JSQR_JL) == (SC_ADC_INJECTED_RANKS_ADC1 - 1UL)) &&
        ((ADC2->JSQR & ADC_JSQR_JL) == (SC_ADC_INJECTED_RANKS_ADC2 - 1UL)) &&
        (SC_CONTROL_FREQUENCY_HZ == 1000UL) &&
        (SC_INPUT_CURRENT_LIMIT_A > SC_CURRENT_HEADROOM_A) &&
        (SC_CURRENT_HEADROOM_A > 0.0f) &&
        (SC_CURRENT_KP >= 0.0f) && (SC_CURRENT_KI_PER_S > 0.0f) &&
        (SC_CURRENT_DUTY_RISE_PER_S > 0.0f) && (SC_CURRENT_DUTY_FALL_PER_S > 0.0f) &&
        (SC_CURRENT_PEAK_RELEASE_A_PER_S > 0.0f) &&
        (SC_CURRENT_PEAK_MARGIN_RATIO >= 0.0f) && (SC_CURRENT_PEAK_MARGIN_RATIO < 1.0f) &&
        (SC_LOW_VOLTAGE_RAMP_RATIO > 0.0f) && (SC_LOW_VOLTAGE_RAMP_RATIO <= 1.0f) &&
        (SC_BOOST_RAMP_FULL_V > SC_BOOST_RAMP_START_V) &&
        (SC_BOOST_RAMP_MAX_V_PER_S >= SC_OUTPUT_RAMP_V_PER_S) &&
        (SC_BOOST_RAMP_TAPER_V > 0.0f) && (SC_RAMP_CURRENT_BAND_A > 0.0f) &&
        (SC_DISCHARGE_DEADBAND_V_PER_S >= 0.0f) && (SC_DISCHARGE_LEAD_MS >= 0.0f) &&
        (SC_DISCHARGE_MAX_DUTY >= 0.0f) && (SC_DISCHARGE_MAX_DUTY <= 0.01f) &&
#if SC_ASSIST_ENABLED
        (SC_BANK_CELL_F > 0.0f) && (SC_ASSIST_EFFICIENCY > 0.0f && SC_ASSIST_EFFICIENCY <= 1.0f) &&
        (SC_ASSIST_LOAD_ALPHA > 0.0f && SC_ASSIST_LOAD_ALPHA <= 1.0f) &&
        (SC_ASSIST_OBSERVER_ALPHA > 0.0f && SC_ASSIST_OBSERVER_ALPHA <= 1.0f) &&
        (SC_ASSIST_STEP_V > 0.0f && SC_ASSIST_RIPPLE_A > 0.0f && SC_ASSIST_POWER_TOL_W >= 0.0f) &&
        (SC_ASSIST_MIN_V > 0.0f && SC_ASSIST_MIN_V < SC_OUTPUT_TARGET_VOLTAGE_V) &&
        (SC_ASSIST_CV_BAND_V > 0.0f && SC_ASSIST_RECOVERY_S > 0.0f && SC_ASSIST_DEFICIT_W > 0.0f) &&
        (SC_ASSIST_BASE_WEIGHT >= 0.0f && SC_ASSIST_ENERGY_WEIGHT >= 0.0f && SC_ASSIST_DROP_WEIGHT >= 0.0f) &&
        (SC_ASSIST_MAX_WEIGHT > 0.0f && SC_ASSIST_MAX_WEIGHT <= 1.0f) &&
        (SC_ASSIST_RISE_PER_S > 0.0f && SC_ASSIST_FALL_PER_S > 0.0f) &&
        (SC_ASSIST_KP2 >= 0.0f && SC_ASSIST_POWER_KP >= 0.0f && SC_ASSIST_POWER_KI >= 0.0f) &&
        (SC_ASSIST_INT_MAX >= 0.0f && SC_ASSIST_INT_MAX <= SC_ASSIST_MAX_DUTY) &&
        (SC_ASSIST_MAX_DUTY > 0.0f && SC_ASSIST_MAX_DUTY <= SC_DISCHARGE_MAX_DUTY) &&
#endif
        (SC_CURRENT_RECOVERY_MARGIN_A > 0.0f) &&
        (SC_CURRENT_RECOVERY_MARGIN_A < SC_INPUT_CURRENT_LIMIT_A) &&
        (SC_OUTPUT_TARGET_VOLTAGE_V > SC_OUTPUT_REGULATION_MARGIN_V) &&
        (SC_OVERVOLTAGE_RECOVERY_MARGIN_V > 0.0f) &&
        (SC_OVERVOLTAGE_RECOVERY_V < SC_OUTPUT_OVERVOLTAGE_V) &&
        (SC_OUTPUT_OVERVOLTAGE_V > SC_OUTPUT_TARGET_VOLTAGE_V) &&
        (SC_OVERVOLTAGE_RECOVERY_DELAY_MS > 0UL) &&
        (SC_INPUT_RECOVERY_DELAY_MS > 0UL) &&
        (SC_FAULT_RESTART_DELAY_MS > 0UL) &&
        (SC_SUPPLY_RECOVERY_DELAY_MS > 0UL) &&
        (SC_INPUT_RECOVERY_MARGIN_V > 0.0f) &&
        (SC_INPUT_MIN_VOLTAGE_V + SC_INPUT_RECOVERY_MARGIN_V <
            SC_INPUT_MAX_VOLTAGE_V - SC_INPUT_RECOVERY_MARGIN_V) &&
        (SC_OUTPUT_TARGET_VOLTAGE_V < SC_ADC_REFERENCE_V *
            (1.0f + SC_OUTPUT_DIVIDER_TOP_OHM / SC_OUTPUT_DIVIDER_BOTTOM_OHM)) &&
        (SC_INPUT_MAX_VOLTAGE_V > SC_INPUT_MIN_VOLTAGE_V) &&
        (SC_PULSE_WINDOW_NS > SC_PWM_DEADTIME_DTG * 1000000000ULL / SC_TIMER_CLOCK_HZ) &&
        (SC_NanosecondsToTicks(SC_PULSE_WINDOW_NS + SC_PULSE_LEAD_NS) <
            SC_TIMER_CLOCK_HZ / SC_ADC_SAMPLE_FREQUENCY_HZ * SC_PULSE_SLOT_DIVIDER) &&
        (worst_increment <= SC_ESTIMATED_PEAK_LIMIT_A) &&
        ((SC_CURRENT_POLARITY == -1.0f) || (SC_CURRENT_POLARITY == 1.0f)) &&
        (SC_OUTPUT_RAMP_V_PER_S > 0.0f);
}

static void SC_PreparePulseTimers(void)
{
    uint32_t lead_ticks = SC_NanosecondsToTicks(SC_PULSE_LEAD_NS);
    uint32_t window_ticks = SC_NanosecondsToTicks(SC_PULSE_WINDOW_NS);
    CLEAR_BIT(TIM1->BDTR, TIM_BDTR_MOE);
    CLEAR_BIT(TIM8->BDTR, TIM_BDTR_MOE);
    TIM1->CCER = 0UL;
    TIM8->CCER = 0UL;
    TIM1->CR1 = TIM_CR1_ARPE | TIM_CR1_OPM;
    TIM8->CR1 = TIM_CR1_ARPE | TIM_CR1_OPM;
#if SC_HARDWARE_PWM_ENABLE != 0
    TIM1->CR1 = TIM_CR1_ARPE;
    TIM8->CR1 = TIM_CR1_ARPE;
#endif
    TIM1->CR2 = 0UL;
    TIM8->CR2 = 0UL;
    TIM1->SMCR = 0UL;
    TIM8->SMCR = 0UL;
    TIM1->PSC = 0UL;
    TIM8->PSC = 0UL;
    TIM1->ARR = lead_ticks + window_ticks - 1UL;
    TIM8->ARR = TIM1->ARR;
    TIM1->CCR1 = lead_ticks;
    TIM8->CCR1 = lead_ticks - SC_NanosecondsToTicks(SC_OUTPUT_LOW_LEAD_NS);
#if SC_HARDWARE_PWM_ENABLE != 0
    TIM1->ARR = SC_POWER_PWM_PERIOD_TICKS - 1UL;
    TIM8->ARR = TIM1->ARR;
    /* No PWM before the first nonzero request; both physical outputs low. */
    TIM1->CCR1 = SC_POWER_PWM_PERIOD_TICKS + 1UL;
    TIM8->CCR1 = TIM1->CCR1;
    g_supercap_status.pwm_frequency_hz = SC_POWER_PWM_FREQUENCY_HZ;
#endif
    TIM1->CCMR1 = TIM_OCMODE_PWM2 | TIM_CCMR1_OC1PE;
    TIM8->CCMR1 = TIM_OCMODE_PWM1 | TIM_CCMR1_OC1PE;
    TIM1->EGR = TIM_EGR_UG;
    TIM8->EGR = TIM_EGR_UG;
    TIM1->SR = 0UL;
    TIM8->SR = 0UL;
    TIM1->CNT = 0UL;
    TIM8->CNT = 0UL;
    TIM1->CR2 = TIM_TRGO_ENABLE;
    TIM8->SMCR = TIM_TS_ITR0 | TIM_SLAVEMODE_TRIGGER;
#if SC_HARDWARE_PWM_ENABLE != 0
    /* Opposite OC reference on TIM8 plus both complementary outputs yields
     * Q3+Q5 during the charge vector and Q4+Q6 during transfer. */
    TIM1->CCMR1 = TIM_OCMODE_PWM2 | TIM_CCMR1_OC1PE;
    TIM8->CCMR1 = TIM_OCMODE_PWM1 | TIM_CCMR1_OC1PE;
#endif
}

static void SC_EnableBootstrap(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    if ((g_supercap_fault == SC_FAULT_NONE) &&
        (adc_overvoltage_pending == 0UL) && (adc_switch_off_pending == 0UL) &&
        (SC_ReadEnableSwitch() != 0UL))
    {
        GPIOB->BSRR = SD_Pin;
        TIM1->CCMR1 = TIM_OCMODE_FORCED_INACTIVE;
        TIM8->CCMR1 = TIM_OCMODE_FORCED_INACTIVE;
        TIM1->CCER = TIM_CCER_CC1NE;
        TIM8->CCER = TIM_CCER_CC1NE;
        SET_BIT(TIM1->BDTR, TIM_BDTR_MOE);
        SET_BIT(TIM8->BDTR, TIM_BDTR_MOE);
        SC_ReleaseShutdown();
    }
    SC_LeaveCritical(previous_mask);
}

static void SC_EnablePulseOutputs(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    GPIOB->BSRR = SD_Pin;
    SC_PreparePulseTimers();
    if ((g_supercap_fault == SC_FAULT_NONE) &&
        (adc_overvoltage_pending == 0UL) && (adc_switch_off_pending == 0UL) &&
        (SC_ReadEnableSwitch() != 0UL))
    {
        TIM1->CCER = TIM_CCER_CC1E | TIM_CCER_CC1NE;
        TIM8->CCER = TIM_CCER_CC1E | TIM_CCER_CC1NE;
#if SC_HARDWARE_PWM_ENABLE == 0
        SET_BIT(TIM1->BDTR, TIM_BDTR_MOE);
        SET_BIT(TIM8->BDTR, TIM_BDTR_MOE);
#endif
        SC_ReleaseShutdown();
    }
    SC_LeaveCritical(previous_mask);
}

static void SC_UpdateSwitch(void)
{
    uint32_t raw_switch = SC_ReadEnableSwitch();
    g_supercap_status.switch_raw = raw_switch;
    if (raw_switch == 0UL)
    {
        resume_calibration = 0UL;
    }
    if (raw_switch != switch_previous)
    {
        switch_previous = raw_switch;
        switch_ticks = 0UL;
        if (raw_switch == 0UL)
        {
            switch_stable = 0UL;
        }
    }
    else if (switch_ticks < SC_SWITCH_DEBOUNCE_MS)
    {
        switch_ticks++;
    }
    else
    {
        switch_stable = raw_switch;
        if (raw_switch == 0UL)
        {
            switch_off_seen = 1UL;
        }
    }
    g_supercap_status.switch_enabled = switch_stable;
    g_supercap_status.sd_high = ((GPIOB->ODR & SD_Pin) != 0UL) ? 1UL : 0UL;
}

static uint32_t SC_InputInrushActive(void)
{
    return (g_supercap_status.state == SC_STATE_POWER_WAIT) &&
        ((uint32_t)(HAL_GetTick() - power_enable_ms) < SC_INPUT_INRUSH_IGNORE_MS);
}

static inline void SC_RequestCurrentPause(void)
{
    if (current_pause_active == 0UL)
    {
        g_supercap_status.current_limit_events++;
        g_supercap_status.current_limit_last_filtered_a = g_supercap_status.input_a;
    }
    current_pause_active = 1UL;
    current_pause_last_ms = HAL_GetTick();
    pulse_request = 0UL;
    pulse_accumulator = 0UL;
#if SC_HARDWARE_PWM_ENABLE != 0
    /* Unlike OPM, continuous timers cannot be left repeating during pause. */
    SC_StopHardwarePWM();
#endif
    g_supercap_status.current_pause_active = 1UL;
    g_supercap_status.current_limited = 1UL;
    g_supercap_status.pulse_fraction = 0.0f;
}

static uint32_t SC_UpdateCurrentPause(float average_input_a)
{
    uint32_t previous_mask = SC_EnterCritical();
#if SC_BENCH_VOLTAGE_ONLY_TEST == 0
    if ((calibrated != 0UL) &&
        (g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) && (SC_InputInrushActive() == 0UL))
    {
        if (average_input_a >= SC_INPUT_CURRENT_LIMIT_A)
        {
            if (current_pause_active == 0UL)
            {
                g_supercap_status.current_limit_average_events++;
            }
            if (sustained_overcurrent_ticks < SC_SUSTAINED_OVERCURRENT_TICKS)
            {
                sustained_overcurrent_ticks++;
            }
            SC_RequestCurrentPause();
        }
        else
        {
            sustained_overcurrent_ticks = 0UL;
        }
        g_supercap_status.sustained_overcurrent_ticks = sustained_overcurrent_ticks;
        if ((current_pause_active != 0UL) &&
            ((uint32_t)(HAL_GetTick() - current_pause_last_ms) >= SC_OVERCURRENT_PAUSE_MS) &&
            (average_input_a <= SC_INPUT_CURRENT_LIMIT_A - SC_CURRENT_RECOVERY_MARGIN_A))
        {
            current_pause_active = 0UL;
            controller.previous_input_a = average_input_a;
        }
    }
    else
#else
    (void)average_input_a;
#endif
    {
        current_pause_active = 0UL;
        sustained_overcurrent_ticks = 0UL;
        g_supercap_status.sustained_overcurrent_ticks = 0UL;
    }
    const uint32_t pause_active = current_pause_active;
    g_supercap_status.current_pause_active = pause_active;
    SC_LeaveCritical(previous_mask);
    if (pause_active != 0UL)
    {
        pulse_request = 0UL;
        pulse_accumulator = 0UL;
        if ((g_supercap_status.state == SC_STATE_RUNNING) && (controller.initialized != 0UL))
        {
            const uint32_t applied_events = g_supercap_status.current_limit_raw_events;
            if (applied_events > current_pause_applied_raw_events)
            {
                const uint32_t new_events = applied_events - current_pause_applied_raw_events;
                current_pause_applied_raw_events = applied_events;
                float next_fraction = controller.pulse_fraction -
                    SC_CURRENT_PAUSE_DUTY_BACKOFF * (float)new_events;
                const float maximum_duty = (float)SC_POWER_PWM_MAX_DUTY_PERMILLE / 1000.0f;
                if (next_fraction < SC_CONTROLLER_FRACTION_MIN)
                {
                    next_fraction = SC_CONTROLLER_FRACTION_MIN;
                }
                if (next_fraction > maximum_duty)
                {
                    next_fraction = maximum_duty;
                }
                controller.pulse_fraction = next_fraction;
            }
            g_supercap_status.reference_v = controller.reference_v;
            g_supercap_status.current_target_a = controller.current_target_a;
        }
        else
        {
            SC_ControllerReset(&controller, measurement.output_v);
            controller.peak_margin_a = SC_CURRENT_PEAK_MARGIN_RATIO * controller.current_target_a;
            current_pause_applied_raw_events = g_supercap_status.current_limit_raw_events;
            g_supercap_status.discharge_v_per_s = 0.0f;
            g_supercap_status.discharge_duty = 0.0f;
            g_supercap_status.current_target_a = 0.0f;
        }
        g_supercap_status.ramp_v_per_s = 0.0f;
        g_supercap_status.discharge_v_per_s = 0.0f;
        g_supercap_status.discharge_duty = 0.0f;
        controller.current_limited = 1UL;
        g_supercap_status.current_limited = 1UL;
        g_supercap_status.pulse_fraction = 0.0f;
    }
    return 0UL;
}

static uint32_t SC_CheckReverseCurrent(float average_input_a)
{
#if SC_BENCH_VOLTAGE_ONLY_TEST == 0
    if ((calibrated != 0UL) &&
        (g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        (SC_InputInrushActive() == 0UL) &&
        (average_input_a <= -SC_REVERSE_CURRENT_TRIP_A))
    {
        if (reverse_current_ticks < SC_REVERSE_CURRENT_CONFIRM_TICKS)
        {
            reverse_current_ticks++;
        }
    }
    else
#else
    (void)average_input_a;
#endif
    {
        reverse_current_ticks = 0UL;
    }
    g_supercap_status.reverse_current_confirm_ticks = reverse_current_ticks;
#if SC_REVERSE_CURRENT_PROTECTION_ENABLE != 0
    if (reverse_current_ticks >= SC_REVERSE_CURRENT_CONFIRM_TICKS)
    {
        SuperCap_EmergencyStop(SC_FAULT_REVERSE_CURRENT);
        return 1UL;
    }
#endif
    return 0UL;
}

static uint32_t SC_AdcEnable(ADC_TypeDef *adc)
{
    uint32_t guard = 20000UL;
    if (LL_ADC_IsEnabled(adc) != 0UL)
    {
        return 1UL;
    }
    if ((adc->CR & (ADC_CR_ADCAL | ADC_CR_JADSTP | ADC_CR_ADSTP |
        ADC_CR_JADSTART | ADC_CR_ADSTART | ADC_CR_ADDIS | ADC_CR_ADEN)) != 0UL)
    {
        return 0UL;
    }
    LL_ADC_Enable(adc);
    while (((adc->ISR & ADC_ISR_ADRDY) == 0UL) && (guard != 0UL))
    {
        guard--;
        if (LL_ADC_IsEnabled(adc) == 0UL)
        {
            LL_ADC_Enable(adc);
        }
    }
    return ((adc->ISR & ADC_ISR_ADRDY) != 0UL) ? 1UL : 0UL;
}

static uint32_t SC_AdcDisable(ADC_TypeDef *adc)
{
    uint32_t guard = 20000UL;
    if (LL_ADC_INJ_IsConversionOngoing(adc) != 0UL)
    {
        /* Wait for any in-flight injected sequence to finish before JADSTP.
         * This also satisfies errata 2.5.5 (do not issue JADSTP exactly when
         * the injected data becomes available). The longest paired sequence is
         * 4 ranks * 60 ADC cycles = 960 CPU cycles at 42.5/170 MHz. */
        uint32_t start = DWT->CYCCNT;
        while ((uint32_t)(DWT->CYCCNT - start) < 2000UL)
        {
        }
        LL_ADC_INJ_StopConversion(adc);
        while ((LL_ADC_INJ_IsConversionOngoing(adc) != 0UL) && (guard != 0UL))
        {
            guard--;
        }
        if (LL_ADC_INJ_IsConversionOngoing(adc) != 0UL)
        {
            return 0UL;
        }
        guard = 20000UL;
    }
    if (LL_ADC_REG_IsConversionOngoing(adc) != 0UL)
    {
        LL_ADC_REG_StopConversion(adc);
        while ((LL_ADC_REG_IsConversionOngoing(adc) != 0UL) && (guard != 0UL))
        {
            guard--;
        }
        if (LL_ADC_REG_IsConversionOngoing(adc) != 0UL)
        {
            return 0UL;
        }
        guard = 20000UL;
    }
    if (LL_ADC_IsEnabled(adc) != 0UL)
    {
        if (LL_ADC_IsDisableOngoing(adc) == 0UL)
        {
            LL_ADC_Disable(adc);
        }
        while ((LL_ADC_IsEnabled(adc) != 0UL) && (guard != 0UL))
        {
            guard--;
        }
        if (LL_ADC_IsEnabled(adc) != 0UL)
        {
            return 0UL;
        }
    }
    adc->ISR = ADC_ISR_JEOS | ADC_ISR_JEOC | ADC_ISR_JQOVF | ADC_ISR_EOS |
        ADC_ISR_EOC | ADC_ISR_OVR | ADC_ISR_EOSMP | ADC_ISR_ADRDY;
    return 1UL;
}

static void SC_ResetAdcWindow(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    adc_window_samples = 0UL;
    adc_window_sum_current = 0UL;
    adc_window_sum_output = 0UL;
    adc_window_sum_input = 0UL;
    adc_window_min_current = SC_ADC_FULL_SCALE;
    adc_window_max_current = 0UL;
    SC_LeaveCritical(previous_mask);
}

static uint32_t SC_StopInjectedSampling(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    uint32_t ok = 1UL;
    CLEAR_BIT(TIM6->CR1, TIM_CR1_CEN);
    sampling_started = 0UL;
    CLEAR_BIT(ADC1->IER, ADC_IER_JEOSIE | ADC_IER_JEOCIE | ADC_IER_JQOVFIE | ADC_IER_OVRIE);
    CLEAR_BIT(ADC2->IER, ADC_IER_JEOSIE | ADC_IER_JEOCIE | ADC_IER_JQOVFIE | ADC_IER_OVRIE);
    adc1_injected_ready = 0UL;
    adc2_injected_ready = 0UL;
    adc_gap_valid = 0UL;
    if ((SC_AdcDisable(ADC1) == 0UL) || (SC_AdcDisable(ADC2) == 0UL))
    {
        ok = 0UL;
    }
    ADC1->IER = 0UL;
    ADC2->IER = 0UL;
    SC_ResetAdcWindow();
    SC_LeaveCritical(previous_mask);
    return ok;
}

static uint32_t SC_PrepareVrefSampling(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    if (SC_StopInjectedSampling() == 0UL)
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    if ((SC_AdcDisable(ADC1) == 0UL) || (SC_AdcDisable(ADC2) == 0UL))
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    SET_BIT(ADC12_COMMON->CCR, ADC_CCR_VREFEN);
    CLEAR_BIT(ADC1->CFGR, ADC_CFGR_CONT | ADC_CFGR_DISCEN);
    MODIFY_REG(ADC1->CFGR, ADC_CFGR_EXTSEL | ADC_CFGR_EXTEN, 0UL);
    MODIFY_REG(ADC1->SQR1, ADC_SQR1_L, 0UL);
    LL_ADC_REG_SetSequencerRanks(ADC1, LL_ADC_REG_RANK_1, LL_ADC_CHANNEL_VREFINT);
    LL_ADC_SetChannelSamplingTime(ADC1, LL_ADC_CHANNEL_VREFINT, LL_ADC_SAMPLINGTIME_247CYCLES_5);
    ADC1->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR | ADC_ISR_EOSMP;
    ADC2->ISR = ADC_ISR_JEOS | ADC_ISR_JEOC | ADC_ISR_JQOVF | ADC_ISR_OVR;
    if (SC_AdcEnable(ADC1) == 0UL)
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    vref_discard_samples = 2UL;
    vref_sample_divider = 0UL;
    vref_stable_samples = 0UL;
    SC_LeaveCritical(previous_mask);
    return 1UL;
}

static uint32_t SC_SampleVrefMv(uint32_t *mv)
{
    uint32_t previous_mask = SC_EnterCritical();
    uint32_t start;
    ADC1->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR | ADC_ISR_EOSMP;
    LL_ADC_REG_StartConversion(ADC1);
    start = DWT->CYCCNT;
    while (((ADC1->ISR & ADC_ISR_EOC) == 0UL) &&
           ((uint32_t)(DWT->CYCCNT - start) < 20000UL))
    {
    }
    if ((ADC1->ISR & ADC_ISR_EOC) == 0UL)
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    uint32_t raw = LL_ADC_REG_ReadConversionData12(ADC1);
    if ((raw == 0UL) || (raw >= SC_ADC_FULL_SCALE))
    {
        *mv = 0UL;
        SC_LeaveCritical(previous_mask);
        return 1UL;
    }
    if (vref_discard_samples != 0UL)
    {
        vref_discard_samples--;
        SC_LeaveCritical(previous_mask);
        return 2UL;
    }
    *mv = __LL_ADC_CALC_VREFANALOG_VOLTAGE(raw, LL_ADC_RESOLUTION_12B);
    SC_LeaveCritical(previous_mask);
    return 1UL;
}

static uint32_t SC_StartInjectedSampling(void)
{
    uint32_t previous_mask = SC_EnterCritical();
    if ((SC_AdcDisable(ADC1) == 0UL) || (SC_AdcDisable(ADC2) == 0UL))
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    CLEAR_BIT(TIM6->CR1, TIM_CR1_CEN);
    MODIFY_REG(ADC1->JSQR, ADC_JSQR_JEXTSEL | ADC_JSQR_JEXTEN, ADC_EXTERNALTRIGINJEC_T6_TRGO);
    MODIFY_REG(ADC2->JSQR, ADC_JSQR_JEXTSEL | ADC_JSQR_JEXTEN, ADC_EXTERNALTRIGINJEC_T6_TRGO);
    ADC1->IER = 0UL;
    ADC2->IER = 0UL;
    ADC1->ISR = ADC_ISR_JEOS | ADC_ISR_JEOC | ADC_ISR_JQOVF | ADC_ISR_EOS |
        ADC_ISR_EOC | ADC_ISR_OVR | ADC_ISR_EOSMP | ADC_ISR_ADRDY;
    ADC2->ISR = ADC_ISR_JEOS | ADC_ISR_JEOC | ADC_ISR_JQOVF | ADC_ISR_EOS |
        ADC_ISR_EOC | ADC_ISR_OVR | ADC_ISR_EOSMP | ADC_ISR_ADRDY;
    if ((SC_AdcEnable(ADC1) == 0UL) || (SC_AdcEnable(ADC2) == 0UL))
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    ADC1->IER = ADC_IER_JEOSIE | ADC_IER_JQOVFIE | ADC_IER_OVRIE;
    ADC2->IER = ADC_IER_JQOVFIE | ADC_IER_OVRIE;
    LL_ADC_INJ_StartConversion(ADC2);
    LL_ADC_INJ_StartConversion(ADC1);
    if (((ADC1->CR & ADC_CR_JADSTART) == 0UL) ||
        ((ADC2->CR & ADC_CR_JADSTART) == 0UL))
    {
        SC_LeaveCritical(previous_mask);
        return 0UL;
    }
    adc1_injected_ready = 0UL;
    adc2_injected_ready = 0UL;
    adc_phase_count = 0UL;
    adc_gap_valid = 0UL;
    SC_ResetAdcWindow();
    last_sample_ms = HAL_GetTick();
    sampling_started = 1UL;
    __HAL_RCC_TIM6_CLK_ENABLE();
    TIM6->CR1 = TIM_CR1_ARPE;
    TIM6->CR2 = 0UL;
    TIM6->DIER = 0UL;
    TIM6->PSC = 0UL;
    TIM6->ARR = SC_ADC_PERIOD_TICKS + SC_ADC_PHASE_STEP_TICKS - 1UL;
    TIM6->EGR = TIM_EGR_UG;
    TIM6->SR = 0UL;
    TIM6->CR2 = TIM_TRGO_UPDATE;
    NVIC_ClearPendingIRQ(ADC1_2_IRQn);
    SET_BIT(TIM6->CR1, TIM_CR1_CEN);
    SC_LeaveCritical(previous_mask);
    return 1UL;
}

static void SC_ControlTick(void)
{
    uint32_t samples;
    uint32_t sum_current;
    uint32_t sum_output;
    uint32_t sum_input;
    uint32_t min_current;
    uint32_t max_current;
    {
        uint32_t previous_mask = SC_EnterCritical();
        samples = adc_window_samples;
        sum_current = adc_window_sum_current;
        sum_output = adc_window_sum_output;
        sum_input = adc_window_sum_input;
        min_current = adc_window_min_current;
        max_current = adc_window_max_current;
        adc_window_samples = 0UL;
        adc_window_sum_current = 0UL;
        adc_window_sum_output = 0UL;
        adc_window_sum_input = 0UL;
        adc_window_min_current = SC_ADC_FULL_SCALE;
        adc_window_max_current = 0UL;
        SC_LeaveCritical(previous_mask);
    }
    g_supercap_status.control_tick_count++;
    g_supercap_status.adc_window_samples = samples;
    if (samples != 0UL)
    {
        if ((g_supercap_status.adc_window_min_samples == 0UL) ||
            (samples < g_supercap_status.adc_window_min_samples))
        {
            g_supercap_status.adc_window_min_samples = samples;
        }
        if (samples > g_supercap_status.adc_window_max_samples)
        {
            g_supercap_status.adc_window_max_samples = samples;
        }
    }
    else
    {
        if (sampling_started != 0UL)
        {
            g_supercap_status.adc_empty_windows++;
        }
    }

    SC_UpdateSwitch();
    SC_Measurement current_measurement = measurement;
    if (samples != 0UL)
    {
        const float average_scale = SC_ADC_REFERENCE_V / (float)SC_ADC_FULL_SCALE;
        const float current_scale = SC_ADC_REFERENCE_V / (float)SC_ADC_FULL_SCALE /
            (SC_CURRENT_SHUNT_OHM * SC_CURRENT_AMPLIFIER_GAIN);
        const float avg_current_code = (float)sum_current / (float)samples;
        const float avg_output_code = (float)sum_output / (float)samples;
        const float avg_input_code = (float)sum_input / (float)samples;
        const uint32_t peak_raw = (SC_CURRENT_POLARITY < 0.0f) ? min_current : max_current;
        current_measurement.input_v = avg_input_code * average_scale *
            (1.0f + SC_INPUT_DIVIDER_TOP_OHM / SC_INPUT_DIVIDER_BOTTOM_OHM);
        current_measurement.output_v = avg_output_code * average_scale *
            (1.0f + SC_OUTPUT_DIVIDER_TOP_OHM / SC_OUTPUT_DIVIDER_BOTTOM_OHM);
        current_measurement.input_a = (calibrated == 0UL) ? 0.0f : SC_CURRENT_POLARITY *
            (avg_current_code - g_supercap_status.zero_counts) * current_scale;
        const float current_peak_a = (calibrated == 0UL) ? 0.0f : SC_CURRENT_POLARITY *
            ((float)peak_raw - g_supercap_status.zero_counts) * current_scale;
        g_supercap_status.control_average_a = current_measurement.input_a;
        g_supercap_status.control_peak_a = current_peak_a;
        if (filtered == 0UL)
        {
            measurement = current_measurement;
            filtered = 1UL;
        }
        else
        {
            measurement.input_v += SC_MEASUREMENT_FILTER_ALPHA *
                (current_measurement.input_v - measurement.input_v);
            measurement.output_v += SC_MEASUREMENT_FILTER_ALPHA *
                (current_measurement.output_v - measurement.output_v);
            measurement.input_a += SC_MEASUREMENT_FILTER_ALPHA *
                (current_measurement.input_a - measurement.input_a);
        }
    }
    g_supercap_status.input_v = measurement.input_v;
    g_supercap_status.output_v = measurement.output_v;
    g_supercap_status.input_a = measurement.input_a;

    if (adc_overvoltage_pending != 0UL)
    {
        adc_overvoltage_pending = 0UL;
        SC_BeginOvervoltageRecovery();
        return;
    }
    if (adc_switch_off_pending != 0UL)
    {
        adc_switch_off_pending = 0UL;
        SC_OutputsOff();
        switch_stable = 0UL;
        switch_previous = 0UL;
        switch_ticks = 0UL;
        g_supercap_status.switch_enabled = 0UL;
        if (SC_PowerSequenceActive())
        {
            SC_ControllerReset(&controller, measurement.output_v);
            SC_InvalidateZero();
            switch_off_seen = 0UL;
            g_supercap_status.input_power_loss = 0UL;
            g_supercap_status.fault = SC_FAULT_NONE;
            input_recovery_timer_active = 0UL;
            overvoltage_recovery_timer_active = 0UL;
            g_supercap_status.pulse_fraction = SC_CONTROLLER_FRACTION_MIN;
        }
    }
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    if (SC_ReadEnableSwitch() == 0UL)
    {
        input_voltage_valid = 0UL;
    }
    else if (input_voltage_valid == 0UL)
    {
        previous_input_voltage = current_measurement.input_v;
        input_voltage_valid = 1UL;
    }
    if (g_supercap_status.state == SC_STATE_CALIBRATING)
    {
        SC_CalibrationTick(samples, sum_current, min_current, max_current);
        return;
    }
    g_supercap_status.input_inrush_active = SC_InputInrushActive();
    if (SC_UpdateCurrentPause(current_measurement.input_a) != 0UL)
    {
        return;
    }
    if (SC_CheckReverseCurrent(current_measurement.input_a) != 0UL)
    {
        return;
    }
    if ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        (SC_InputInrushActive() == 0UL) &&
        (SC_ReadEnableSwitch() != 0UL) && (input_voltage_valid != 0UL) &&
        ((previous_input_voltage - current_measurement.input_v) >= SC_INPUT_DROP_THRESHOLD_V))
    {
        SC_BeginInputRecovery(SC_FAULT_INPUT_POWER_LOSS);
        return;
    }
    previous_input_voltage = current_measurement.input_v;
    if ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        (current_measurement.input_v < SC_INPUT_MIN_VOLTAGE_V) &&
        (SC_ReadEnableSwitch() != 0UL))
    {
        SC_BeginInputRecovery(SC_FAULT_INPUT_POWER_LOSS);
        return;
    }
    if ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        (current_measurement.input_v > SC_INPUT_MAX_VOLTAGE_V))
    {
        SC_BeginInputRecovery(SC_FAULT_INPUT_VOLTAGE);
        return;
    }
    if ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0UL) &&
        (SC_ALLOW_DEBUG_POWER == 0))
    {
        SuperCap_EmergencyStop(SC_FAULT_DEBUGGER);
        return;
    }
    state_ticks++;
    switch (g_supercap_status.state)
    {
        case SC_STATE_DIAGNOSTIC:
        {
            uint32_t previous_mask = SC_EnterCritical();
            if (calibrated != 0UL)
            {
                SC_ReleaseShutdown();
            }
            else
            {
                SC_OutputsOff();
            }
            SC_LeaveCritical(previous_mask);
            break;
        }
        case SC_STATE_READY:
            if ((SC_POWER_STAGE_ENABLE != 0) && (calibrated != 0UL) &&
                (sampling_started != 0UL) && (switch_stable != 0UL) && (switch_off_seen != 0UL))
            {
                if ((SC_ALLOW_DEBUG_POWER == 0) &&
                    ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0UL))
                {
                    SuperCap_EmergencyStop(SC_FAULT_DEBUGGER);
                    break;
                }
                if (current_measurement.input_v < SC_INPUT_MIN_VOLTAGE_V)
                {
                    SC_BeginInputRecovery(SC_FAULT_INPUT_POWER_LOSS);
                    break;
                }
                if (current_measurement.input_v > SC_INPUT_MAX_VOLTAGE_V)
                {
                    SC_BeginInputRecovery(SC_FAULT_INPUT_VOLTAGE);
                    break;
                }
                uint32_t previous_mask = SC_EnterCritical();
                if ((g_supercap_fault == SC_FAULT_NONE) &&
                    (adc_overvoltage_pending == 0UL) && (adc_switch_off_pending == 0UL) &&
                    (calibrated != 0UL) && (SC_ReadEnableSwitch() != 0UL))
                {
                    power_enable_ms = HAL_GetTick();
                    g_supercap_status.before_power_a = current_measurement.input_a;
                    GPIOB->BSRR = POWEN_Pin;
                    g_supercap_status.state = SC_STATE_POWER_WAIT;
                    state_ticks = 0UL;
                }
                SC_LeaveCritical(previous_mask);
            }
            break;
        case SC_STATE_POWER_WAIT:
            if ((state_ticks >= SC_POWER_SETTLE_MS) && (SC_InputInrushActive() == 0UL) &&
                ((SC_BENCH_VOLTAGE_ONLY_TEST != 0) ||
                 ((current_pause_active == 0UL) &&
                  (current_measurement.input_a <= SC_INPUT_CURRENT_LIMIT_A - SC_CURRENT_RECOVERY_MARGIN_A))))
            {
                g_supercap_status.before_pwm_a = current_measurement.input_a;
#if SC_REVERSE_CURRENT_PROTECTION_ENABLE && !SC_BENCH_VOLTAGE_ONLY_TEST
                if (current_measurement.input_a <= -SC_REVERSE_CURRENT_TRIP_A)
                {
                    break;
                }
#endif
                g_supercap_status.start_min_a = current_measurement.input_a;
                SC_EnableBootstrap();
                if (g_supercap_fault == SC_FAULT_NONE)
                {
                    SC_SetState(SC_STATE_BOOTSTRAP);
                }
            }
            break;
        case SC_STATE_BOOTSTRAP:
            if (state_ticks >= SC_BOOTSTRAP_MS)
            {
                SC_ControllerReset(&controller, measurement.output_v);
                current_pause_applied_raw_events = g_supercap_status.current_limit_raw_events;
                bank_start_v = measurement.output_v;
                input_power_sum = 0.0f;
                g_supercap_status.bank_window_count = 0UL;
                window_start_events = g_supercap_status.current_limit_events;
                window_paused_ms = 0UL;
                window_max_duty_ms = 0UL;
                g_supercap_status.bank_pause_events = 0UL;
                g_supercap_status.bank_paused_ms = 0UL;
                g_supercap_status.bank_max_duty_ms = 0UL;
                g_supercap_status.bank_slope_v_per_s = 0.0f;
                g_supercap_status.bank_net_w = 0.0f;
                g_supercap_status.measured_input_w = 0.0f;
                cooldown_samples = SC_PulseCooldownSamples(SC_INPUT_MAX_VOLTAGE_V);
                SC_EnablePulseOutputs();
                if (g_supercap_fault == SC_FAULT_NONE)
                {
                    SC_SetState(SC_STATE_RUNNING);
                }
            }
            break;
        case SC_STATE_RUNNING:
            input_power_sum += current_measurement.input_v * current_measurement.input_a;
            window_paused_ms += current_pause_active != 0UL;
            window_max_duty_ms += g_supercap_status.pwm_duty_permille >= SC_POWER_PWM_MAX_DUTY_PERMILLE;
            if (state_ticks % SC_BANK_ENERGY_WINDOW_MS == 0UL)
            {
                const float slope = (measurement.output_v - bank_start_v) *
                    (1000.0f / SC_BANK_ENERGY_WINDOW_MS);
                g_supercap_status.bank_slope_v_per_s = slope;
                g_supercap_status.bank_net_w = (0.5f * SC_BANK_CELL_F / SC_BANK_SERIES_COUNT) *
                    (measurement.output_v + bank_start_v) * slope;
                g_supercap_status.measured_input_w = input_power_sum / SC_BANK_ENERGY_WINDOW_MS;
                g_supercap_status.bank_pause_events = g_supercap_status.current_limit_events - window_start_events;
                g_supercap_status.bank_paused_ms = window_paused_ms;
                g_supercap_status.bank_max_duty_ms = window_max_duty_ms;
                window_start_events = g_supercap_status.current_limit_events;
                window_paused_ms = 0UL;
                window_max_duty_ms = 0UL;
                g_supercap_status.bank_window_count++;
                input_power_sum = 0.0f;
                bank_start_v = measurement.output_v;
            }
            if (state_ticks <= SC_START_CAPTURE_MS)
            {
                if ((state_ticks == 1UL) || (current_measurement.input_a < g_supercap_status.start_min_a))
                {
                    g_supercap_status.start_min_a = current_measurement.input_a;
                }
            }
            if (current_pause_active != 0UL)
            {
                g_supercap_status.reference_v = controller.reference_v;
                break;
            }
            SC_ControllerStep(&controller, &measurement, current_measurement.input_a,
                g_supercap_status.control_peak_a);
            g_supercap_status.current_target_a = controller.current_target_a;
            g_supercap_status.ramp_v_per_s = controller.ramp_v_per_s;
            g_supercap_status.discharge_v_per_s = controller.discharge_v_per_s;
            g_supercap_status.discharge_duty = controller.discharge_duty;
            pulse_request = (uint32_t)(controller.pulse_fraction * SC_PULSE_REQUEST_SCALE);
            g_supercap_status.reference_v = controller.reference_v;
            g_supercap_status.pulse_fraction = controller.pulse_fraction;
            g_supercap_status.current_limited = controller.current_limited;
            break;
        case SC_STATE_OVERVOLTAGE_RECOVERY:
            if (measurement.output_v > SC_OVERVOLTAGE_RECOVERY_V)
            {
                overvoltage_recovery_timer_active = 0UL;
            }
            else if (overvoltage_recovery_timer_active == 0UL)
            {
                overvoltage_recovery_below_since_ms = HAL_GetTick();
                overvoltage_recovery_timer_active = 1UL;
            }
            else if ((uint32_t)(HAL_GetTick() - overvoltage_recovery_below_since_ms) >=
                SC_OVERVOLTAGE_RECOVERY_DELAY_MS)
            {
                overvoltage_recovery_timer_active = 0UL;
                if (calibrated == 0UL)
                {
                    SC_BeginCalibration();
                }
                else
                {
                    SC_SetState(SC_STATE_READY);
                }
            }
            break;
        case SC_STATE_INPUT_RECOVERY:
            if ((measurement.input_v < SC_INPUT_MIN_VOLTAGE_V + SC_INPUT_RECOVERY_MARGIN_V) ||
                (measurement.input_v > SC_INPUT_MAX_VOLTAGE_V - SC_INPUT_RECOVERY_MARGIN_V))
            {
                input_recovery_timer_active = 0UL;
            }
            else if (input_recovery_timer_active == 0UL)
            {
                input_recovery_in_range_since_ms = HAL_GetTick();
                input_recovery_timer_active = 1UL;
            }
            else if ((uint32_t)(HAL_GetTick() - input_recovery_in_range_since_ms) >=
                SC_INPUT_RECOVERY_DELAY_MS)
            {
                input_recovery_timer_active = 0UL;
                g_supercap_status.input_power_loss = 0UL;
                g_supercap_status.fault = SC_FAULT_NONE;
                SC_SetState(SC_STATE_READY);
            }
            break;
        default:
            break;
    }
}

static void SC_ResetZeroWindow(void)
{
    zero_sum = 0UL;
    zero_count = 0UL;
    zero_min = SC_ADC_FULL_SCALE;
    zero_max = 0UL;
}

static void SC_InvalidateZero(void)
{
    if ((calibrated != 0UL) || (cal_phase == SC_CAL_PHASE_ZERO_WINDOW) ||
        (vref_stable_samples != 0UL))
    {
        g_supercap_adc_diagnostic.zero_resets++;
    }
    if (calibrated != 0UL)
    {
        switch_off_seen = 0UL;
    }
    if ((GPIOB->ODR & (SD_Pin | POWEN_Pin)) != SD_Pin ||
        ((TIM1->BDTR | TIM8->BDTR) & TIM_BDTR_MOE) != 0UL)
    {
        SC_OutputsOff();
    }
    SC_BeginCalibration();
}

static void SC_BeginCalibration(void)
{
    SC_ResetZeroWindow();
    zero_window_start = 0.0f;
    zero_warmup_windows = 0UL;
    vref_discard_samples = 0UL;
    vref_sample_divider = 0UL;
    vref_stable_samples = 0UL;
    calibrated = 0UL;
    filtered = 0UL;
    g_supercap_adc_diagnostic.zero_valid = 0UL;
    g_supercap_status.zero_counts = 0.0f;
    g_supercap_status.current_limit_threshold_raw = 0UL;
    forward_trip_counts = 0UL;
    g_supercap_adc_diagnostic.calibration_phase = 0UL;
    g_supercap_adc_diagnostic.vref_stable_ms = 0UL;
    g_supercap_adc_diagnostic.zero_window_samples = 0UL;
    cal_phase = SC_CAL_PHASE_VREF_WAIT;
    if (SC_PrepareVrefSampling() == 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_ADC);
        return;
    }
    SC_SetState(SC_STATE_CALIBRATING);
}

static void SC_CalibrationTick(uint32_t samples, uint32_t sum_current_raw,
    uint32_t min_current_raw, uint32_t max_current_raw)
{
    if (cal_phase == SC_CAL_PHASE_VREF_WAIT)
    {
        if ((g_supercap_status.switch_raw != 0UL) && (resume_calibration == 0UL))
        {
            vref_stable_samples = 0UL;
            vref_sample_divider = 0UL;
            g_supercap_adc_diagnostic.vref_stable_ms = 0UL;
            switch_off_seen = 0UL;
            return;
        }
        if (((GPIOB->ODR & POWEN_Pin) != 0UL) ||
            (((GPIOB->ODR & SD_Pin) == 0UL) && (g_supercap_status.state != SC_STATE_DIAGNOSTIC)) ||
            (((TIM1->BDTR | TIM8->BDTR) & TIM_BDTR_MOE) != 0UL))
        {
            SC_OutputsOff();
            vref_stable_samples = 0UL;
            g_supercap_adc_diagnostic.vref_stable_ms = 0UL;
            return;
        }
        vref_sample_divider++;
        if (vref_sample_divider < SC_ZERO_VREF_SAMPLE_MS)
        {
            return;
        }
        vref_sample_divider = 0UL;
        uint32_t vref_mv = 0UL;
        uint32_t result = SC_SampleVrefMv(&vref_mv);
        if (result == 0UL)
        {
            SuperCap_EmergencyStop(SC_FAULT_ADC);
            return;
        }
        if (result == 2UL)
        {
            return;
        }
        g_supercap_adc_diagnostic.idle_vref_mv = vref_mv;
        if ((vref_mv < SC_ZERO_VREF_MIN_MV) || (vref_mv > SC_ZERO_VREF_MAX_MV))
        {
            vref_stable_samples = 0UL;
            g_supercap_adc_diagnostic.vref_stable_ms = 0UL;
            return;
        }
        if ((vref_stable_samples == 0UL) ||
            (vref_mv > zero_vref_anchor_mv + SC_ZERO_VREF_DRIFT_MV) ||
            (vref_mv + SC_ZERO_VREF_DRIFT_MV < zero_vref_anchor_mv))
        {
            zero_vref_anchor_mv = vref_mv;
            vref_stable_samples = 1UL;
        }
        else
        {
            vref_stable_samples++;
        }
        const uint32_t stable_ms = vref_stable_samples * SC_ZERO_VREF_SAMPLE_MS;
        g_supercap_adc_diagnostic.vref_stable_ms = stable_ms;
        if (stable_ms >= SC_ZERO_SETTLE_MS)
        {
            if (SC_StartInjectedSampling() == 0UL)
            {
                SuperCap_EmergencyStop(SC_FAULT_ADC);
                return;
            }
            SC_ResetZeroWindow();
            zero_warmup_windows = SC_ADC_START_DISCARD_WINDOWS;
            g_supercap_adc_diagnostic.calibration_phase = 1UL;
            cal_phase = SC_CAL_PHASE_ZERO_WINDOW;
        }
        return;
    }

    if ((g_supercap_status.switch_raw != 0UL) && (resume_calibration == 0UL))
    {
        SC_ResetZeroWindow();
        zero_window_start = 0.0f;
        zero_warmup_windows = SC_ADC_START_DISCARD_WINDOWS;
        g_supercap_adc_diagnostic.zero_window_samples = 0UL;
        switch_off_seen = 0UL;
        return;
    }
    if (samples == 0UL)
    {
        return;
    }
    if (zero_warmup_windows != 0UL)
    {
        zero_warmup_windows--;
        return;
    }
    const float block_mean = (float)sum_current_raw / (float)samples;
    if (zero_count == 0UL)
    {
        zero_window_start = block_mean;
    }
    else if (fabsf(block_mean - zero_window_start) > (float)SC_ZERO_STEP_COUNTS)
    {
        SC_InvalidateZero();
        return;
    }
    zero_sum += sum_current_raw;
    zero_count += samples;
    if (min_current_raw < zero_min)
    {
        zero_min = min_current_raw;
    }
    if (max_current_raw > zero_max)
    {
        zero_max = max_current_raw;
    }
    g_supercap_adc_diagnostic.zero_window_samples = zero_count;
    if (zero_count < SC_ZERO_CALIBRATION_SAMPLES)
    {
        return;
    }

    const float counts_per_amp = (float)SC_ADC_FULL_SCALE / SC_ADC_REFERENCE_V *
        SC_CURRENT_SHUNT_OHM * SC_CURRENT_AMPLIFIER_GAIN;
    const float zero_counts = (float)zero_sum / (float)zero_count;
    uint32_t zero_failure_flags = 0UL;
#if SC_ZERO_VALIDATE_NOMINAL != 0
    const float zero_v = zero_counts * (float)g_supercap_adc_diagnostic.idle_vref_mv /
        (1000.0f * (float)SC_ADC_FULL_SCALE);
    if (fabsf(zero_v - SC_CURRENT_ZERO_NOMINAL_V) > SC_ZERO_TOLERANCE_V)
    {
        zero_failure_flags |= 1UL;
    }
#endif
    if ((zero_max - zero_min) > SC_ZERO_MAX_SPREAD_COUNTS)
    {
        zero_failure_flags |= 2UL;
    }
    g_supercap_adc_diagnostic.zero_min = zero_min;
    g_supercap_adc_diagnostic.zero_max = zero_max;
    g_supercap_adc_diagnostic.zero_average = (zero_sum + zero_count / 2UL) / zero_count;
    g_supercap_adc_diagnostic.zero_failure_flags = zero_failure_flags;
    if ((zero_failure_flags & 1UL) != 0UL)
    {
        SC_InvalidateZero();
        return;
    }
#if SC_BENCH_VOLTAGE_ONLY_TEST == 0 && SC_ZERO_VALIDATE_SPREAD != 0
    if ((zero_failure_flags & 2UL) != 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_ZERO_CALIBRATION);
        return;
    }
#endif
    const float forward_threshold = zero_counts + SC_CURRENT_POLARITY *
        SC_INPUT_CURRENT_LIMIT_A * counts_per_amp;
    const float reverse_threshold = zero_counts - SC_CURRENT_POLARITY *
        SC_REVERSE_CURRENT_TRIP_A * counts_per_amp;
    if ((forward_threshold <= (float)SC_ADC_RAIL_MARGIN_COUNTS) ||
        (forward_threshold >= (float)(SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS)) ||
        (reverse_threshold <= (float)SC_ADC_RAIL_MARGIN_COUNTS) ||
        (reverse_threshold >= (float)(SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS)))
    {
        SuperCap_EmergencyStop(SC_FAULT_CONFIGURATION);
        return;
    }
    g_supercap_status.zero_counts = zero_counts;
    forward_trip_counts = (uint32_t)forward_threshold +
        ((SC_CURRENT_POLARITY < 0.0f) ? 1UL : 0UL);
    g_supercap_status.current_limit_threshold_raw = forward_trip_counts;
    g_supercap_adc_diagnostic.zero_valid = 1UL;
    g_supercap_adc_diagnostic.zero_updates++;
    SC_ResetZeroWindow();
    g_supercap_adc_diagnostic.zero_window_samples = 0UL;
    resume_calibration = 0UL;
    calibrated = 1UL;
    filtered = 0UL;
    SC_SetState((SC_POWER_STAGE_ENABLE != 0) ? SC_STATE_READY : SC_STATE_DIAGNOSTIC);
}

void SuperCap_ControlTimerISR(void)
{
    uint32_t cycle_start = DWT->CYCCNT;
    if (control_timer_started == 0UL)
    {
        return;
    }
    SC_ControlTick();
    if ((g_supercap_fault == SC_FAULT_NONE) &&
        (g_supercap_status.state == SC_STATE_RUNNING) &&
        (adc_overvoltage_pending == 0UL) && (adc_switch_off_pending == 0UL))
    {
        SC_SchedulePulse();
    }
    const uint32_t elapsed_cycles = DWT->CYCCNT - cycle_start;
    g_supercap_status.last_control_cycles = elapsed_cycles;
    if (elapsed_cycles > g_supercap_status.max_control_cycles)
    {
        g_supercap_status.max_control_cycles = elapsed_cycles;
    }
    if (elapsed_cycles > (SC_TIMER_CLOCK_HZ / SC_CONTROL_FREQUENCY_HZ) * SC_CONTROL_BUDGET_PERCENT / 100UL)
    {
        g_supercap_status.control_over_budget_count++;
    }
}

#if SC_HARDWARE_PWM_ENABLE != 0
static void SC_StopHardwarePWM(void)
{
    CLEAR_BIT(TIM1->BDTR, TIM_BDTR_MOE);
    CLEAR_BIT(TIM8->BDTR, TIM_BDTR_MOE);
    CLEAR_BIT(TIM1->CR1, TIM_CR1_CEN);
    CLEAR_BIT(TIM8->CR1, TIM_CR1_CEN);
    pwm_update_pending = 0UL;
    pwm_pending_window = 0UL;
    g_supercap_status.pwm_duty_permille = 0UL;
    g_supercap_status.pulse_window_ns = 0UL;
}

/* Both MOEs stay clear until the slave has accepted the hardware trigger.
 * Never start TIM8 in software to compensate for a missing trigger. */
static uint32_t SC_StartSynchronizedPWM(uint32_t start)
{
    const uint32_t master_enable = TIM1->BDTR | TIM_BDTR_MOE;
    const uint32_t slave_enable = TIM8->BDTR | TIM_BDTR_MOE;
    const uint32_t deadline = SC_POWER_PWM_PERIOD_TICKS -
        SC_PWM_DEADTIME_DTG - SC_PWM_START_GUARD_TICKS;
    uint32_t polls = 0UL;
    uint32_t reason = 1UL;
    SET_BIT(TIM1->CR1, TIM_CR1_CEN);
    while (polls < SC_PWM_SYNC_POLL_LIMIT)
    {
        ++polls;
        if ((TIM8->CR1 & TIM_CR1_CEN) != 0UL)
        {
            const uint32_t slave = TIM8->CNT;
            const uint32_t master = TIM1->CNT;
            if ((slave >= start) && (slave < deadline) &&
                (master >= start) && (master < deadline) &&
                ((TIM1->SR & TIM_SR_UIF) == 0UL))
            {
                TIM1->BDTR = master_enable;
                TIM8->BDTR = slave_enable;
                reason = 0UL;
            }
            else
            {
                reason = 2UL;
            }
            break;
        }
    }
    g_supercap_status.pwm_sync_polls = polls;
    g_supercap_status.pwm_sync_fault = reason;
    g_supercap_status.pwm_sync_tim1_cnt = TIM1->CNT;
    g_supercap_status.pwm_sync_tim8_cnt = TIM8->CNT;
    return reason == 0UL;
}

static void SC_SchedulePulse(void)
{
    uint32_t window = SC_HardwarePWMWindowTicks(pulse_request);
    uint32_t previous_mask = SC_EnterCritical();
    if ((g_supercap_fault != SC_FAULT_NONE) ||
        (g_supercap_status.state != SC_STATE_RUNNING) ||
        (adc_overvoltage_pending != 0UL) || (adc_switch_off_pending != 0UL) ||
        (current_pause_active != 0UL) || (SC_ReadEnableSwitch() == 0UL) ||
        (window == 0UL))
    {
        SC_StopHardwarePWM();
        SC_LeaveCritical(previous_mask);
        return;
    }
    uint32_t start = SC_POWER_PWM_PERIOD_TICKS - window;
    uint32_t output_start = start;
    uint32_t running = (TIM1->CR1 & TIM_CR1_CEN) != 0UL;
    if (running != ((TIM8->CR1 & TIM_CR1_CEN) != 0UL))
    {
        g_supercap_status.pwm_sync_fault = 3UL;
        g_supercap_status.pwm_sync_tim1_cnt = TIM1->CNT;
        g_supercap_status.pwm_sync_tim8_cnt = TIM8->CNT;
        SuperCap_EmergencyStop(SC_FAULT_TIMING);
        SC_LeaveCritical(previous_mask);
        return;
    }
    if ((running != 0UL) && (TIM1->CCR1 == start) && (TIM8->CCR1 == output_start))
    {
        pwm_update_pending = 0UL;
        SC_LeaveCritical(previous_mask);
        return; /* Hardware repeats PWM even when the ISR has no new duty. */
    }
    if (running != 0UL)
    {
        uint32_t count = TIM1->CNT;
        const uint32_t guard = SC_POWER_PWM_UPDATE_GUARD_TICKS;
        if ((count < guard) || (count >= SC_POWER_PWM_PERIOD_TICKS - guard))
        {
            pwm_pending_window = window;
            pwm_update_pending = 1UL;
            g_supercap_status.pwm_update_deferred++;
            SC_LeaveCritical(previous_mask);
            return;
        }
        /* Preloaded CCRs latch together at the natural overflow. Do not UG
         * a live timer: it could truncate a pulse or desynchronize bridges. */
        TIM1->CCR1 = start;
        TIM8->CCR1 = output_start;
        pwm_update_pending = 0UL;
    }
    else
    {
        SC_StopHardwarePWM();
        pwm_update_pending = 0UL;
        TIM1->CCR1 = start;
        TIM8->CCR1 = output_start;
        TIM1->EGR = TIM_EGR_UG;
        TIM8->EGR = TIM_EGR_UG;
        TIM1->CNT = start;
        TIM8->CNT = output_start;
        TIM1->SR = 0UL;
        TIM8->SR = 0UL;
        if (SC_StartSynchronizedPWM(start) == 0UL)
        {
            SuperCap_EmergencyStop(SC_FAULT_TIMING);
            SC_LeaveCritical(previous_mask);
            return;
        }
        g_supercap_status.pulse_count++;
    }
    g_supercap_status.pwm_update_count++;
    g_supercap_status.pwm_duty_permille = window * 1000UL / SC_POWER_PWM_PERIOD_TICKS;
    g_supercap_status.pulse_window_ns = (uint32_t)(window *
        (1000000000.0f / (float)SC_TIMER_CLOCK_HZ));
    SC_LeaveCritical(previous_mask);
}

/* Called from the 100 kHz ADC ISR only when the 1 kHz control tick had to
 * defer a CCR update because TIM1 was too close to the update boundary.
 * Because TIM7 and TIM1 run at an exact 100:1 ratio, retrying only at the
 * next 1 ms tick could otherwise keep failing at the same PWM phase forever.
 * This path uses no floating point and only writes the two preloaded CCRs. */
static void SC_ApplyPendingPwm(void)
{
    if (pwm_update_pending == 0UL)
    {
        return;
    }
    if ((g_supercap_fault != SC_FAULT_NONE) ||
        (g_supercap_status.state != SC_STATE_RUNNING) ||
        (current_pause_active != 0UL) || (SC_ReadEnableSwitch() == 0UL) ||
        (adc_switch_off_pending != 0UL) || (adc_overvoltage_pending != 0UL))
    {
        pwm_update_pending = 0UL;
        return;
    }
    if ((TIM1->CR1 & TIM_CR1_CEN) == 0UL || (TIM8->CR1 & TIM_CR1_CEN) == 0UL)
    {
        pwm_update_pending = 0UL;
        return;
    }
    const uint32_t count = TIM1->CNT;
    const uint32_t guard = SC_POWER_PWM_UPDATE_GUARD_TICKS;
    if ((count < guard) || (count >= SC_POWER_PWM_PERIOD_TICKS - guard))
    {
        return;
    }
    const uint32_t window = pwm_pending_window;
    const uint32_t start = SC_POWER_PWM_PERIOD_TICKS - window;
    TIM1->CCR1 = start;
    TIM8->CCR1 = start;
    pwm_update_pending = 0UL;
    g_supercap_status.pwm_update_count++;
    g_supercap_status.pwm_duty_permille = window * 1000UL / SC_POWER_PWM_PERIOD_TICKS;
    g_supercap_status.pulse_window_ns = (window * 100UL) / 17UL;
}
#else
static void SC_SchedulePulse(void)
{
    if (remaining_cooldown != 0UL)
    {
        remaining_cooldown--;
        return;
    }
    if ((pulse_request == 0UL) || (current_pause_active != 0UL))
    {
        pulse_accumulator = 0UL;
        pulse_busy_samples = 0UL;
        return;
    }
#if SC_PULSE_SLOT_DIVIDER > 1
    if (pulse_slot_phase < (SC_PULSE_SLOT_DIVIDER - 1UL))
    {
        pulse_slot_phase++;
        return;
    }
    pulse_slot_phase = 0UL;
#endif
    SC_PulsePlan plan = SC_PlanPulse(pulse_request);
    pulse_accumulator += plan.density_request;
    if (pulse_accumulator < SC_PULSE_ACCUMULATOR_THRESHOLD)
    {
        return;
    }
    pulse_accumulator -= SC_PULSE_ACCUMULATOR_THRESHOLD;
    if (((TIM1->CR1 | TIM8->CR1) & TIM_CR1_CEN) != 0UL)
    {
#if SC_LOAD_CAPABLE_PULSES != 0
        /* A long control-tick ISR may shift a software trigger into the next
         * ADC slot. Never reprogram an active timer; skip the occupied slot. */
        g_supercap_status.pulse_busy_skips++;
        pulse_busy_samples++;
        if (pulse_busy_samples <= SC_PULSE_BUSY_SKIP_SAMPLES)
        {
            return;
        }
#endif
        SuperCap_EmergencyStop(SC_FAULT_TIMING);
        return;
    }
    pulse_busy_samples = 0UL;
    uint32_t previous_mask = SC_EnterCritical();
    if ((g_supercap_fault == SC_FAULT_NONE) && (g_supercap_status.state == SC_STATE_RUNNING) &&
        (current_pause_active == 0UL) &&
        (SC_ReadEnableSwitch() != 0UL))
    {
#if SC_LOAD_CAPABLE_PULSES != 0
        /* Both timers are stopped. Latch matching preload values before TRGO
         * starts the next pair; Q4/Q6 remain off for passive rectification. */
        uint32_t start_ticks = TIM1->ARR + 1UL - plan.window_ticks;
        if (TIM1->CCR1 != start_ticks)
        {
            TIM1->CCR1 = start_ticks;
            TIM8->CCR1 = start_ticks - SC_NanosecondsToTicks(SC_OUTPUT_LOW_LEAD_NS);
            TIM1->EGR = TIM_EGR_UG;
            TIM8->EGR = TIM_EGR_UG;
            TIM1->CNT = 0UL;
            TIM8->CNT = 0UL;
            TIM1->SR = 0UL;
            TIM8->SR = 0UL;
        }
#endif
        SET_BIT(TIM1->CR1, TIM_CR1_CEN);
        remaining_cooldown = cooldown_samples;
        g_supercap_status.pulse_count++;
        g_supercap_status.pulse_window_ns = (uint32_t)(plan.window_ticks *
            (1000000000.0f / (float)SC_TIMER_CLOCK_HZ));
    }
    SC_LeaveCritical(previous_mask);
}

static void SC_ApplyPendingPwm(void)
{
    pwm_update_pending = 0UL;
}
#endif

uint32_t SuperCap_ADCInterrupt(void)
{
    const uint32_t cycle_start = DWT->CYCCNT;
    if (adc_gap_valid != 0UL)
    {
        const uint32_t gap = cycle_start - last_adc_isr_cycle;
        if (gap > g_supercap_status.adc_max_sample_gap_cycles)
        {
            g_supercap_status.adc_max_sample_gap_cycles = gap;
        }
        if (gap > (SC_ADC_PERIOD_TICKS * 3UL) / 2UL)
        {
            g_supercap_status.adc_sample_gap_events++;
        }
    }
    last_adc_isr_cycle = cycle_start;
    adc_gap_valid = 1UL;
    if (sampling_started == 0UL)
    {
        adc1_injected_ready = 0UL;
        adc2_injected_ready = 0UL;
        __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_JEOS | ADC_FLAG_JEOC | ADC_FLAG_JQOVF | ADC_FLAG_OVR);
        __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_JEOS | ADC_FLAG_JEOC | ADC_FLAG_JQOVF | ADC_FLAG_OVR);
        return 1UL;
    }
    if (((ADC1->ISR | ADC2->ISR) & (ADC_ISR_JQOVF | ADC_ISR_OVR)) != 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_ADC);
        return 1UL;
    }
    /* ADC1 has 4 injected ranks (240 ADC cycles) and ADC2 has 2 ranks
     * (120 ADC cycles), both triggered by TIM6. ADC1 is always longer, so its
     * JEOS interrupt is used; ADC2's JEOS flag is latched here as well.
     * Only the first rank of each duplicated pair is used (AN5346 workaround). */
    if ((ADC1->ISR & ADC_ISR_JEOS) != 0UL)
    {
        adc1_pending_current = ADC1->JDR1;
        adc1_pending_output = ADC1->JDR3;
        adc1_injected_ready = 1UL;
        __HAL_ADC_CLEAR_FLAG(&hadc1, ADC_FLAG_JEOS | ADC_FLAG_JEOC);
    }
    if ((ADC2->ISR & ADC_ISR_JEOS) != 0UL)
    {
        adc2_pending_input = ADC2->JDR1;
        adc2_injected_ready = 1UL;
        __HAL_ADC_CLEAR_FLAG(&hadc2, ADC_FLAG_JEOS | ADC_FLAG_JEOC);
    }
    if ((adc1_injected_ready == 0UL) || (adc2_injected_ready == 0UL))
    {
        g_supercap_status.adc_sync_partial_events++;
        return 1UL;
    }
    adc1_injected_ready = 0UL;
    adc2_injected_ready = 0UL;
    const uint32_t raw_current = adc1_pending_current;
    const uint32_t raw_output = adc1_pending_output;
    const uint32_t raw_input = adc2_pending_input;
    last_sample_ms = HAL_GetTick();
    g_supercap_status.sample_count++;
    g_supercap_status.adc_input_current = raw_current;
    g_supercap_status.adc_output_voltage = raw_output;
    g_supercap_status.adc_input_voltage = raw_input;
    if (g_supercap_status.state != SC_STATE_CALIBRATING)
    {
        if (((SC_InputInrushActive() == 0UL) &&
             ((raw_current <= SC_ADC_RAIL_MARGIN_COUNTS) ||
              (raw_current >= SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS))) ||
            (raw_input >= SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS))
        {
            SuperCap_EmergencyStop(SC_FAULT_ADC);
            return 1UL;
        }
        if ((raw_output >= output_trip_counts) &&
            (g_supercap_status.state != SC_STATE_OVERVOLTAGE_RECOVERY) &&
            (adc_overvoltage_pending == 0UL))
        {
            adc_overvoltage_pending = 1UL;
            SC_OutputsOff();
        }
    }
    if ((SC_ReadEnableSwitch() == 0UL) &&
        (((GPIOB->ODR & SD_Pin) == 0UL) || SC_PowerSequenceActive()) &&
        (adc_switch_off_pending == 0UL))
    {
        SC_OutputsOff();
        adc_switch_off_pending = 1UL;
    }
#if SC_BENCH_VOLTAGE_ONLY_TEST == 0
    if ((g_supercap_status.state >= SC_STATE_POWER_WAIT) &&
        (g_supercap_status.state <= SC_STATE_RUNNING) &&
        (SC_InputInrushActive() == 0UL) &&
        ((SC_CURRENT_POLARITY < 0.0f) ?
         (raw_current <= forward_trip_counts) : (raw_current >= forward_trip_counts)))
    {
        if (current_pause_active == 0UL)
        {
            g_supercap_status.current_limit_last_raw = raw_current;
            g_supercap_status.current_limit_raw_events++;
        }
        SC_RequestCurrentPause();
    }
#endif
    if (adc_window_samples == 0UL)
    {
        adc_window_min_current = raw_current;
        adc_window_max_current = raw_current;
    }
    else
    {
        if (raw_current < adc_window_min_current)
        {
            adc_window_min_current = raw_current;
        }
        if (raw_current > adc_window_max_current)
        {
            adc_window_max_current = raw_current;
        }
    }
    adc_window_samples++;
    adc_window_sum_current += raw_current;
    adc_window_sum_output += raw_output;
    adc_window_sum_input += raw_input;
#if SC_ADC_PHASE_SWEEP_ENABLE
    if (adc_phase_count == SC_ADC_HALF_SAMPLES - 1UL)
    {
        TIM6->ARR = SC_ADC_PERIOD_TICKS - SC_ADC_PHASE_STEP_TICKS - 1UL;
    }
    else if (adc_phase_count == 2UL * SC_ADC_HALF_SAMPLES - 1UL)
    {
        TIM6->ARR = SC_ADC_PERIOD_TICKS + SC_ADC_PHASE_STEP_TICKS - 1UL;
    }
#endif
    adc_phase_count++;
    if (adc_phase_count >= 2UL * SC_ADC_HALF_SAMPLES)
    {
        adc_phase_count = 0UL;
    }
    if (pwm_update_pending != 0UL)
    {
        SC_ApplyPendingPwm();
    }
    const uint32_t elapsed_cycles = DWT->CYCCNT - cycle_start;
    g_supercap_status.last_isr_cycles = elapsed_cycles;
    if (elapsed_cycles > g_supercap_status.max_isr_cycles)
    {
        g_supercap_status.max_isr_cycles = elapsed_cycles;
    }
    if (elapsed_cycles > (SC_ADC_PERIOD_TICKS - SC_ADC_PHASE_STEP_TICKS) * SC_ISR_BUDGET_PERCENT / 100UL)
    {
        g_supercap_status.isr_over_budget_count++;
#if SC_ISR_OVERRUN_FAULT_ENABLE != 0
        SuperCap_EmergencyStop(SC_FAULT_TIMING);
#endif
    }
    return 1UL;
}

void SuperCap_Init(void)
{
    adc1_injected_ready = 0UL;
    adc2_injected_ready = 0UL;
    SC_OutputsOff();
    SET_BIT(CoreDebug->DEMCR, CoreDebug_DEMCR_TRCENA_Msk);
    DWT->CYCCNT = 0UL;
    SET_BIT(DWT->CTRL, DWT_CTRL_CYCCNTENA_Msk);
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    if (SC_ConfigurationValid() == 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_CONFIGURATION);
        return;
    }
    if (SC_StartCAN() == 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_CONFIGURATION);
        return;
    }
    output_trip_counts = (uint32_t)(SC_OUTPUT_OVERVOLTAGE_V /
        (1.0f + SC_OUTPUT_DIVIDER_TOP_OHM / SC_OUTPUT_DIVIDER_BOTTOM_OHM) /
        SC_ADC_REFERENCE_V * (float)SC_ADC_FULL_SCALE);
    if (output_trip_counts > SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS)
    {
        output_trip_counts = SC_ADC_FULL_SCALE - SC_ADC_RAIL_MARGIN_COUNTS;
    }
    uint32_t internal_output = OPAMP1->CSR & OPAMP_CSR_OPAMPINTEN;
    CLEAR_BIT(OPAMP1->CSR, OPAMP_CSR_OPAMPINTEN);
    HAL_StatusTypeDef opamp_calibration = HAL_OPAMP_SelfCalibrate(&hopamp1);
    MODIFY_REG(OPAMP1->CSR, OPAMP_CSR_OPAMPINTEN, internal_output);
    if ((opamp_calibration != HAL_OK) ||
        (HAL_OPAMP_Start(&hopamp1) != HAL_OK) ||
        (HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) != HAL_OK) ||
        (HAL_ADCEx_Calibration_Start(&hadc2, ADC_SINGLE_ENDED) != HAL_OK))
    {
        SuperCap_EmergencyStop(SC_FAULT_ADC);
        return;
    }
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    if (SC_RunADCDiagnostic() == 0UL)
    {
        SuperCap_EmergencyStop(SC_FAULT_ADC);
        return;
    }
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    SC_PreparePulseTimers();
    __HAL_DBGMCU_UNFREEZE_TIM1();
    __HAL_DBGMCU_UNFREEZE_TIM8();
    __HAL_DBGMCU_UNFREEZE_TIM6();
    SC_BeginCalibration();
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        return;
    }
    __HAL_RCC_TIM7_CLK_ENABLE();
    TIM7->CR1 = 0UL;
    TIM7->PSC = SC_CONTROL_TIMER_PRESCALER;
    TIM7->ARR = SC_CONTROL_TIMER_PERIOD;
    TIM7->EGR = TIM_EGR_UG;
    TIM7->SR = 0UL;
    TIM7->DIER = TIM_DIER_UIE;
    HAL_NVIC_SetPriority(TIM7_IRQn, SC_CONTROL_TIMER_PRIORITY, 0);
    HAL_NVIC_ClearPendingIRQ(TIM7_IRQn);
    HAL_NVIC_EnableIRQ(TIM7_IRQn);
    TIM7->CR1 = TIM_CR1_CEN;
    control_timer_started = 1UL;
}

void SuperCap_SafetyTick(void)
{
    if ((sampling_started != 0UL) &&
        ((uint32_t)(HAL_GetTick() - last_sample_ms) >= SC_SAMPLE_TIMEOUT_MS))
    {
        SuperCap_EmergencyStop(SC_FAULT_SAMPLE_TIMEOUT);
    }
}

void SuperCap_Process(void)
{
    static uint32_t last_telemetry_ms;
    uint32_t now_ms = HAL_GetTick();
    SC_ServiceCAN();
    if (g_supercap_fault != SC_FAULT_NONE)
    {
        if (__HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET)
        {
            supply_good_timer_active = 0UL;
        }
        else if (supply_good_timer_active == 0UL)
        {
            supply_good_since_ms = now_ms;
            supply_good_timer_active = 1UL;
        }
        else if (((uint32_t)(now_ms - fault_since_ms) >= SC_FAULT_RESTART_DELAY_MS) &&
            ((uint32_t)(now_ms - supply_good_since_ms) >= SC_SUPPLY_RECOVERY_DELAY_MS) &&
            ((SC_ALLOW_DEBUG_POWER != 0) ||
             ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) == 0UL)))
        {
            SC_RestartAfterFault();
        }
    }
    if (g_supercap_status.state == SC_STATE_RUNNING)
    {
        HAL_GPIO_WritePin(USER_GPIO_Port, USER_Pin, GPIO_PIN_RESET);
    }
    else
    {
        if (g_supercap_fault != SC_FAULT_NONE)
        {
            uint32_t fault_phase_ms = now_ms % SC_FAULT_LED_CYCLE_MS;
            uint32_t pulse_index = fault_phase_ms / SC_FAULT_LED_SLOT_MS;
            uint32_t led_on = (pulse_index < g_supercap_fault) &&
                ((fault_phase_ms % SC_FAULT_LED_SLOT_MS) < SC_FAULT_LED_ON_MS);
            HAL_GPIO_WritePin(USER_GPIO_Port, USER_Pin,
                led_on ? GPIO_PIN_RESET : GPIO_PIN_SET);
        }
        else
        {
            HAL_GPIO_WritePin(USER_GPIO_Port, USER_Pin,
                ((now_ms / SC_STATUS_LED_BLINK_MS) & 1UL) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        }
    }
    if ((uint32_t)(now_ms - last_telemetry_ms) >= SC_TELEMETRY_INTERVAL_MS)
    {
        SC_Status snapshot;
        snapshot = g_supercap_status;
        last_telemetry_ms = now_ms;
        int length = snprintf(telemetry_buffer, sizeof(telemetry_buffer),
            "SC state=%lu fault=%lu Vin_mV=%ld Vout_mV=%ld Iin_mA=%ld ref_mV=%ld adc=%lu/%lu/%lu zero_x10=%ld pulses=%lu isr=%lu\r\n",
            (unsigned long)snapshot.state, (unsigned long)snapshot.fault,
            (long)(snapshot.input_v * SC_DISPLAY_MILLI_SCALE),
            (long)(snapshot.output_v * SC_DISPLAY_MILLI_SCALE),
            (long)(snapshot.input_a * SC_DISPLAY_MILLI_SCALE),
            (long)(snapshot.reference_v * SC_DISPLAY_MILLI_SCALE),
            (unsigned long)snapshot.adc_input_current, (unsigned long)snapshot.adc_output_voltage,
            (unsigned long)snapshot.adc_input_voltage,
            (long)(snapshot.zero_counts * SC_DISPLAY_ZERO_SCALE),
            (unsigned long)snapshot.pulse_count, (unsigned long)snapshot.max_isr_cycles);
        if ((length > 0) && ((uint32_t)length < sizeof(telemetry_buffer)))
        {
            HAL_UART_Transmit(&huart1, (uint8_t *)telemetry_buffer, (uint16_t)length,
                SC_TELEMETRY_UART_TIMEOUT_MS);
        }
    }
}

void HAL_PWR_PVDCallback(void)
{
    /* PVDO rises on undervoltage and falls on supply recovery. A recovery
     * edge or a stale interrupt must not latch a supply fault. */
    if (__HAL_PWR_GET_FLAG(PWR_FLAG_PVDO) != RESET)
    {
        SuperCap_EmergencyStop(SC_FAULT_SUPPLY);
    }
}
