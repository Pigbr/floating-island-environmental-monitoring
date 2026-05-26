# Architecture

A more detailed view of the platform than the top-level README. The same 5-layer split, plus the MQTT topic map and a couple of design notes that didn't fit elsewhere.

## Topic map

All topics live on the same EMQX broker. The convention is `/{device_id}/{kind}/{key}` for everything device-shaped and `/device/{...}` for cross-cutting registry traffic.

| Topic pattern | Direction | Publisher | Subscriber | Purpose |
|---|---|---|---|---|
| `/device/registration` | one-shot | every device on boot | Registry | Self-description JSON |
| `/device/+/status` | retain + LWT | every device | Registry, dashboard | `online` / `offline` heartbeat |
| `/stm32-01/telemetry/pms` | streaming | STM32 M4 | Agent ingester | PM2.5 reading |
| `/stm32-01/telemetry/temperature` | streaming | STM32 M4 | Agent ingester | BME280 temperature |
| `/stm32-01/telemetry/humidity` | streaming | STM32 M4 | Agent ingester | BME280 humidity |
| `/stm32-01/telemetry/pressure` | streaming | STM32 M4 | Agent ingester | BME280 pressure |
| `/stm32-01/telemetry/illuminance` | streaming | STM32 M4 | Agent ingester | BH1750 lux |
| `/stm32-01/telemetry/motion` | (currently disabled) | STM32 M4 | Agent ingester | PIR transitions |
| `/stm32-01/commands/trigger` | RPC-like | Agent | STM32 M4 (rule engine) | Install / delete / update a rule |
| `/pi5-01/commands/inference` | RPC-like | STM32 rule engine | Pi 5 | `{"op":"start","model":"bird_detection"}` |
| `/pi5-01/telemetry/vision_result` | one-shot per cycle | Pi 5 | Agent ingester | `{species: count}` map |
| `/pi5-01/telemetry/cpu_temp` | (planned) | Pi 5 | Agent ingester | SoC temp |
| `/stm32-01/events/audio_trigger` | (planned, post-integration) | STM32 audio CNN | Agent / Pi 5 | Bird-call detected |

The `+`/`#` wildcards used for ingest:

- Agent subscribes to `/+/telemetry/#` to ingest everything
- Registry subscribes to `/device/registration` and `/device/+/status`

## Why a rule engine on the MCU instead of a server-side trigger

The original design routed sensor data to the server, the server evaluated conditions, then the server pushed a command back down. With a flaky home Wi-Fi the round trip added 1–3 seconds and dropped events when the link blipped.

Moving the rule evaluator onto the STM32 means:

- Triggers fire even if the upstream MQTT broker is unreachable (the local action is buffered and re-published when MQTT reconnects).
- End-to-end PIR-to-publish latency drops below ~20 ms locally; the variable part is just the Wi-Fi/TCP round trip to the broker.
- The agent's job becomes "install a rule", which is a single MQTT publish — easy to make idempotent.

The trade-off is that the rule schema has to be expressive enough to cover the useful cases but small enough to fit in 192 KB SRAM. The current schema (`logic AND/NONE`, multiple conditions, one target topic + JSON payload) is the smallest thing that covers all the demo scenarios.

## Why a separate device registry instead of just MongoDB

The agent could query MongoDB directly for the device list, but:

- The registry handles LWT and heartbeat-timeout logic in one place, so the agent doesn't need to know about MQTT bookkeeping.
- The dashboard and any future external client get a stable REST API instead of being coupled to the database schema.
- The registry can later add policy (auth, rate-limit, ACL) without touching the agent.

## Why the LLM tool surface is intentionally small

Five tools, no more. The system prompt forces a strict classification: every prompt is either *"give me information"* (devices / history / chart) or *"do an action"* (direct command vs. conditional rule). Each branch maps to exactly one tool.

This keeps llama3.1-7B reliable. Larger tool surfaces produce confused multi-step plans on small local models. The trade-off is that adding a new capability is two changes (tool function + system-prompt SOP), not one.

## Reproducing the demo

1. Bring up EMQX, MongoDB, and Ollama (Atlas free tier + local Docker + local Ollama is the cheapest path).
2. Flash STM32 M4 with `secrets.h` pointing at your broker.
3. Run `pi5/src/detect_mqtt.py` on the Pi.
4. Start the registry and the agent.
5. Visit `http://localhost:5000`, ask `"目前有哪些設備在線?"` — the agent should call `get_registered_devices` and answer.
6. Ask `"當 PM2.5 大於 30 又有人靠近就叫 Pi5 開始辨識,持續監看"` — the agent should call `setup_stm32_to_pi5_rule` and confirm.
7. Trigger PIR + dust source, watch the Pi 5 fire up, watch the result come back, then ask `"幫我畫過去 6 小時的辨識結果"`.
