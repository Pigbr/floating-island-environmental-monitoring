# LLM IoT Agent

Flask web UI + a LangGraph ReAct agent over local Ollama. The user types a natural-language command (e.g. *"當 PM2.5 大於 50 且有人靠近就叫 Pi5 開始辨識"*) and the agent translates it into the right MQTT publishes / database queries via five tools.

## Tools the LLM has

| Tool | When the LLM picks it | What it does |
|---|---|---|
| `get_registered_devices` | "What devices do we have?" / before any action | `GET /devices` against the registry |
| `query_sensor_history` | "Show me last 6 h of temperature" | Queries MongoDB `telemetry_data` collection, returns latest sample + per-class summary + last 10 rows |
| `generate_sensor_chart` | "Plot the bird counts" | Matplotlib trend chart; PNG saved into `./charts/` |
| `setup_stm32_to_pi5_rule` | "If temperature > 25, start inference" | Builds the rule JSON and publishes to `/stm32-01/commands/trigger` |
| `deploy_mqtt_command` | "Start inference now" (no conditions) | Direct publish to the specified MQTT topic |

The system prompt in `system_prompt.md` enforces a hard split between conditional (rule) and unconditional (direct) commands, and forces the LLM to consult the registry before acting.

## Setup

```bash
# 1. Make sure Ollama is up with the model
ollama pull llama3.1
ollama serve                                   # http://localhost:11434

# 2. Install python deps
pip install -r requirements.txt

# 3. Fill in secrets
cp ../.env.example ../.env
$EDITOR ../.env                                # MQTT_BROKER, MONGO_URI, OLLAMA_*

# 4. Run
python app.py                                  # web UI on http://127.0.0.1:5000
```

`MQTT_BROKER`, `MONGO_URI`, `OLLAMA_MODEL`, and `OLLAMA_BASE_URL` are read from environment variables. Replace the placeholders in `.env` with your own broker, MongoDB cluster, and Ollama endpoint.

## How the chat / ingest loop works

1. `app.py` boots two things: a Flask app on `:5000`, and a paho-mqtt loop in the background subscribed to `/+/telemetry/#`.
2. Every telemetry message gets stored in MongoDB as `{timestamp, device_id, data_point, value}`. This is what `query_sensor_history` reads later.
3. A POST to `/api/chat` runs `agent_executor.invoke(...)`; LangGraph turns the user's prompt into one or more tool calls, then a final natural-language reply.
4. Chat history is kept in memory (single-session) and trimmed to the latest 15 turns plus the system prompt.

## Notes

- Charts live under `./charts/` (a `.gitkeep` is checked in; everything else is git-ignored).
- The LLM is expected to **never** show raw JSON to the user — the system prompt enforces this. If you see JSON in the reply, the model has gone off-script; restart it or try a stricter model.
