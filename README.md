# WoT IoT Platform — End-to-End Edge AI System

Master's thesis project. A 5-layer Web-of-Things platform for wildlife monitoring on a floating-island ecosystem: STM32 edge nodes sense the environment and run a tiny audio CNN; a Raspberry Pi 5 with a Hailo-8 NPU runs YOLO bird detection on demand; an MQTT broker, device registry, and time-series store sit in the middle; and an LLM agent on top accepts natural-language commands and configures the edge rule engine end-to-end.

```
                     +----------------------------+
   Natural language  |  Flask + LangGraph Agent   |   (Layer 5)
       Human <-----> |  Ollama llama3.1, 5 tools  |
                     +-------------+--------------+
                                   |
                          REST    MQTT publish
                                   |
   +-----------------------+   +------------+   +--------------+
   |  Device Registry      |   |  MongoDB   |   |  EMQX Broker |   (Layer 3-4)
   |  FastAPI + LWT + HB   |---|  Atlas     |---|  (Docker)    |
   +-----------------------+   +------------+   +------+-------+
                                                       |
        +----------------------+----------------------+
        |                                             |
   +---------+                                  +-----------+
   | Pi 5    |  YOLOv8/v11 on Hailo-8 NPU       | STM32F4   |  (Layer 1-2)
   | edge AI |  30s cycle, Track-ID dedup       | edge node |
   +---------+                                  +-----------+
                                                 BME280, BH1750
                                                 PMS7003, PIR,
                                                 I2S mic + X-CUBE-AI
                                                 ESP8266 WiFi
                                                 Rule Engine (AND/NONE)
```

## Layers

| Layer | Folder | Role |
|---|---|---|
| Edge devices | [`stm32/`](./stm32/) | STM32F4 + RTOS. Environment + acoustic AI + dynamic rule engine. |
| Edge AI server | [`pi5/`](./pi5/) | Raspberry Pi 5 + Hailo-8 NPU. YOLOv8/v11 bird detection on demand. |
| Broker | [`server/docker/`](./server/docker/) | EMQX MQTT broker via Docker Compose. |
| Device registry | [`server/registry/`](./server/registry/) | FastAPI + MongoDB. WoT-style self-registration, LWT heartbeat, REST API. |
| Application | [`agent/`](./agent/) | Flask web UI + LangGraph ReAct agent over local Ollama. 5 tools wired in. |
| W3C WoT TDs | [`docs/`](./docs/) | Thing Descriptions for both edge devices. |

## End-to-end data flow

1. STM32 boots, connects WiFi via ESP8266, publishes its self-description to `/device/registration`.
2. Sensors keep publishing telemetry to `/stm32-01/telemetry/...`.
3. The agent receives a user prompt, e.g. *"當 PM2.5 大於 50 又有人靠近,就叫 Pi5 開始辨識"*.
4. The LLM picks the `setup_stm32_to_pi5_rule` tool, formats the JSON, publishes to `/stm32-01/commands/trigger`.
5. The STM32 rule engine parses the JSON, installs a rule with `logic=AND` and two conditions.
6. When PIR fires AND PMS reading exceeds 50, the rule engine publishes `{"op":"start","model":"bird_detection"}` to `/pi5-01/commands/inference`.
7. The Pi 5 wakes, runs a 30-second GStreamer + Hailo pipeline, deduplicates detections by track-id, and publishes the result to `/pi5-01/telemetry/vision_result`.
8. The agent's MongoDB ingester records the result. The user can later ask *"show me the recognition history"* and get a chart.

End-to-end latency (PIR interrupt -> rule fires -> MQTT publish) is instrumented in `stm32/M4/Core/Src/rule_engine.c` via `Print_Latency_Report()`.

## Quick start

This repo only contains source code. You still need:

- An MQTT broker (we use [EMQX](https://www.emqx.io/) in Docker — see [`server/docker/docker-compose.yml`](./server/docker/docker-compose.yml))
- A MongoDB database (Atlas free tier is fine)
- A local [Ollama](https://ollama.com/) running `llama3.1`
- Hailo-8 NPU + Hailo SDK on the Pi 5 (system packages, not pip)
- STM32CubeIDE + ESP8266 module + BME280/BH1750/PMS7003/PIR/mic hardware for the edge nodes
- A YOLO model compiled to `.hef` (see [`pi5/README.md`](./pi5/README.md))

Then:

```bash
# 1. clone
git clone https://github.com/Pigbr/floating-island-environmental-monitoring.git
cd floating-island-environmental-monitoring

# 2. fill in your own values
cp .env.example .env
$EDITOR .env          # MongoDB URI, MQTT broker IP, etc.

# 3. start the broker
cd server/docker && docker compose up -d

# 4. run the registry
cd ../registry
pip install -r requirements.txt
python main.py        # listens on :8000

# 5. run the agent
cd ../../agent
pip install -r requirements.txt
python app.py         # web UI on :5000

# 6. for the edge nodes see stm32/README.md and pi5/README.md
```

## Replacing the example values

This repository ships with placeholder values in every example config file. Before running anything, replace the following with **your own** values:

| File | What to change |
|---|---|
| `.env` | `MQTT_BROKER`, `MONGO_URI` (with your own MongoDB user / password / cluster), Ollama URL, Pi5 device id, etc. |
| `stm32/M4/Core/Inc/secrets.h` | Copy from `secrets.h.example`, fill in WiFi SSID/password and broker IP. |
| `server/registry/dashboard.html` | Replace `REPLACE_WITH_YOUR_SERVER_IP` with the registry host. |

Nothing in source code is hard-coded with real credentials. `secrets.h` and `.env` are git-ignored so they will not be committed by accident.

## Status

- [x] Layer 1: STM32 M4 environment node + rule engine — working
- [x] Layer 1: STM32 audio_RTOS standalone — working (in its own STM32CubeIDE project)
- [x] Layer 2: Pi5 + Hailo bird detection — working
- [x] Layer 3-4: Broker, registry, MongoDB ingest — working
- [x] Layer 5: LangGraph agent + 5 tools — working
- [ ] Merge `audio_RTOS` into the same firmware as `M4` so a single STM32 board runs both the sensors + WiFi + rule engine and the audio CNN concurrently — see `stm32/README.md` for the planned design.

## Repo layout

```
.
├── README.md                       # this file
├── .env.example                    # placeholder secrets, copy to .env
├── .gitignore                      # ignores .env, secrets.h, *.hef, Debug/
│
├── docs/
│   ├── architecture.md             # detailed system design + MQTT topic map
│   ├── td-acoustic-edge-sentinel.json
│   └── td-edge-ai-microserver.json
│
├── stm32/
│   ├── README.md
│   ├── M4/                         # CubeIDE project — environment + rule engine
│   └── audio_RTOS/                 # CubeIDE project — acoustic CNN
│
├── pi5/
│   ├── README.md
│   ├── src/detect_mqtt.py
│   ├── requirements.txt
│   └── models/                     # .hef goes here (gitignored; see Releases)
│
├── server/
│   ├── docker/docker-compose.yml   # EMQX broker
│   └── registry/                   # FastAPI device registry
│
└── agent/
    ├── app.py                      # Flask + LangGraph entry point
    ├── iot_agent_tools.py          # 5 LangChain tools
    ├── system_prompt.md            # LLM SOP
    └── templates/index.html        # chat UI
```
