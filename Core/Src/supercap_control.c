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
    controller->current_integral = SC_CURRENT_INTEGRAL_INITIAL;
    controller->pulse_fraction = SC_CONTROLLER_FRACTION_MIN;
    controller->current_limited = 0UL;
}

void SC_ControllerStep(SC_Controller *controller, const SC_Measurement *measurement)
{
    const float step_s = 1.0f / (float)SC_CONTROL_FREQUENCY_HZ;
#if SC_BENCH_VOLTAGE_ONLY_TEST != 0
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
    if ((measurement->output_v >= output_target) ||
        (measurement->output_v > controller->reference_v + SC_REFERENCE_HYSTERESIS_V))
    {
        voltage_request = SC_CONTROLLER_FRACTION_MIN;
    }
    controller->voltage_integral = candidate_integral;
    controller->pulse_fraction = voltage_request;
    return;
#else
    const float current_target = SC_INPUT_CURRENT_LIMIT_A - SC_CURRENT_HEADROOM_A;
    const float output_target = SC_OUTPUT_TARGET_VOLTAGE_V - SC_OUTPUT_REGULATION_MARGIN_V;
    const float current_error = current_target - measurement->input_a;
    float voltage_error;
    float candidate_integral;
    float voltage_request;
    float current_request;

    controller->current_limited = (measurement->input_a >= current_target) ? 1UL : 0UL;
    if ((controller->current_limited == 0UL) &&
        (measurement->output_v >= controller->reference_v - SC_RAMP_TRACKING_WINDOW_V))
    {
        controller->reference_v = SC_Clamp(controller->reference_v +
            SC_OUTPUT_RAMP_V_PER_S * step_s, SC_CONTROLLER_OUTPUT_MIN_V, output_target);
    }

    controller->current_integral = SC_Clamp(controller->current_integral +
        SC_CURRENT_KI_PER_S * current_error * step_s,
        SC_CONTROLLER_FRACTION_MIN, SC_CONTROLLER_FRACTION_MAX);
    current_request = SC_Clamp(controller->current_integral +
        SC_CURRENT_KP * current_error, SC_CONTROLLER_FRACTION_MIN,
        SC_CONTROLLER_FRACTION_MAX);
    voltage_error = controller->reference_v - measurement->output_v;
    candidate_integral = SC_Clamp(controller->voltage_integral +
        SC_VOLTAGE_KI_PER_S * voltage_error * step_s,
        SC_CONTROLLER_FRACTION_MIN, SC_CONTROLLER_FRACTION_MAX);
    voltage_request = SC_Clamp(SC_VOLTAGE_KP * voltage_error + candidate_integral,
        SC_CONTROLLER_FRACTION_MIN, SC_CONTROLLER_FRACTION_MAX);

    if ((voltage_request <= current_request) || (voltage_error < 0.0f))
    {
        controller->voltage_integral = candidate_integral;
    }
    else
    {
        controller->voltage_integral = SC_Clamp(current_request -
            SC_VOLTAGE_KP * voltage_error, SC_CONTROLLER_FRACTION_MIN,
            controller->voltage_integral);
    }

    voltage_request = SC_Clamp(SC_VOLTAGE_KP * voltage_error +
        controller->voltage_integral, SC_CONTROLLER_FRACTION_MIN, current_request);
    if ((measurement->output_v >= output_target) ||
        (measurement->output_v > controller->reference_v + SC_REFERENCE_HYSTERESIS_V) ||
        (measurement->input_a >= SC_INPUT_CURRENT_LIMIT_A))
    {
        voltage_request = SC_CONTROLLER_FRACTION_MIN;
    }
    controller->pulse_fraction = voltage_request;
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

uint32_t SC_HardwarePWMWindowTicks(uint32_t request, float input_v, float output_reference_v)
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
    if ((input_v <= 0.0f) || (output_reference_v <= 0.0f))
    {
        return 0UL;
    }
    /* Four-switch non-inverting buck-boost alternates the Q3+Q5 charge
     * vector and Q4+Q6 transfer vector. Ideal volt-second balance is
     * D=Vout/(Vin+Vout); PI request adds bounded transfer-current margin. */
    float ideal_duty = output_reference_v / (input_v + output_reference_v);
    float correction = (float)request / (float)SC_PULSE_ACCUMULATOR_THRESHOLD *
        ((float)SC_POWER_PWM_MAX_CORRECTION_PERMILLE / 1000.0f);
    float duty = ideal_duty + correction;
    float maximum_duty = (float)SC_POWER_PWM_MAX_DUTY_PERMILLE / 1000.0f;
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
    (void)input_v;
    (void)output_reference_v;
    return 0UL;
#endif
}
