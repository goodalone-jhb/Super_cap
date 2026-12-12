#ifndef SUPERCAP_CONTROL_H
#define SUPERCAP_CONTROL_H

#include <stdint.h>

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
    float current_integral;
    float pulse_fraction; /* Normalized total PWM duty request, not a correction above feedforward. */
    uint32_t current_limited;
} SC_Controller;

typedef struct
{
    uint32_t window_ticks; /* Commanded timer window, before deadtime/driver delays. */
    uint32_t density_request; /* Q16 fraction of eligible ADC slots. */
} SC_PulsePlan;

void SC_ControllerReset(SC_Controller *controller, float output_v);
void SC_ControllerStep(SC_Controller *controller, const SC_Measurement *measurement);
uint32_t SC_PulseCooldownSamples(float input_v);
SC_PulsePlan SC_PlanPulse(uint32_t request);
uint32_t SC_HardwarePWMWindowTicks(uint32_t request);

#endif
