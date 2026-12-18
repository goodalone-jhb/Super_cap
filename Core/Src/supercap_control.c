#include "supercap_control.h"
#include "supercap_config.h"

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

void SC_ControllerReset(SC_Controller *controller, float output_v)
{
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

#if SC_BENCH_VOLTAGE_ONLY_TEST == 0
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
    const float ripple = SC_Clamp(peak_a - average_a, 0.0f,
        base_target * SC_CURRENT_PEAK_MARGIN_RATIO);
    controller->peak_margin_a = SC_Clamp(controller->peak_margin_a -
        SC_CURRENT_PEAK_RELEASE_A_PER_S * step_s, ripple, base_target);
    controller->current_target_a = base_target - controller->peak_margin_a;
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
    SC_UpdateDischarge(controller, output_v, average_a >= 0.0f ? current_error : 0.0f);
    const float base_duty = feedforward + SC_VOLTAGE_KP * voltage_error +
        controller->discharge_duty;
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
