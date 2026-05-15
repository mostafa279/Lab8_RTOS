# Lab 8 — ATmega168 FreeRTOS Motor Control

## Overview
This Lab 8 project implements a temperature-controlled DC motor using FreeRTOS on an ATmega168 microcontroller.

The application uses:
- LM35 analog temperature sensor on ADC0 / PC0
- An L298P or similar motor driver controlled by PORTB pins
- A push button on PB5 for manual override
- UART serial output for status messages

## Behavior
- `vButtonTask` (priority 2): monitors the button state.
  - Button released (open) enables override mode and forces the motor off.
  - Button pressed returns control to temperature-based motor logic.

- `vTemperatureTask` (priority 1): reads temperature from the LM35.
  - If temperature > 25°C, the motor moves forward.
  - Otherwise, the motor stops.

- `vMotorTask` (priority 1): receives motor commands from a queue and controls the motor outputs.

## Pin mapping
- `PB2` = MOTOR_IN1
- `PB3` = MOTOR_IN2
- `PB5` = Button input (active-low, internal pull-up enabled)
- `PC0` = LM35 temperature sensor input (ADC0)

## Files
- `main.c` — application code and FreeRTOS tasks
- `build.sh` — build script for AVR-GCC and avrdude flashing
- `FreeRTOS-ATmega168/FreeRTOS/` — FreeRTOS source for the ATmega168 target
- `FreeRTOS.h`, `FreeRTOSConfig.h` — RTOS configuration and headers
- `main.hex`, `main.elf` — generated build artifacts
- `simulide/` — simulation files for SimulIDE

## Build instructions
From the `Lab_8` folder, run:

```bash
./build.sh
```

This produces:
- `main.elf`
- `main.hex`

## Flashing
To flash the built firmware with `avrdude`, run:

```bash
./build.sh flash
```

> Note: `build.sh` is configured for `usbasp` and `/dev/ttyACM0`. Update `PROGRAMMER` and `PORT` in `build.sh` if your programmer or serial port differs.

## Clean
Remove build artifacts with:

```bash
./build.sh clean
```

## Notes
- The project targets `ATmega168` at `8 MHz` with `-Os` optimization.
- UART is used for status messages and is protected by a FreeRTOS mutex.
- Motor commands are sent through a FreeRTOS queue to separate sensor/button logic from motor control.
