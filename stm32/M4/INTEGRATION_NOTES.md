# M4 Project — Audio + Sensors Integration Notes

This document describes how to **finish** the firmware integration in
STM32CubeIDE after the source-level merge that this commit performs.
Everything in `Core/Src/audio.c` and the modified rule engine compiles
into the existing M4 project, but the build system and the CubeMX
peripheral configuration still need a few clicks to make it run on
hardware.

## What this commit already did

| Layer | Change |
|---|---|
| Sources | Added `Core/Inc/audio.h` and `Core/Src/audio.c` — pulls audio_RTOS's MFCC + X-CUBE-AI pipeline into the M4 project, feeds the result into the rule engine, and publishes `/stm32-01/events/audio_trigger` when confidence > threshold. |
| Sources | Copied `Core/Inc/mel_constants.h` from audio_RTOS. |
| Sources | Copied `X-CUBE-AI/` (network.c, network_data*.c, app_x-cube-ai.c/h) from audio_RTOS. |
| Sources | Copied `CMSIS_DSP/` (FFT + matrix ops) from audio_RTOS. |
| `rule_engine.h` | Added `SRC_AUDIO` to the `RuleSource_t` enum. |
| `rule_engine.c` | Handles `SRC_AUDIO` in `GetStateValue`, `RuleEngine_UpdateState`, and the JSON parser (`"source":"audio_confidence"`). |
| `main.c` | Calls `Audio_Init()` before the scheduler starts and creates `vAudioInference_Task` at priority 3 with 2048-word stack. |
| Build system | **NOT done — see below.** |
| CubeMX `.ioc` | **NOT done — see below.** |

## What you still need to do in CubeIDE

### 1. Add the new source paths to the build

`Project → Properties → C/C++ General → Paths and Symbols`

**Source Locations** (add as folder sources):

- `M4/X-CUBE-AI/App`
- `M4/CMSIS_DSP/Source/TransformFunctions`
- `M4/CMSIS_DSP/Source/MatrixFunctions`
- `M4/CMSIS_DSP/Source/CommonTables`
- `M4/CMSIS_DSP/Source/BasicMathFunctions`
- `M4/CMSIS_DSP/Source/FastMathFunctions`
- `M4/CMSIS_DSP/Source/StatisticsFunctions`
- `M4/CMSIS_DSP/Source/SupportFunctions`
- `M4/CMSIS_DSP/Source/FilteringFunctions`
- `M4/CMSIS_DSP/Source/ComplexMathFunctions`

**Includes** (Tool Settings → MCU GCC Compiler → Include paths):

- `../X-CUBE-AI/App`
- `../CMSIS_DSP/Include`
- `../Middlewares/ST/AI/Inc` (X-CUBE-AI runtime, if not auto-added)

### 2. Pre-define ARM_MATH_CM4

Project Properties → C/C++ Build → Settings → MCU GCC Compiler → Preprocessor → Defined symbols (-D):

- `ARM_MATH_CM4`
- `__FPU_PRESENT=1U`

### 3. Update `.ioc` (open M4.ioc in CubeMX, regenerate, then rebuild)

You'll need to:

a. **Enable I2S2** in *full-duplex master receive* mode
   - Standard: I2S Philips
   - Data and Frame format: 24 bits on 32-bit frame
   - Audio frequency: 16 kHz
   - Clock source: PLL
   - Pins: PB10 (I2S2_CK), PB13 (I2S2_WS), PB14 (I2S2_ext_SD), PB15 (I2S2_SD) — same as the Discovery Board's MEMS mic wiring; double-check with audio_RTOS's `.ioc` if your board layout differs.

b. **Add DMA1 Stream 3 to SPI2_RX**
   - Mode: Circular
   - Direction: Peripheral to Memory
   - Data width: Half-word for both peripheral and memory
   - Priority: High
   - Enable the global interrupt for DMA1 Stream 3 (NVIC tab)

c. **Enable X-CUBE-AI middleware**
   - In CubeMX → Additional Software, tick X-CUBE-AI
   - Application: Application Template
   - Use **System Performance** mode or whatever the audio_RTOS project used
   - Re-import the trained `.tflite` model (or keep the existing `network_data.c` files; if CubeMX regenerates them it will overwrite your copy)

d. **Save + Generate Code**. CubeMX will edit `main.c` — most of the user-code regions are preserved, but **double-check** the `xTaskCreate(vAudioInference_Task...)` and `Audio_Init()` calls remain inside the `USER CODE BEGIN 2` block.

### 4. Memory budget check

STM32F407VG has 192 KB SRAM. Static buffers added by this integration:

| Buffer | Size |
|---|---|
| `i2s_rx_buffer[8000]` (int16_t) | 16 KB |
| `ai_input_buffer[1000]` (float) | 4 KB |
| `cnn_input_image[32][32]` (float) | 4 KB |
| FFT scratch (`fft_buffer`, `fft_output`, `fft_mag`) | ~10 KB |
| X-CUBE-AI activation pool (`pool0`) | ~10–30 KB (model-dependent) |
| Mel + DCT matrices (`mel_constants.h`) | in flash, 0 KB RAM |

Total audio-side RAM: roughly **50 KB**. Plus the M4 baseline (~20 KB
for FreeRTOS heap + task stacks + sensor buffers) is ~70 KB. Should fit
comfortably in 192 KB but watch the linker output. If it tightens up,
move `i2s_rx_buffer` to CCMRAM (`__attribute__((section(".ccmram")))`)
— that 64 KB region is unused by default on the F407.

### 5. USART2 conflict (the one thing that was already resolved)

`audio_RTOS` printed debug to USART2 via `HAL_UART_Transmit`. In M4
USART2 is owned by the ESP8266 driver. The merged `audio.c` uses
`printf()` instead, which goes to the ITM debug port (via the
`_write()` retarget in `main.c`). View it in CubeIDE's SWV ITM Console
during debug sessions.

## After the build succeeds

The expected runtime behaviour:

1. `Audio_Init()` loads the CNN. `MX_X_CUBE_AI_Init()` prints
   `TEMPLATE - initialization` over ITM.
2. `vAudioInference_Task` waits 20 s for the WiFi setup task to grab
   USART2, then starts the I2S DMA.
3. Every ~250 ms (one half-buffer), `Process_Audio_Chunk` runs MFCC.
4. After 32 frames (~4 s), inference fires.
5. The result is pushed into `RuleEngine_UpdateState(SRC_AUDIO, ...)`.
6. If `result > AUDIO_TRIGGER_THRESHOLD` (0.5), MQTT publishes
   `{"confidence":NN}` to `/stm32-01/events/audio_trigger`.
7. The LLM agent can now build rules like
   `audio_confidence > 0.7 AND motion == 1 → trigger Pi5 inference`.

## Pending / known issues

- Not tested on hardware. Verify on the Discovery board with a real
  microphone before claiming the integration is done.
- `network_data_params.c` baked into the X-CUBE-AI copy is for the
  specific `network_new_bird_audio_quantized_int8.tflite` that was
  trained at the time of the original audio_RTOS export. If you retrain
  the model, regenerate the X-CUBE-AI files from CubeMX.
- After the merge is verified, the standalone `stm32/audio_RTOS/`
  directory can be removed from the repo — it's now redundant. Keep it
  for now until you've confirmed the merged build works.
