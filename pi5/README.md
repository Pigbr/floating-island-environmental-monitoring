# Pi 5 + Hailo-8 Bird Detection Node

A passive worker. The Raspberry Pi 5 sits idle until the STM32 rule engine publishes a `start` command, then it spins up a GStreamer pipeline that runs YOLO on the Hailo-8 NPU for 30 seconds, deduplicates detections by tracker id, and publishes a single `vision_result` summary back to MQTT.

Target classes and the detection threshold are read at startup from the same `--labels-json` file that the Hailo SDK already consumes for its internal label map, so you only configure them in one place. Two example label files are included:

| File | Classes | Threshold | Matching model |
|---|---|---|---|
| `labels_3nc.json` | `Anatidae` (雁鴨科), `Aedea cinerea` (蒼鷺), `Turtle` (龜) | 0.4 | `yolov8n_3nc.hef` |
| `labels.json` | `Platalea_minor` (黑面琵鷺), `Tringa_totanus` (紅腳鷸) | 0.7 | `yolov8n.hef` / `yolov8s_2nc.hef` |

To swap models, just change the `--hef` and `--labels-json` flags on the command line; no source edits.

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
# ... install hailort, hailo-tappas, hailo-apps-infra
# Follow Hailo's official guide for your hardware.

# python deps (in the same venv Hailo set up, or a fresh one)
pip install -r requirements.txt

# fill in secrets
cp ../.env.example ../.env
$EDITOR ../.env       # MQTT_BROKER only — model/labels are CLI flags
```

## Models

`.hef` files are not committed (each is 10–30 MB and they are produced from your training run). Drop your compiled models into `models/` and pass them with `--hef`. To publish models for others to fetch, attach them to a GitHub Release and document the URL here.

## Running

The script inherits its CLI from Hailo's `GStreamerDetectionApp`. Two common patterns:

```bash
# 1. Activate the Hailo SDK environment first (one-time per shell)
cd ~/hailo-apps-infra/
source setup_env.sh
export DISPLAY=:0        # only needed if you want a preview window
cd ~/floating-island-environmental-monitoring/pi5

# 2a. Run with the Raspberry Pi camera as input, 2-class bird model
python src/detect_mqtt.py \
    --input rpi \
    --hef models/yolov8n.hef \
    --labels-json labels.json

# 2b. Run with an RTSP camera as input, 3-class model
#     Replace USER, PASSWORD, CAMERA_IP, PORT with your own.
python src/detect_mqtt.py \
    --input "rtsp://USER:PASSWORD@CAMERA_IP:PORT/axis-media/media.amp" \
    --hef models/yolov8n_3nc.hef \
    --labels-json labels_3nc.json
```

⚠️ Do not commit the real RTSP URL — it contains credentials. Put it in a shell history file or a private launch script, never in this repo.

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
