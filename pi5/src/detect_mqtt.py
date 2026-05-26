"""Raspberry Pi 5 + Hailo NPU bird detection node.

The Pi5 is a passive worker: it parks on the MQTT command topic and only
fires up the GStreamer + Hailo inference pipeline when the STM32 rule
engine tells it to (typically because PIR motion + an environmental
condition both hold). Each cycle runs for 30 seconds, deduplicates
detections by track-id, and publishes a single ``vision_result`` summary
back to MQTT.

Online/offline state is reported via MQTT LWT and a 30-second heartbeat
so the device registry can mark this node down without polling.
"""

import argparse
import csv
import json
import os
import threading
import time
from datetime import datetime

import gi  # type: ignore
gi.require_version("Gst", "1.0")
from gi.repository import Gst  # noqa: E402

import paho.mqtt.client as mqtt  # noqa: E402
from dotenv import load_dotenv  # noqa: E402

import hailo  # type: ignore  # noqa: E402
from hailo_apps.hailo_app_python.apps.detection.detection_pipeline import (  # noqa: E402
    GStreamerDetectionApp,
)
from hailo_apps.hailo_app_python.core.common.hailo_logger import get_logger  # noqa: E402
from hailo_apps.hailo_app_python.core.gstreamer.gstreamer_app import (  # noqa: E402
    app_callback_class,
)


# --------------------------------------------------------------------- config
load_dotenv()

MQTT_BROKER = os.environ["MQTT_BROKER"]
MQTT_PORT = int(os.environ.get("MQTT_PORT", 1883))

DEVICE_ID = os.environ.get("PI5_DEVICE_ID", "pi5-01")
TOPIC_INFERENCE_CMD = os.environ.get("PI5_INFERENCE_TOPIC", f"/{DEVICE_ID}/commands/inference")
TOPIC_RESULT = os.environ.get("PI5_RESULT_TOPIC", f"/{DEVICE_ID}/telemetry/vision_result")
TOPIC_STATUS = os.environ.get("PI5_STATUS_TOPIC", f"/device/{DEVICE_ID}/status")

INFERENCE_DURATION_SEC = 30
HEARTBEAT_INTERVAL_SEC = 30

# We want to read the same --labels-json file Hailo's GStreamerDetectionApp
# already consumes from argv (for its internal label map), so we peek at the
# argument list without disturbing the parent parser. The JSON shape is:
#     { "detection_threshold": 0.4, "max_boxes": 100,
#       "labels": ["unlabeled", "ClassA", "ClassB", ...] }
_peek = argparse.ArgumentParser(add_help=False)
_peek.add_argument("--labels-json", default="labels.json")
_args, _ = _peek.parse_known_args()
with open(_args.labels_json, "r", encoding="utf-8") as _f:
    _labels_cfg = json.load(_f)
CONFIDENCE_THRESHOLD = float(_labels_cfg.get("detection_threshold", 0.5))
TARGET_CLASSES = [lbl for lbl in _labels_cfg["labels"] if lbl != "unlabeled"]

LOG_DIR = "./log"
os.makedirs(LOG_DIR, exist_ok=True)
logger = get_logger(__name__)

wake_event = threading.Event()
app_instance: "OneShotGStreamerDetectionApp | None" = None


# ---------------------------------------------------------- inference callback
class UserCallbackData(app_callback_class):
    def __init__(self, mqtt_client_):
        super().__init__()
        self.mqtt_client = mqtt_client_
        date_str = datetime.now().strftime("%Y-%m-%d")
        self.csv_file = os.path.join(LOG_DIR, f"{date_str}_hailo_summary.csv")
        self.detected_objects: dict[str, set] = {}
        if not os.path.exists(self.csv_file):
            with open(self.csv_file, "w", newline="") as f:
                csv.writer(f).writerow(["Time", "Species", "Count", "Status"])

    def reset_cycle_data(self) -> None:
        self.detected_objects = {}


class OneShotGStreamerDetectionApp(GStreamerDetectionApp):
    """A variant that does not call sys.exit() so the outer loop can survive."""

    def on_eos(self) -> None:
        logger.info("End-of-stream reached, stopping pipeline.")
        self._stop_pipeline()

    def shutdown(self) -> None:
        logger.info("Cycle complete, releasing resources.")
        self._stop_pipeline()

    def _stop_pipeline(self) -> None:
        if self.pipeline:
            self.pipeline.set_state(Gst.State.NULL)
        loop = getattr(self, "loop", None) or getattr(self, "mainloop", None)
        if loop and loop.is_running():
            loop.quit()


def app_callback(pad, info, user_data):
    buffer = info.get_buffer()
    if buffer is None:
        return Gst.PadProbeReturn.OK

    user_data.increment()
    roi = hailo.get_roi_from_buffer(buffer)
    detections = roi.get_objects_typed(hailo.HAILO_DETECTION)

    for det in detections:
        label = det.get_label()
        if label not in TARGET_CLASSES or det.get_confidence() < CONFIDENCE_THRESHOLD:
            continue

        tracks = det.get_objects_typed(hailo.HAILO_UNIQUE_ID)
        if not tracks:
            continue
        track_id = tracks[0].get_id()

        user_data.detected_objects.setdefault(label, set()).add(track_id)

    return Gst.PadProbeReturn.OK


def trigger_shutdown() -> None:
    if app_instance and app_instance.pipeline:
        logger.info(f"Timer expired ({INFERENCE_DURATION_SEC}s), sending EOS.")
        app_instance.pipeline.send_event(Gst.Event.new_eos())


# --------------------------------------------------------------------- MQTT
def on_message(client, userdata, msg):
    try:
        data = json.loads(msg.payload.decode())
        if data.get("op") != "start":
            return
        if wake_event.is_set():
            logger.info("Already busy, ignoring trigger.")
            return
        logger.info("Trigger received, waking up.")
        wake_event.set()
    except Exception as e:
        logger.error(f"MQTT error: {e}")


def on_connect(client, userdata, flags, rc, properties):
    logger.info(f"MQTT connected (rc={rc})")
    client.subscribe(TOPIC_INFERENCE_CMD)
    client.publish(TOPIC_STATUS, json.dumps({"status": "online"}), retain=True)


def heartbeat_loop(client: mqtt.Client) -> None:
    while True:
        if client.is_connected():
            client.publish(TOPIC_STATUS, json.dumps({"status": "online"}), retain=True)
        time.sleep(HEARTBEAT_INTERVAL_SEC)


def register_device(client: mqtt.Client) -> None:
    """Self-register against the WoT device registry on startup."""
    profile = {
        "device_id": DEVICE_ID,
        "title": "Hailo AI Bird Detector",
        "role": "edge_ai",
        "functionality_tags": ["vision", "security", "ai-inference"],
        "telemetry": {
            "vision_result": {
                "topic": TOPIC_RESULT,
                "unit": "json",
                "description": "Object detection counts (unique track-ids per class)",
            },
            "cpu_temp": {
                "topic": f"/{DEVICE_ID}/telemetry/cpu_temp",
                "unit": "C",
                "description": "Pi5 SoC temperature",
            },
        },
        "commands": {
            "start_inference": {
                "topic": TOPIC_INFERENCE_CMD,
                "payload_schema": {
                    "op": {"type": "string", "enum": ["start", "stop"]},
                    "model": {"type": "string", "default": "bird_detection"},
                },
            }
        },
    }
    client.publish("/device/registration", json.dumps(profile), qos=1)
    logger.info("Self-registration published")


# --------------------------------------------------------------------- main
def main() -> None:
    global app_instance

    client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2)
    client.will_set(TOPIC_STATUS, json.dumps({"status": "offline"}),
                    qos=1, retain=True)
    register_device(client)

    user_data = UserCallbackData(client)
    client.user_data_set(user_data)
    client.on_connect = on_connect
    client.on_message = on_message

    client.connect(MQTT_BROKER, MQTT_PORT, 60)
    client.loop_start()
    threading.Thread(target=heartbeat_loop, args=(client,), daemon=True).start()

    try:
        while True:
            wake_event.wait()
            logger.info("===== Inference cycle start =====")
            user_data.reset_cycle_data()

            app_instance = OneShotGStreamerDetectionApp(app_callback, user_data)
            shutdown_timer = threading.Timer(INFERENCE_DURATION_SEC, trigger_shutdown)
            shutdown_timer.start()

            try:
                app_instance.run()
            except SystemExit:
                logger.info("Caught exit signal, processing results.")
            except Exception as e:
                logger.error(f"App run error: {e}")

            shutdown_timer.cancel()
            app_instance = None

            counts = {label: len(ids) for label, ids in user_data.detected_objects.items()}
            if counts:
                logger.info(f"Cycle summary: {counts}")
                client.publish(TOPIC_RESULT, json.dumps(counts))
                with open(user_data.csv_file, "a", newline="") as f:
                    writer = csv.writer(f)
                    now = datetime.now().strftime("%H:%M:%S")
                    for label, count in counts.items():
                        writer.writerow([now, label, count, "DETECTED_SUMMARY"])
            else:
                logger.info("Cycle summary: no targeted birds detected.")

            wake_event.clear()
            logger.info("===== Cycle finished, standing by =====")

    except KeyboardInterrupt:
        logger.info("User requested stop.")
        client.publish(TOPIC_STATUS, json.dumps({"status": "offline"}), retain=True)
    finally:
        client.loop_stop()


if __name__ == "__main__":
    main()
