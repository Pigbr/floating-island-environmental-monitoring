"""Flask + LangGraph ReAct agent that orchestrates the WoT IoT platform.

The agent:

- Ingests every device's MQTT telemetry into MongoDB
- Serves a web chat UI
- Calls local Ollama via LangChain ReAct
- Exposes tools defined in ``iot_agent_tools`` to let the LLM
  query history, deploy MQTT commands, and configure STM32 rules
"""

import os
from datetime import datetime, timedelta

import paho.mqtt.client as mqtt
from dotenv import load_dotenv
from flask import Flask, jsonify, render_template, request, send_from_directory
from langchain_core.messages import HumanMessage, SystemMessage
from langchain_ollama import ChatOllama
from langgraph.prebuilt import create_react_agent
from pymongo import MongoClient

from iot_agent_tools import iot_tools


# --------------------------------------------------------------------- config
load_dotenv()

MQTT_BROKER = os.environ["MQTT_BROKER"]
MQTT_PORT = int(os.environ.get("MQTT_PORT", 1883))
MONGO_URI = os.environ["MONGO_URI"]
MONGO_DB_NAME = os.environ.get("MONGO_DB_NAME", "iot_platform")

OLLAMA_MODEL = os.environ.get("OLLAMA_MODEL", "llama3.1")
OLLAMA_BASE_URL = os.environ.get("OLLAMA_BASE_URL", "http://localhost:11434")

TELEMETRY_TOPIC_FILTER = "/+/telemetry/#"
COLLECTION_NAME = "telemetry_data"


# ------------------------------------------------------------- Flask + statics
app = Flask(__name__)
CHARTS_DIR = os.path.join(os.path.dirname(__file__), "charts")
os.makedirs(CHARTS_DIR, exist_ok=True)


# ------------------------------------------------------------------- MongoDB
print("Connecting to MongoDB...")
mongo_client = MongoClient(MONGO_URI)
db = mongo_client[MONGO_DB_NAME]
collection = db[COLLECTION_NAME]
collection.create_index([("device_id", 1), ("data_point", 1), ("timestamp", -1)])


# -------------------------------------------------------------------- LLM agent
def load_system_prompt(path: str = "system_prompt.md") -> str:
    if os.path.exists(path):
        with open(path, "r", encoding="utf-8") as f:
            return f.read()
    return "You are a professional IoT Assistant. Always check devices before acting."


llm = ChatOllama(model=OLLAMA_MODEL, temperature=0, base_url=OLLAMA_BASE_URL)
agent_executor = create_react_agent(llm, tools=iot_tools)
chat_history: list = [SystemMessage(content=load_system_prompt())]


# ----------------------------------------------------------------- MQTT ingest
def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        print(f"MQTT connected to {MQTT_BROKER}")
        client.subscribe(TELEMETRY_TOPIC_FILTER)
    else:
        print(f"MQTT connection failed, code: {reason_code}")


def on_message(client, userdata, msg):
    try:
        parts = msg.topic.strip("/").split("/")
        if len(parts) < 3 or parts[1] != "telemetry":
            return
        device_id, data_point = parts[0], parts[2]

        payload = msg.payload.decode("utf-8")
        import json
        try:
            data = json.loads(payload)
            value = data.get("value", data) if isinstance(data, dict) else data
        except ValueError:
            try:
                value = float(payload)
            except ValueError:
                value = payload

        collection.insert_one({
            "timestamp": datetime.utcnow() + timedelta(hours=8),
            "device_id": device_id,
            "data_point": data_point,
            "value": value,
        })
    except Exception as e:
        print(f"MQTT handler error: {e}")


# ---------------------------------------------------------------- chat handler
def run_assistant(user_input: str) -> str:
    global chat_history
    if not chat_history or not isinstance(chat_history[0], SystemMessage):
        chat_history.insert(0, SystemMessage(content=load_system_prompt()))

    # Keep history bounded
    if len(chat_history) > 20:
        chat_history = [chat_history[0]] + chat_history[-15:]

    chat_history.append(HumanMessage(content=user_input))

    try:
        response = agent_executor.invoke({"messages": chat_history})
        chat_history = response["messages"]
        return chat_history[-1].content
    except Exception as e:
        return f"System error: {e}"


# ------------------------------------------------------------ Flask routes
@app.route("/")
def index():
    return render_template("index.html")


@app.route("/api/chat", methods=["POST"])
def chat():
    global chat_history
    user_input = request.json.get("message")
    if not user_input:
        return jsonify({"reply": "請輸入訊息"})

    if user_input.lower() == "clear":
        chat_history = [SystemMessage(content=load_system_prompt())]
        return jsonify({"reply": "記憶已清除。"})

    return jsonify({"reply": run_assistant(user_input)})


@app.route("/charts/<path:filename>")
def serve_charts(filename):
    return send_from_directory(CHARTS_DIR, filename)


@app.route("/api/charts/list")
def list_charts():
    files = []
    if os.path.exists(CHARTS_DIR):
        files = [
            f for f in os.listdir(CHARTS_DIR)
            if f.endswith((".png", ".jpg", ".jpeg", ".html"))
        ]
        files.sort(
            key=lambda x: os.path.getmtime(os.path.join(CHARTS_DIR, x)),
            reverse=True,
        )
    return jsonify({"charts": files})


# ----------------------------------------------------------------- entrypoint
def main() -> None:
    mqtt_client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    mqtt_client.on_connect = on_connect
    mqtt_client.on_message = on_message
    mqtt_client.connect(MQTT_BROKER, MQTT_PORT, 60)
    mqtt_client.loop_start()

    try:
        print("Web UI: http://127.0.0.1:5000")
        app.run(host="0.0.0.0", port=5000, debug=False, use_reloader=False)
    finally:
        mqtt_client.loop_stop()
        mqtt_client.disconnect()
        mongo_client.close()


if __name__ == "__main__":
    main()
