#include "supercap_control.h"
#include "supercap_config.h"
#include <math.h>

static float SC_Clamp(float value, float minimum, float maximum)
{
    if (value < minimum)
    {
        return minimum;
    }
    if (value > maximum)
    {
        return maximum;
    }
    return value;
}

#if SC_ASSIST_ENABLED
static float SC_BankEnergy(float voltage)
{
    return (0.5f * SC_BANK_CELL_F / SC_BANK_SERIES_COUNT) * voltage * voltage;
}

static void SC_ResetAssist(SC_Assist *assist, float output_v, SC_AssistState state)
{
    assist->state = state;
    assist->ticks = 0UL;
    assist->blocks = 0UL;
    assist->index = 0UL;
    assist->block_sum = 0.0f;
    assist->power_sum = 0.0f;
    assist->last_v = output_v;
    assist->fast_w = 0.0f;
    assist->slow_w = 0.0f;
    assist->load_w = 0.0f;
    assist->target_w = 0.0f;
    assist->scheduled_weight = 0.0f;
    assist->weight = 0.0f;
    assist->integral = 0.0f;
    assist->correction = 0.0f;
    assist->preview = 0.0f;
    assist->current_ceiling = 0.0f;
    assist->voltage_request = 0.0f;
}

static void SC_ObserveEnergy(SC_Assist *assist, float output_v, float power_w)
{
    const float block_s = SC_ASSIST_PERIOD_MS * 0.001f;
    const float terminal_j = SC_BankEnergy(output_v);
    const float available_w = SC_ASSIST_EFFICIENCY * power_w;
    const float prediction = assist->energy_j + (available_w - assist->load_w) * block_s;
    const float corrected = prediction + SC_ASSIST_OBSERVER_ALPHA * (terminal_j - prediction);
    assist->energy_j = SC_Clamp(corrected, 0.0f, assist->energy_j + available_w * block_s);

    const uint32_t index = assist->index;
    const uint32_t fast_blocks = SC_ASSIST_FAST_MS / SC_ASSIST_PERIOD_MS;
    const uint32_t fast_index = (index + SC_ASSIST_BLOCKS - fast_blocks) % SC_ASSIST_BLOCKS;
    if (assist->blocks >= fast_blocks)
    {
        assist->fast_w = (terminal_j - assist->energy_history[fast_index]) *
            (1000.0f / SC_ASSIST_FAST_MS);
    }
    if (assist->blocks == SC_ASSIST_BLOCKS)
    {
        assist->slow_w = (terminal_j - assist->energy_history[index]) *
            (1000.0f / SC_ASSIST_SLOW_MS);
        assist->power_sum -= assist->power_history[index];
    }
    assist->power_sum += available_w;
    assist->power_history[index] = available_w;
    assist->energy_history[index] = terminal_j;
    assist->index = (index + 1UL) % SC_ASSIST_BLOCKS;
    assist->last_v = output_v;
    if (assist->blocks < SC_ASSIST_BLOCKS)
    {
        assist->blocks++;
        return;
    }
    const float load = assist->power_sum / SC_ASSIST_BLOCKS - assist->slow_w;
    if (load < -SC_ASSIST_POWER_TOL_W)
    {
        SC_ResetAssist(assist, output_v, SC_ASSIST_UNCERTAIN);
        return;
    }
    assist->load_w += SC_ASSIST_LOAD_ALPHA * (SC_Clamp(load, 0.0f,
        SC_INPUT_MAX_VOLTAGE_V * SC_INPUT_CURRENT_LIMIT_A) - assist->load_w);
    const float full_j = SC_BankEnergy(SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V);
    const float gap_j = SC_Clamp(full_j - assist->energy_j, 0.0f, full_j);
    const float drain_w = SC_Clamp(-assist->fast_w, 0.0f,
        SC_Clamp(-assist->slow_w, 0.0f, SC_ASSIST_DEFICIT_W));
    assist->state = drain_w > SC_ASSIST_POWER_TOL_W ? SC_ASSIST_DRAINING : SC_ASSIST_TRACKING;
    assist->target_w = (assist->load_w + gap_j / SC_ASSIST_RECOVERY_S) / SC_ASSIST_EFFICIENCY;
    assist->scheduled_weight = SC_Clamp(SC_ASSIST_BASE_WEIGHT +
        SC_ASSIST_ENERGY_WEIGHT * gap_j / full_j +
        SC_ASSIST_DROP_WEIGHT * drain_w / SC_ASSIST_DEFICIT_W, 0.0f, SC_ASSIST_MAX_WEIGHT);
}

static float SC_AssistCorrection(SC_Controller *controller, const SC_Measurement *measurement,
    float average_a, float peak_a, float voltage_error, float duty_room)
{
    SC_Assist *assist = &controller->assist;
    const float terminal = measurement->output_v;
    const float target = SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V;
    const float step_s = 1.0f / SC_CONTROL_FREQUENCY_HZ;
    const float ripple = peak_a - average_a;
    const float room_a = controller->current_target_a - average_a;
    if (terminal < SC_ASSIST_MIN_V)
    {
        SC_ResetAssist(assist, terminal, SC_ASSIST_WARMUP);
        assist->energy_j = SC_BankEnergy(terminal);
        return 0.0f;
    }
    if (terminal >= target || average_a < 0.0f ||
        peak_a >= SC_INPUT_CURRENT_LIMIT_A || ripple >= SC_ASSIST_RIPPLE_A ||
        measurement->input_v < SC_INPUT_MIN_VOLTAGE_V || measurement->input_v > SC_INPUT_MAX_VOLTAGE_V ||
        fabsf(terminal - assist->last_v) > SC_ASSIST_STEP_V)
    {
        SC_ResetAssist(assist, terminal, terminal >= target ? SC_ASSIST_CV : SC_ASSIST_UNCERTAIN);
        return 0.0f;
    }
    const float measured_w = measurement->input_v * average_a;
    assist->block_sum += measured_w;
    if (++assist->ticks == SC_ASSIST_PERIOD_MS)
    {
        SC_ObserveEnergy(assist, terminal, assist->block_sum / SC_ASSIST_PERIOD_MS);
        assist->block_sum = 0.0f;
        assist->ticks = 0UL;
    }
    if (assist->scheduled_weight == 0.0f || room_a <= 0.0f || voltage_error <= 0.0f)
    {
        assist->weight = 0.0f;
        assist->integral = 0.0f;
        return 0.0f;
    }
    const float confidence = SC_Clamp(1.0f - ripple / SC_ASSIST_RIPPLE_A, 0.0f, 1.0f);
    const float taper = SC_Clamp((target - terminal) / SC_ASSIST_CV_BAND_V, 0.0f, 1.0f) *
        SC_Clamp(room_a / SC_RAMP_CURRENT_BAND_A, 0.0f, 1.0f);
    const float desired = assist->scheduled_weight * confidence;
    assist->weight += SC_Clamp(desired - assist->weight, -SC_ASSIST_FALL_PER_S * step_s,
        SC_ASSIST_RISE_PER_S * step_s);
    const float request_w = SC_Clamp(assist->target_w, 0.0f,
        measurement->input_v * controller->current_target_a);
    const float error_w = request_w - measured_w;
    const float proportional = SC_ASSIST_POWER_KP * error_w;
    const float square = SC_ASSIST_KP2 * voltage_error * voltage_error;
    const float candidate = SC_Clamp(assist->integral + SC_ASSIST_POWER_KI * step_s * error_w,
        0.0f, SC_ASSIST_INT_MAX);
    const float limit = SC_Clamp(duty_room, 0.0f, SC_ASSIST_MAX_DUTY);
    const float blended = (1.0f - assist->weight) * square +
        assist->weight * (proportional + candidate);
    if (error_w < 0.0f || blended <= limit)
    {
        assist->integral = candidate;
    }
    return taper * SC_Clamp(blended, 0.0f, limit);
}
#endif

void SC_ControllerReset(SC_Controller *controller, float output_v)
{
#if SC_ASSIST_ENABLED
    SC_ResetAssist(&controller->assist, output_v, SC_ASSIST_WARMUP);
    controller->assist.energy_j = SC_BankEnergy(output_v);
#endif
    controller->reference_v = SC_Clamp(output_v, SC_CONTROLLER_OUTPUT_MIN_V,
        SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V);
    controller->voltage_integral = SC_VOLTAGE_INTEGRAL_INITIAL;
    controller->previous_input_a = 0.0f;
    controller->peak_margin_a = 0.0f;
    controller->current_target_a = SC_INPUT_CURRENT_LIMIT_A - SC_CURRENT_HEADROOM_A;
    controller->ramp_v_per_s = 0.0f;
    controller->initialized = 0UL;
    controller->history_index = 0UL;
    controller->history_count = 0UL;
    controller->discharge_v_per_s = 0.0f;
    controller->discharge_duty = 0.0f;
    controller->pulse_fraction = SC_CONTROLLER_FRACTION_MIN;
    controller->current_limited = 0UL;
}

#if SC_BENCH_VOLTAGE_ONLY_TEST == 0 && !SC_ASSIST_APPLIED
static void SC_UpdateDischarge(SC_Controller *controller, float output_v, float current_error)
{
    const uint32_t index = controller->history_index;
    controller->discharge_duty = 0.0f;
    if (controller->history_count < SC_DISCHARGE_TICKS)
    {
        controller->history_count++;
    }
    else
    {
        const uint32_t previous = (index == 0UL) ? SC_DISCHARGE_TICKS - 1UL : index - 1UL;
        const float drop = controller->voltage_history[index] - output_v;
        controller->discharge_v_per_s = drop > 0.0f ?
            drop * ((float)SC_CONTROL_FREQUENCY_HZ / SC_DISCHARGE_TICKS) : 0.0f;
        if ((output_v < controller->reference_v) &&
            (output_v < controller->voltage_history[previous]) && (current_error > 0.0f))
        {
            const float speed = controller->discharge_v_per_s - SC_DISCHARGE_DEADBAND_V_PER_S;
            controller->discharge_duty = SC_Clamp(speed * SC_DISCHARGE_LEAD_MS *
                0.001f * SC_VOLTAGE_KP, 0.0f, SC_DISCHARGE_MAX_DUTY) *
                SC_Clamp(current_error / SC_RAMP_CURRENT_BAND_A, 0.0f, 1.0f);
        }
    }
    controller->voltage_history[index] = output_v;
    controller->history_index = (index + 1UL) % SC_DISCHARGE_TICKS;
}
#endif

void SC_ControllerStep(SC_Controller *controller, const SC_Measurement *measurement,
    float average_a, float peak_a)
{
    const float step_s = 1.0f / (float)SC_CONTROL_FREQUENCY_HZ;
#if SC_BENCH_VOLTAGE_ONLY_TEST != 0
    (void)average_a;
    (void)peak_a;
    const float output_target = SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V;
    float voltage_error;
    float candidate_integral;
    float voltage_request;

    controller->current_limited = 0UL;
    if (measurement->output_v >= controller->reference_v - SC_RAMP_TRACKING_WINDOW_V)
    {
        controller->reference_v = SC_Clamp(controller->reference_v +
            SC_OUTPUT_RAMP_V_PER_S * step_s, SC_CONTROLLER_OUTPUT_MIN_V, output_target);
    }
    voltage_error = controller->reference_v - measurement->output_v;
    candidate_integral = SC_Clamp(controller->voltage_integral +
        SC_VOLTAGE_KI_PER_S * voltage_error * step_s, SC_CONTROLLER_FRACTION_MIN,
        SC_TEST_PULSE_FRACTION_LIMIT);
    voltage_request = SC_Clamp(SC_VOLTAGE_KP * voltage_error + candidate_integral,
        SC_CONTROLLER_FRACTION_MIN, SC_TEST_PULSE_FRACTION_LIMIT);
    controller->voltage_integral = candidate_integral;
    controller->pulse_fraction = voltage_request;
    return;
#else
    const float output_target = SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V;
    const float maximum_duty = (float)SC_POWER_PWM_MAX_DUTY_PERMILLE / 1000.0f;
    const float input_v = SC_Clamp(measurement->input_v, SC_INPUT_MIN_VOLTAGE_V,
        SC_INPUT_MAX_VOLTAGE_V);
    const float output_v = measurement->output_v;
    const float low_scale = SC_LOW_VOLTAGE_RAMP_RATIO + (1.0f - SC_LOW_VOLTAGE_RAMP_RATIO) *
        SC_Clamp(output_v / input_v, 0.0f, 1.0f);
    const float boost = SC_Clamp((output_v - SC_BOOST_RAMP_START_V) /
        (SC_BOOST_RAMP_FULL_V - SC_BOOST_RAMP_START_V), 0.0f, 1.0f) *
        SC_Clamp((output_target - output_v) / SC_BOOST_RAMP_TAPER_V, 0.0f, 1.0f);
    const float base_target = SC_INPUT_CURRENT_LIMIT_A - SC_CURRENT_HEADROOM_A;
    const float measured_ripple = SC_Clamp(peak_a - average_a, 0.0f, base_target);
    const float ripple = SC_Clamp(measured_ripple, 0.0f,
        base_target * SC_CURRENT_PEAK_MARGIN_RATIO);
    controller->peak_margin_a = SC_Clamp(controller->peak_margin_a -
        SC_CURRENT_PEAK_RELEASE_A_PER_S * step_s, ripple, base_target);
    const float old_target = base_target - controller->peak_margin_a;
    const float low_voltage_weight = SC_Clamp(
        (SC_LOW_VOLTAGE_PEAK_FADE_START_V - output_v) / SC_LOW_VOLTAGE_PEAK_FADE_BAND_V,
        0.0f, 1.0f);
    const float soft_target = SC_Clamp(
        SC_LOW_VOLTAGE_PEAK_LIMIT_A - measured_ripple, 0.0f, base_target);
    controller->current_target_a = (1.0f - low_voltage_weight) * old_target +
        low_voltage_weight * soft_target;
    const float current_error = controller->current_target_a - average_a;

    controller->ramp_v_per_s = 0.0f;
    if ((controller->reference_v < output_target) &&
        (output_v >= controller->reference_v - SC_RAMP_TRACKING_WINDOW_V))
    {
        float ramp = SC_OUTPUT_RAMP_V_PER_S * low_scale +
            (SC_BOOST_RAMP_MAX_V_PER_S - SC_OUTPUT_RAMP_V_PER_S) * boost;
        const float band = SC_Clamp(SC_RAMP_CURRENT_BAND_A, 0.0f, base_target);
        controller->ramp_v_per_s = ramp * SC_Clamp(current_error / band, 0.0f, 1.0f);
        controller->reference_v = SC_Clamp(controller->reference_v +
            controller->ramp_v_per_s * step_s, SC_CONTROLLER_OUTPUT_MIN_V, output_target);
    }

    if (controller->initialized == 0UL)
    {
        controller->previous_input_a = average_a;
        controller->pulse_fraction = SC_Clamp(output_v / (input_v + output_v),
            SC_CONTROLLER_FRACTION_MIN, maximum_duty);
        controller->initialized = 1UL;
    }
    const float delta = SC_CURRENT_KI_PER_S * step_s * current_error -
        SC_CURRENT_KP * (average_a - controller->previous_input_a);
    controller->previous_input_a = average_a;
    const float current_request = SC_Clamp(controller->pulse_fraction +
        SC_Clamp(delta, -SC_CURRENT_DUTY_FALL_PER_S * step_s,
            SC_CURRENT_DUTY_RISE_PER_S * low_scale * step_s), 0.0f, maximum_duty);

    const float feedforward = SC_Clamp(controller->reference_v /
        (input_v + controller->reference_v), 0.0f, maximum_duty);
    const float voltage_error = controller->reference_v - output_v;
    const float correction_limit = SC_Clamp(
        (float)SC_POWER_PWM_MAX_CORRECTION_PERMILLE / 1000.0f, 0.0f, maximum_duty - feedforward);
    const float candidate = SC_Clamp(controller->voltage_integral +
        SC_VOLTAGE_KI_PER_S * voltage_error * step_s, -feedforward, correction_limit);
    const float voltage_base = feedforward + SC_VOLTAGE_KP * voltage_error;
#if SC_ASSIST_ENABLED
    SC_Assist *assist = &controller->assist;
    const float room = current_request - (voltage_base + candidate);
    assist->correction = SC_AssistCorrection(controller, measurement, average_a, peak_a,
        voltage_error, room);
    const float preview_base = voltage_base + assist->correction;
    const float preview_integral = (preview_base + candidate <= current_request ||
        voltage_error < 0.0f) ? candidate : controller->voltage_integral;
    assist->current_ceiling = current_request;
    assist->voltage_request = SC_Clamp(preview_base + preview_integral, 0.0f, maximum_duty);
    assist->preview = SC_Clamp(assist->voltage_request, 0.0f, current_request);
#endif
#if SC_ASSIST_APPLIED
    const float base_duty = preview_base;
#else
    SC_UpdateDischarge(controller, output_v, average_a >= 0.0f ? current_error : 0.0f);
    const float base_duty = voltage_base + controller->discharge_duty;
#endif
    if ((base_duty + candidate <= current_request) || (voltage_error < 0.0f))
    {
        controller->voltage_integral = candidate;
    }
    const float voltage_request = SC_Clamp(base_duty + controller->voltage_integral,
        0.0f, maximum_duty);
    controller->current_limited = ((current_error <= 0.0f) ||
        (voltage_request > current_request)) ? 1UL : 0UL;
    controller->pulse_fraction = SC_Clamp(voltage_request, 0.0f, current_request);
    if (peak_a >= SC_INPUT_CURRENT_LIMIT_A || average_a >= SC_INPUT_CURRENT_LIMIT_A)
    {
#if SC_ASSIST_ENABLED
        controller->assist.preview = 0.0f;
#endif
        controller->pulse_fraction = 0.0f;
        controller->current_limited = 1UL;
    }
#endif
}

uint32_t SC_PulseCooldownSamples(float input_v)
{
#if SC_LOAD_CAPABLE_PULSES != 0
    /* Loaded operation can carry inductor current into the next pulse.
     * Rectification remains passive; do not impose the old DCM wait. */
    (void)input_v;
    return 0UL;
#else
    const float pulse_s = (float)(SC_PULSE_WINDOW_NS + SC_DRIVER_UNCERTAINTY_NS) * 1.0e-9f;
    const float demag_s = input_v * pulse_s / SC_DEMAG_MIN_V * SC_DEMAG_TIME_MARGIN;
    const float interval_s = demag_s + (float)SC_PULSE_QUIET_US * 1.0e-6f;
    return (uint32_t)(interval_s * (float)SC_ADC_SAMPLE_FREQUENCY_HZ) + 1UL;
#endif
}

SC_PulsePlan SC_PlanPulse(uint32_t request)
{
    const uint32_t maximum_ticks = (uint32_t)(SC_PULSE_WINDOW_NS *
        (uint64_t)SC_TIMER_CLOCK_HZ / 1000000000ULL);
    SC_PulsePlan plan = {maximum_ticks, request};
    if (request > SC_PULSE_ACCUMULATOR_THRESHOLD)
    {
        request = SC_PULSE_ACCUMULATOR_THRESHOLD;
        plan.density_request = request;
    }
#if SC_LOAD_CAPABLE_PULSES != 0
    const uint32_t minimum_ticks = (uint32_t)(SC_PULSE_MIN_WINDOW_NS *
        (uint64_t)SC_TIMER_CLOCK_HZ / 1000000000ULL);
    uint32_t scaled_window = request * maximum_ticks;
    plan.window_ticks = scaled_window / SC_PULSE_ACCUMULATOR_THRESHOLD;
    if (plan.window_ticks < minimum_ticks)
    {
        plan.window_ticks = minimum_ticks;
        plan.density_request = scaled_window / minimum_ticks;
    }
    else
    {
        plan.density_request = SC_PULSE_ACCUMULATOR_THRESHOLD;
    }
#endif
    return plan;
}

uint32_t SC_HardwarePWMWindowTicks(uint32_t request)
{
#if SC_HARDWARE_PWM_ENABLE != 0
    if (request == 0UL)
    {
        return 0UL;
    }
    if (request > SC_PULSE_ACCUMULATOR_THRESHOLD)
    {
        request = SC_PULSE_ACCUMULATOR_THRESHOLD;
    }
    float maximum_duty = (float)SC_POWER_PWM_MAX_DUTY_PERMILLE / 1000.0f;
    float duty = (float)request / (float)SC_PULSE_ACCUMULATOR_THRESHOLD;
    if (duty > maximum_duty)
    {
        duty = maximum_duty;
    }
    uint32_t window = (uint32_t)(duty * (float)SC_POWER_PWM_PERIOD_TICKS + 0.5f);
    uint32_t minimum_ticks = (uint32_t)(SC_POWER_PWM_MIN_WINDOW_NS *
        (uint64_t)SC_TIMER_CLOCK_HZ / 1000000000ULL);
    return (window >= minimum_ticks) ? window : 0UL;
#else
    (void)request;
    return 0UL;
#endif
}
