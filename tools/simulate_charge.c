#include <math.h>
#include <stdio.h>
#include "supercap_control.h"

static void simulate(float initial_v, float load_w, float bias_a, float bank_ohm,
    unsigned spike_interval_ms)
{
    const float input_v = 11.1f;
    const float capacitance = SC_BANK_CELL_F / SC_BANK_SERIES_COUNT;
    const float conversion_efficiency = 0.90f;
    const float path_ohm = 0.035f;
    const float step_s = 1.0f / SC_CONTROL_FREQUENCY_HZ;
    SC_Measurement measurement = {input_v, initial_v, 0.0f};
    SC_Controller controller;
    SC_ControllerReset(&controller, initial_v);
    float bank_v = initial_v;
    float terminal_v = initial_v;
    float amps = 0.0f;
    float load_sum = 0.0f;
    float end_v = initial_v;
    float max_amps = 0.0f;
    float max_unloaded_v = 0.0f;
    float max_assist = 0.0f;
    unsigned pauses = 0;
    unsigned pause_ms = 0;
    for (unsigned tick = 0; tick < 5000; ++tick)
    {
        const int loaded = tick >= 500 && tick < 3500;
        const float sensed = amps + (loaded ? bias_a : 0.0f);
        const int spike = loaded && spike_interval_ms && tick % spike_interval_ms == 0 && amps > 0;
        const float peak = spike ? SC_INPUT_CURRENT_LIMIT_A : sensed + 0.4f;
        measurement.output_v += SC_MEASUREMENT_FILTER_ALPHA * (terminal_v - measurement.output_v);
        measurement.input_a += SC_MEASUREMENT_FILTER_ALPHA * (sensed - measurement.input_a);
        if (peak >= SC_INPUT_CURRENT_LIMIT_A)
        {
            if (!pause_ms)
            {
                ++pauses;
            }
            pause_ms = SC_OVERCURRENT_PAUSE_MS;
        }
        if (pause_ms)
        {
            SC_ControllerReset(&controller, measurement.output_v);
            controller.peak_margin_a = SC_CURRENT_PEAK_MARGIN_RATIO * controller.current_target_a;
            --pause_ms;
        }
        else
        {
            SC_ControllerStep(&controller, &measurement, sensed, peak);
        }
#if SC_ASSIST_ENABLED
        max_assist = fmaxf(max_assist, controller.assist.correction);
#endif
        const uint32_t ticks = SC_HardwarePWMWindowTicks(
            (uint32_t)(controller.pulse_fraction * SC_PULSE_REQUEST_SCALE));
        const float duty = (float)ticks / SC_POWER_PWM_PERIOD_TICKS;
        const float drive_v = duty * input_v - (1.0f - duty) * terminal_v;
        const float steady_a = duty * fmaxf(0.0f, drive_v) / path_ohm;
        amps = ticks ? amps + 0.65f * (steady_a - amps) : 0.0f;
        const float net_w = conversion_efficiency * amps * input_v - (loaded ? load_w : 0.0f);
        const float bank_a = net_w / terminal_v;
        bank_v += bank_a * step_s / capacitance;
        terminal_v = bank_v + bank_ohm * bank_a;
        max_amps = fmaxf(max_amps, amps);
        if (loaded)
        {
            load_sum += amps;
            end_v = bank_v;
        }
        if (tick >= 3500)
        {
            max_unloaded_v = fmaxf(max_unloaded_v, terminal_v);
        }
    }
    printf("%.1f,%.0f,%.1f,%.3f,%u,%.3f,%.3f,%.3f,%.3f,%u,%.6f\n",
        initial_v, load_w, bias_a, bank_ohm, spike_interval_ms, load_sum / 3000.0f, end_v,
        max_unloaded_v, max_amps, pauses, max_assist);
}

int main(void)
{
    puts("start_V,load_W,bias_A,ESR_ohm,spike_ms,mean_A,end_load_V,unloaded_max_V,peak_A,pauses,assist_max");
    simulate(7.0f, 100.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 100.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 200.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 300.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 200.0f, -6.0f, 0.02f, 0);
    simulate(18.0f, 200.0f, 0.0f, 0.20f, 0);
    simulate(21.8f, 200.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 150.0f, 0.0f, 0.02f, 0);
    simulate(18.0f, 150.0f, 0.0f, 0.02f, 50);
    simulate(18.0f, 150.0f, 0.0f, 0.02f, 100);
    return 0;
}
