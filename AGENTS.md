# Super_cap project handoff

Before project work, read [docs/PROJECT_CONTEXT.md](docs/PROJECT_CONTEXT.md), especially its latest hardware snapshot, open issues, and test status. Then inspect the current source, git status, and relevant technical notes; the context file preserves history, not the live hardware state.

Update the context file when work establishes a meaningful design decision, source change, build/test result, CAN capture, or ST-Link/meter/scope reading. Append dated milestones; do not overwrite history. Separate measurements, source-confirmed behavior, hypotheses, and open questions.

The user communicates in Chinese. When they ask to discuss an algorithm, discuss first and do not edit code. The user operates the physical board. Do not change switches, reset the MCU, flash firmware, or control attached hardware unless explicitly asked. ST-Link reads should be observational and use hot-plug; identify any reset/halt side effects before using a different mode. Treat the current battery, capacitor bank, load, driver/MOS health, and supply setup as unknown until reconfirmed.

Use the current README and docs for CAN, CubeMX, VS Code flashing, power-rail review, and bring-up. Preserve unrelated in-progress source changes.
