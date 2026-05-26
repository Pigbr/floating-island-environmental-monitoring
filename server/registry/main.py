"""W3C WoT-style device registry.

- Listens on the MQTT ``/device/registration`` topic so devices can announce
  themselves with a Thing-Description-shaped JSON
- Tracks online/offline state via Last-Will/Testament + periodic heartbeat
- Exposes a FastAPI REST surface so the LLM agent (and a static dashboard)
  can list devices and inspect their capabilities
"""

import json
import os
import threading
import time
from datetime import datetime, timedelta
from typing import Any, Dict, List, Optional

import paho.mqtt.client as mqtt
import uvicorn
from dotenv import load_dotenv
from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from paho.mqtt import client as mqtt_client
from pydantic import BaseModel, Field
from pymongo import MongoClient

load_dotenv()

BROKER = os.environ["MQTT_BROKER"]
PORT = int(os.environ.get("MQTT_PORT", 1883))
MONGO_URI = os.environ["MONGO_URI"]
MONGO_DB_NAME = os.environ.get("MONGO_DB_NAME", "iot_platform")
REGISTRY_PORT = int(os.environ.get("REGISTRY_PORT", 8000))

REGISTRATION_TOPIC = "/device/registration"
STATUS_TOPIC_FILTER = "/device/+/status"
HEARTBEAT_TIMEOUT_SEC = 60


# --------------------------------------------------------------------- models
class DeviceSchema(BaseModel):
    device_id: str = Field(..., description="Unique hardware id")
    title: str = Field(..., description="Human-readable device name")
    role: str = Field(..., description="hybrid / edge_ai / sensor / actuator")
    status: str = Field("online", description="online / offline")
    functionality_tags: List[str] = Field(default=[])
    telemetry: Dict[str, Any] = Field(default={})
    commands: Dict[str, Any] = Field(default={})
    events: Dict[str, Any] = Field(default={})
    last_seen: Optional[datetime] = None


# --------------------------------------------------------------------- app
app = FastAPI(title="WoT IoT Device Registry", version="1.0")
mongo_client = MongoClient(MONGO_URI)
db = mongo_client[MONGO_DB_NAME]
collection = db["device_register"]


# --------------------------------------------------------------- MQTT handlers
def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        client.subscribe([(REGISTRATION_TOPIC, 1), (STATUS_TOPIC_FILTER, 1)])
        print("MQTT ready: subscribed to registration + status topics")


def _extract_topic(form_list):
    """Return the first MQTT topic found in a WoT forms[] array.

    The MQTT binding template (mqv:filter for observe/subscribe forms,
    mqv:topic for invoke forms) is the canonical place to put the topic.
    """
    for form in form_list or []:
        topic = form.get("mqv:filter") or form.get("mqv:topic")
        if topic:
            return topic
    return None


def parse_registration(data: dict) -> dict | None:
    """Accept either the old simple format or a W3C WoT Thing Description.

    Returns a dict shaped like the registry's MongoDB document, or None
    if the payload is not recognisable as a registration.
    """
    # ----- W3C WoT TD shape (has "id" + properties/actions) -----
    if "id" in data and ("properties" in data or "actions" in data):
        raw_id = data["id"]
        device_id = raw_id.split(":")[-1] if ":" in raw_id else raw_id

        type_list = data.get("@type", [])
        if isinstance(type_list, str):
            type_list = [type_list]
        has_props = bool(data.get("properties"))
        has_actions = bool(data.get("actions"))
        if has_props and has_actions:
            role = "hybrid"
        elif has_actions:
            role = "edge_ai" if "saref:Device" in type_list else "actuator"
        elif has_props:
            role = "sensor"
        else:
            role = "device"

        telemetry = {}
        for name, prop in data.get("properties", {}).items():
            telemetry[name] = {
                "topic": _extract_topic(prop.get("forms")),
                "unit": prop.get("unit"),
                "description": prop.get("description") or prop.get("title"),
            }

        commands = {}
        for name, action in data.get("actions", {}).items():
            commands[name] = {
                "topic": _extract_topic(action.get("forms")),
                "description": action.get("description") or action.get("title"),
            }

        events = {}
        for name, event in data.get("events", {}).items():
            events[name] = {
                "topic": _extract_topic(event.get("forms")),
                "description": event.get("title"),
            }

        return {
            "device_id": device_id,
            "title": data.get("title", "Unknown"),
            "role": role,
            "functionality_tags": data.get("functionality_tags", []),
            "telemetry": telemetry,
            "commands": commands,
            "events": events,
        }

    # ----- old simple format -----
    if "device_id" in data:
        return {
            "device_id": data["device_id"],
            "title": data.get("title", "Unknown"),
            "role": data.get("role", "sensor"),
            "functionality_tags": data.get("functionality_tags", []),
            "telemetry": data.get("telemetry", {}),
            "commands": data.get("commands", {}),
            "events": {},
        }

    return None


def on_message(client, userdata, msg):
    try:
        topic = msg.topic
        data = json.loads(msg.payload.decode("utf-8"))

        if topic == REGISTRATION_TOPIC:
            parsed = parse_registration(data)
            if not parsed:
                print(f"Ignoring registration with no recognisable id: {data}")
                return

            d_id = parsed["device_id"]
            doc = {**parsed, "status": "online", "last_seen": datetime.utcnow()}
            collection.update_one({"device_id": d_id}, {"$set": doc}, upsert=True)
            print(f"Device registered: {d_id}")
            client.publish(f"{d_id}/ack", json.dumps({"status": "ok", "msg": "Registered"}))

        elif "/status" in topic:
            d_id = topic.split("/")[2]
            new_status = data.get("status", "offline")
            collection.update_one(
                {"device_id": d_id},
                {"$set": {"status": new_status, "last_seen": datetime.utcnow()}},
            )
            print(f"Status update: {d_id} -> {new_status}")
    except Exception as e:
        print(f"MQTT handler error: {e}")


def start_mqtt() -> None:
    client = mqtt.Client(callback_api_version=mqtt_client.CallbackAPIVersion.VERSION2)
    client.on_connect = on_connect
    client.on_message = on_message
    try:
        client.connect(BROKER, PORT, keepalive=60)
        client.loop_forever()
    except Exception as e:
        print(f"MQTT connection failed: {e}")


def background_status_checker() -> None:
    """Mark devices offline if their last_seen drifts past the heartbeat window."""
    print("Background heartbeat checker started")
    while True:
        try:
            cutoff = datetime.utcnow() - timedelta(seconds=HEARTBEAT_TIMEOUT_SEC)
            result = collection.update_many(
                {"last_seen": {"$lt": cutoff}, "status": "online"},
                {"$set": {"status": "offline"}},
            )
            if result.modified_count:
                print(f"Marked {result.modified_count} stale device(s) as offline")
        except Exception as e:
            print(f"Checker error: {e}")
        time.sleep(10)


# --------------------------------------------------------------------- REST
@app.get("/devices", response_model=List[DeviceSchema])
def get_devices(status: Optional[str] = None):
    query = {"status": status} if status else {}
    return list(collection.find(query, {"_id": 0}))


@app.get("/devices/{device_id}", response_model=DeviceSchema)
def get_device(device_id: str):
    device = collection.find_one({"device_id": device_id}, {"_id": 0})
    if not device:
        raise HTTPException(404, "Device not found")
    return device


@app.get("/dashboard")
def serve_dashboard():
    return FileResponse("dashboard.html")


# --------------------------------------------------------------------- main
if __name__ == "__main__":
    threading.Thread(target=start_mqtt, daemon=True).start()
    threading.Thread(target=background_status_checker, daemon=True).start()
    print(f"Registry server: http://0.0.0.0:{REGISTRY_PORT}")
    print(f"  - API docs: /docs")
    print(f"  - Dashboard: /dashboard")
    uvicorn.run(app, host="0.0.0.0", port=REGISTRY_PORT)
