# Pi 5 + Hailo-8 Bird Detection Node

A passive worker. The Raspberry Pi 5 sits idle until the STM32 rule engine publishes a `start` command, then it spins up a GStreamer pipeline that runs YOLO on the Hailo-8 NPU for 30 seconds, deduplicates detections by tracker id, and publishes a single `vision_result` summary back to MQTT.

Target classes and the detection threshold are read at startup from a JSON file pointed to by the `LABELS_PATH` env var. Two example label files are included:

| File | Classes | Threshold | Matching model |
|---|---|---|---|
| `labels_3nc.json` (default) | `Anatidae` (雁鴨科), `Aedea cinerea` (蒼鷺), `Turtle` (龜) | 0.4 | `yolov8n_3nc.hef` |
| `labels.json` | `Platalea_minor` (黑面琵鷺), `Tringa_totanus` (紅腳鷸) | 0.7 | `yolov11s.hef` / `yolov8s_2nc.hef` |

To swap models, change `HAILO_MODEL_PATH` and `LABELS_PATH` in `.env`. No source edits.

## Hardware / system

- Raspberry Pi 5 + Hailo-8 M.2 NPU
- Camera or RTSP stream as input
- Hailo SDK + drivers installed via apt (not pip); see Hailo's official guide.

## Setup

```bash
# system packages
sudo apt install python3-gi gstreamer1.0-tools gstreamer1.0-plugins-base \
                 gstreamer1.0-plugins-good gstreamer1.0-plugins-bad

# Hailo runtime + python bindings (per Hailo docs)
# ... install hailort, hailo-tappas, etc.

# python deps (in a venv)
python -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt

# fill in secrets
cp ../.env.example ../.env
$EDITOR ../.env       # MQTT_BROKER, PI5_DEVICE_ID, HAILO_MODEL_PATH, ...
```

## Models

`.hef` files are not committed (each is 10–30 MB and they are produced from your training run). Drop your compiled model into `models/` and point `HAILO_MODEL_PATH` in `.env` at it. The default `.env.example` assumes `models/yolov8n_3nc.hef` paired with `labels_3nc.json`.

To publish models for others to fetch, attach them to a GitHub Release on this repo and document the URL here.

## Running

```bash
python src/detect_mqtt.py
```

On startup it:

1. Sets a Last-Will-Testament on `/device/pi5-01/status` so a hard crash leaves an `offline` marker
2. Publishes its self-description to `/device/registration`
3. Subscribes to `/pi5-01/commands/inference`
4. Starts a 30-second heartbeat publisher

After that it blocks on `wake_event` until an inference command arrives.

## MQTT topics it cares about

| Topic | Direction | Payload |
|---|---|---|
| `/device/registration` | publish (one-shot) | Thing-Description-like self-description |
| `/device/pi5-01/status` | publish (retain + LWT) | `{"status": "online"}` / `{"status": "offline"}` |
| `/pi5-01/commands/inference` | subscribe | `{"op": "start", "model": "bird_detection"}` |
| `/pi5-01/telemetry/vision_result` | publish | `{"Platalea_minor": 2, "Tringa_totanus": 1}` |

## Logs

CSV summary per day is written to `./log/YYYY-MM-DD_hailo_summary.csv`. `log/` is git-ignored.
