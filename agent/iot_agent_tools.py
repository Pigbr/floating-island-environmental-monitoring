"""LangChain tools exposed to the LLM agent.

Five capabilities are wired in:

- ``get_registered_devices``  : list devices known to the registry
- ``query_sensor_history``    : query historical telemetry from MongoDB
- ``generate_sensor_chart``   : render a matplotlib trend chart
- ``setup_stm32_to_pi5_rule`` : push a conditional rule to the STM32 rule engine
- ``deploy_mqtt_command``     : direct MQTT publish (unconditional only)
"""

import ast
import json
import os
from datetime import datetime, timedelta
from typing import List

import matplotlib.pyplot as plt
import paho.mqtt.publish as publish
import requests
from dotenv import load_dotenv
from langchain_core.tools import tool
from pydantic import BaseModel, Field
from pymongo import MongoClient

load_dotenv()

MQTT_BROKER = os.environ["MQTT_BROKER"]
MQTT_PORT = int(os.environ.get("MQTT_PORT", 1883))
MONGO_URI = os.environ["MONGO_URI"]
MONGO_DB_NAME = os.environ.get("MONGO_DB_NAME", "iot_platform")
API_SERVER = os.environ.get("REGISTRY_API_BASE", f"http://{MQTT_BROKER}:8000")


# ============================================================== input schemas
class ConditionModel(BaseModel):
    source: str = Field(description="Sensor name, e.g. 'temperature', 'motion'")
    operator: str = Field(description="Comparison operator, e.g. '>', '==', '<'")
    threshold: float = Field(description="Threshold value")


class SetupRuleInput(BaseModel):
    conditions: List[ConditionModel] = Field(
        description="One or more conditions that must trigger the rule"
    )
    logic: str = Field(
        default="NONE",
        description="'AND' if multiple conditions must all hold, 'NONE' for single condition",
    )
    enabled: bool = Field(default=True, description="Whether the rule is active")


class QueryHistoryInput(BaseModel):
    device_id: str = Field(description="Device id, e.g. 'stm32-01'")
    data_point: str = Field(description="Telemetry key, e.g. 'temperature' or 'vision_result'")
    hours: int = Field(default=24, description="Look-back window in hours")


class ChartInput(BaseModel):
    device_id: str
    data_point: str
    hours: int = Field(default=24)


class DeployCommandInput(BaseModel):
    topic: str = Field(description="MQTT topic, e.g. '/pi5-01/commands/inference'")
    payload: dict = Field(
        description=(
            "JSON object to send. ONLY use for unconditional, direct commands. "
            "If the user prompt contains 'if/when/threshold', use setup_stm32_to_pi5_rule instead."
        )
    )


# =============================================================== tools
@tool(args_schema=SetupRuleInput)
def setup_stm32_to_pi5_rule(conditions: List[ConditionModel],
                            logic: str = "NONE",
                            enabled: bool = True) -> str:
    """Configure an IF-THEN rule on the STM32 rule engine.

    The rule, when its conditions hold, triggers Pi5 vision inference. If
    there is only one condition, ``logic`` must be ``"NONE"``. With two or
    more conditions use ``"AND"``.
    """
    source_topic = "/stm32-01/commands/trigger"
    target_topic = "/pi5-01/commands/inference"

    payload = {
        "op": "add",
        "rule_id": 1,
        "enabled": enabled,
        "logic": logic,
        "conditions": [
            {"source": c.source, "operator": c.operator, "threshold": c.threshold}
            for c in conditions
        ],
        "action": {
            "target_topic": target_topic,
            "payload": {"op": "start", "model": "bird_detection"},
        },
    }

    try:
        publish.single(
            topic=source_topic,
            payload=json.dumps(payload),
            hostname=MQTT_BROKER,
            port=MQTT_PORT,
        )
        cond_str = " AND ".join(
            f"{c.source} {c.operator} {c.threshold}" for c in conditions
        )
        return f"Rule deployed ({'enabled' if enabled else 'disabled'}): trigger Pi5 inference when {cond_str}."
    except Exception as e:
        return f"MQTT publish error: {e}"


@tool
def get_registered_devices() -> str:
    """Return the device list (online/offline + capabilities) from the registry."""
    try:
        r = requests.get(f"{API_SERVER}/devices", timeout=5)
        if r.status_code == 200:
            return json.dumps(r.json(), ensure_ascii=False)
        return f"Registry returned status {r.status_code}"
    except Exception as e:
        return f"Cannot reach registry: {e}"


@tool(args_schema=QueryHistoryInput)
def query_sensor_history(device_id: str, data_point: str, hours: int = 24) -> str:
    """Pull recent telemetry from MongoDB.

    The returned JSON has ``latest_record`` (newest sample),
    ``summary`` (aggregate counts for classification data, or "Numerical data"),
    and ``history`` (last 10 samples, newest first).
    """
    try:
        client = MongoClient(MONGO_URI)
        collection = client[MONGO_DB_NAME]["telemetry_data"]
        threshold = datetime.now() - timedelta(hours=hours)
        cursor = collection.find(
            {"device_id": device_id, "data_point": data_point,
             "timestamp": {"$gte": threshold}},
            {"_id": 0},
        ).sort("timestamp", -1).limit(100)
        rows = list(cursor)
        client.close()

        if not rows:
            return f"No '{data_point}' data for {device_id} in the past {hours}h."

        analysis_summary = {}
        history = []
        for doc in rows:
            val = doc["value"]
            ts = doc["timestamp"].strftime("%m-%d %H:%M:%S")
            if isinstance(val, dict):
                for label, count in val.items():
                    analysis_summary[label] = analysis_summary.get(label, 0) + count
            history.append({"time": ts, "value": val})

        return json.dumps({
            "device_id": device_id,
            "data_point": data_point,
            "total_samples": len(rows),
            "latest_record": history[0],
            "summary": analysis_summary or "Numerical data",
            "history": history[:10],
        }, ensure_ascii=False)
    except Exception as e:
        return f"Database query failed: {e}"


@tool(args_schema=ChartInput)
def generate_sensor_chart(device_id: str, data_point: str, hours: int = 24) -> str:
    """Render a trend chart for the given device's data_point, saved to ./charts/."""
    try:
        client = MongoClient(MONGO_URI)
        collection = client[MONGO_DB_NAME]["telemetry_data"]
        threshold = datetime.now() - timedelta(hours=hours)
        rows = list(collection.find(
            {"device_id": device_id, "data_point": data_point,
             "timestamp": {"$gte": threshold}}
        ).sort("timestamp", 1))
        client.close()

        if not rows:
            return "No data found, unable to generate chart."

        plt.figure(figsize=(10, 6))
        first_val = rows[0]["value"]

        if isinstance(first_val, dict):
            all_classes = set()
            for d in rows:
                all_classes.update(d["value"].keys())
            for cls in all_classes:
                times = [d["timestamp"] for d in rows]
                vals = [d["value"].get(cls, 0) for d in rows]
                plt.plot(times, vals, marker="o", label=cls)
            plt.legend()
        else:
            times = [d["timestamp"] for d in rows]
            vals = [d["value"] for d in rows]
            plt.plot(times, vals, marker="s", linestyle="-")

        plt.title(f"Trend: {device_id} ({data_point})")
        plt.xlabel("Time")
        plt.ylabel("Value / Count")
        plt.xticks(rotation=45)
        plt.grid(True, linestyle="--", alpha=0.5)
        plt.tight_layout()

        os.makedirs("charts", exist_ok=True)
        path = f"charts/{device_id}_{data_point}.png"
        plt.savefig(path)
        plt.close()
        return f"Chart saved at {path}."
    except Exception as e:
        return f"Chart generation failed: {e}"


@tool(args_schema=DeployCommandInput)
def deploy_mqtt_command(topic: str, payload) -> str:
    """Publish a JSON command to an MQTT topic. Use only for unconditional actions."""
    if isinstance(payload, str):
        try:
            payload = ast.literal_eval(payload)
        except Exception:
            try:
                payload = json.loads(payload)
            except Exception as e:
                return f"Invalid payload: {e}"

    if not isinstance(payload, dict):
        return "payload must be a dict"

    try:
        publish.single(
            topic=topic,
            payload=json.dumps(payload),
            hostname=MQTT_BROKER,
            port=MQTT_PORT,
        )
        return f"Command sent to {topic}"
    except Exception as e:
        return f"MQTT publish error: {e}"


iot_tools = [
    get_registered_devices,
    query_sensor_history,
    setup_stm32_to_pi5_rule,
    deploy_mqtt_command,
    generate_sensor_chart,
]
