#ifndef SUPERCAP_CONTROL_H
#define SUPERCAP_CONTROL_H

#include <stdint.h>
#include "supercap_config.h"

#if SC_DISCHARGE_TICKS < 1 || SC_DISCHARGE_TICKS > 100
#error Invalid discharge measurement window
#endif

typedef struct
{
    float input_v;
    float output_v;
    float input_a;
} SC_Measurement;

typedef struct
{
    float reference_v;
    float voltage_integral;
    float previous_input_a;
    float peak_margin_a;
    float current_target_a;
    float ramp_v_per_s;
    float voltage_history[SC_DISCHARGE_TICKS];
    uint32_t history_index;
    uint32_t history_count;
    float discharge_v_per_s;
    float discharge_duty;
    uint32_t initialized;
    float pulse_fraction; /* Normalized total PWM duty request, not a correction above feedforward. */
    uint32_t current_limited;
} SC_Controller;

typedef struct
{
    uint32_t window_ticks; /* Commanded timer window, before deadtime/driver delays. */
    uint32_t density_request; /* Q16 fraction of eligible ADC slots. */
} SC_PulsePlan;

void SC_ControllerReset(SC_Controller *controller, float output_v);
void SC_ControllerStep(SC_Controller *controller, const SC_Measurement *measurement,
    float average_a, float peak_a);
uint32_t SC_PulseCooldownSamples(float input_v);
SC_PulsePlan SC_PlanPulse(uint32_t request);
uint32_t SC_HardwarePWMWindowTicks(uint32_t request);

#endif
