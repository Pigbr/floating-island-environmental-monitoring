# STM32 Edge Firmware

Two STM32CubeIDE projects, both for the **STM32F407VG Discovery Board** (Cortex-M4F).
Right now they run on separate boards; the next step is to merge them into one image so a single MCU runs both sensors+WiFi+rule engine and the audio CNN concurrently.

| Project | Status | Role |
|---|---|---|
| [`M4/`](./M4/) | working | BME280 + BH1750 + PMS7003 + PIR + ESP8266 WiFi + dynamic Rule Engine |
| [`audio_RTOS/`](./audio_RTOS/) | working (standalone) | I²S microphone + MFCC + X-CUBE-AI TFLite (int8) bird-call CNN |
| merged image | planned | both above + FreeRTOS task isolation, see "Integration plan" below |

## Setup (both projects)

1. Open the project folder in **STM32CubeIDE**.
2. Copy `Core/Inc/secrets.h.example` to `Core/Inc/secrets.h` and fill in:
   - `WIFI_SSID`, `WIFI_PASSWORD`
   - `MQTT_BROKER_IP`, `MQTT_BROKER_PORT`
   The build will fail until `secrets.h` exists. `secrets.h` is in `.gitignore`.
3. Build → flash to the Discovery board.
4. Open a serial monitor on USART2 (115200 8N1) to see status output.

`Debug/` (build artifacts) is git-ignored, so regenerating the project on another machine is normal.

## M4 — Environment + Rule Engine

8 FreeRTOS tasks:

| Task | Priority | What it does |
|---|---|---|
| `vPMS7003_Task` | 1 | Reads PMS7003 PM2.5 via UART, parses the 32-byte frame, validates checksum |
| `vBH1750_Task` | 1 | Reads BH1750 ambient light via I²C |
| `vBME280_Task` | 1 | Reads BME280 temperature / humidity / pressure via I²C |
| `vPIR_Task` | 2 | Wakes on EXTI from the PIR sensor; updates rule-engine state |
| `vHeartbeat_Task` | 2 | Publishes online status to `/device/stm32-env-001/status` every 30 s |
| `vRuleEvaluation_Task` | 3 | Re-evaluates all installed rules whenever a sensor updates |
| `vRuleEngine_Task` | 3 | Receives MQTT JSON config commands (`add` / `delete` / `update` / `clear_all`) and edits the rule list |
| `vWiFi_Setup_Task` | 4 | One-shot: brings up ESP8266 via AT commands, opens TCP, sends the MQTT CONNECT packet with LWT, subscribes to the action topic |

### Rule engine

`rule_engine.c` implements a small condition-action evaluator. Rules are received over MQTT as JSON:

```json
{
  "op": "add",
  "rule_id": 1,
  "enabled": true,
  "logic": "AND",
  "conditions": [
    {"source": "pms",    "operator": ">",  "threshold": 50},
    {"source": "motion", "operator": "==", "threshold": 1}
  ],
  "action": {
    "target_topic": "/pi5-01/commands/inference",
    "payload": {"op": "start", "model": "bird_detection"}
  }
}
```

Supported operations: `add`, `update`, `delete`, `clear_all`. Logic is `AND` for multi-condition rules and `NONE` for single-condition. Sources include `temperature`, `humidity`, `pressure`, `illuminance`, `pms`, `motion`.

When a rule fires, the engine publishes the configured `action.payload` to the configured `action.target_topic`. End-to-end latency from the PIR interrupt to the MQTT publish is measured via the `Latency_Timer_t` and dumped by `Print_Latency_Report()`.

### ESP8266 / MQTT driver

`wifi.c` talks to the ESP8266 with hand-rolled AT commands over USART2 + DMA-to-idle. The MQTT CONNECT / SUBSCRIBE / PUBLISH / PINGREQ packets are built byte-by-byte (MQTT v3.1.1) — no library. A Last-Will-Testament announcing `{"status":"offline"}` is included in the CONNECT packet so the registry can mark this device down without polling.

The ESP8266 UART is shared between tasks via `xESP8266_Mutex`, and AT-command synchronization uses `xAT_Ack_Sem`. The receive path watches for `+IPD,...:{json}` and pushes JSON onto `mqtt_rx_queue` for the rule-engine task to consume.

## audio_RTOS — Acoustic Bird-Call CNN

Standalone project. Real-time inference pipeline:

1. **I²S** master-RX with **DMA double-buffer** captures audio at 16 kHz / 24-bit. The half-complete and complete callbacks notify `AudioProcessTask` via task notifications, so the ISR stays microscopic.
2. For each `HOP_LENGTH = 1000`-sample chunk the task:
   - Applies a Hanning window
   - Zero-pads to 1024 and runs a **CMSIS-DSP** 1024-point real FFT
   - Computes the 513-bin power spectrum
   - Multiplies by a precomputed 40×513 Mel filterbank (`mel_constants.h`)
   - Takes log
   - Multiplies by a 32×40 DCT matrix to get **32 MFCC coefficients**
3. 32 consecutive MFCC vectors are stacked into a 32×32 feature image and fed to a **quantized int8 CNN** via **X-CUBE-AI** (`network_new_bird_audio_quantized_int8.tflite`).
4. Inference output > 0.5 → "bird detected", lights LED4; else lights LED5.

All large buffers (`mel_matrix`, `fft_buffer`, `cnn_input_image`, etc.) are global, not stack-allocated, to keep the FreeRTOS task stack small.

## Integration plan (next step)

The merged firmware needs to run both pipelines on the same chip:

- Audio: I²S + DMA + CMSIS-DSP MFCC + X-CUBE-AI inference (memory- and CPU-heavy)
- Environment: BME280/BH1750/PMS7003 polling, PIR ISR, ESP8266 AT-driver, rule engine, MQTT publish

The rough plan:

1. Reuse the M4 project as the base (it already has WiFi + rule engine + MQTT + sensors).
2. Copy `audio_RTOS`'s `Compute_MFCC_CMSIS`, `Process_Audio_Chunk`, and X-CUBE-AI integration into the M4 project.
3. Add a new FreeRTOS task `vAudioInference_Task` at high priority that consumes I²S DMA half/full notifications and emits a new `SRC_AUDIO_CONFIDENCE` value into the rule engine state.
4. Extend the rule engine `RuleSource_t` enum and JSON parser to accept `"source":"audio_confidence"` (already declared in the WoT TD).
5. When the CNN says "bird" with confidence > threshold, publish to `/stm32-01/events/audio_trigger` so Pi5 can pick it up via the existing rule flow.
6. Audit RAM: the 32×40 + 40×513 + 32×32 float buffers plus FreeRTOS heap + ESP8266 RX buffer must fit in 192 KB SRAM; expect to drop some sensor tasks to lower priority or move large buffers to CCMRAM.
7. Audit DMA channels and timer use — I²S uses DMA1 stream 3, ESP8266 USART uses DMA1 streams as well, check for conflicts in `.ioc`.

When that's done, the `audio_anomaly_detected` event in the Thing Description becomes real and the LLM agent can pair it with vision inference via the same `setup_rule` mechanism.
