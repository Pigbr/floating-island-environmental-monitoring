# Device Registry

FastAPI service + MongoDB collection that tracks every device known to the platform.

## What it does

- Subscribes to `/device/registration` on the MQTT broker and upserts each device's self-description into MongoDB.
- Subscribes to `/device/+/status` to ingest Last-Will-Testament messages and explicit status updates.
- A 10-second background thread marks devices whose `last_seen` is older than `HEARTBEAT_TIMEOUT_SEC` (60 s by default) as `offline`.
- Exposes a small REST surface so the LLM agent can list devices and so the dashboard can render the current state:
  - `GET /devices` — all devices, optionally filtered by `?status=online`
  - `GET /devices/{id}` — single device
  - `GET /docs` — auto-generated OpenAPI / Swagger UI
  - `GET /dashboard` — static HTML dashboard

## Setup

```bash
pip install -r requirements.txt
cp ../../.env.example ../../.env
$EDITOR ../../.env        # set MQTT_BROKER, MONGO_URI, REGISTRY_PORT
python main.py            # listens on :8000 by default
```

`MONGO_URI` and `MQTT_BROKER` are read from environment variables; nothing is hard-coded in `main.py`. The file `dashboard.html` still contains a placeholder `REPLACE_WITH_YOUR_SERVER_IP` that you need to edit in two places before opening the dashboard in a browser.

## Document shape

Each device entry in MongoDB looks like:

```json
{
  "device_id": "stm32-01",
  "title": "Environmental Guardian Node",
  "role": "hybrid",
  "status": "online",
  "functionality_tags": ["environmental", "security", "edge-logic"],
  "telemetry": { "pms": {...}, "temperature": {...}, ... },
  "commands":  { "trigger_rule": {...} },
  "last_seen": "2026-04-12T13:24:55.812Z"
}
```

Telemetry and command shapes follow the corresponding W3C WoT Thing Descriptions in [`../../docs/`](../../docs/).
