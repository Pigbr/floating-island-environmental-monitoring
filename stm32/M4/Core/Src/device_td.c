/*
 * device_td.c
 *
 * Definition of the compact W3C WoT Thing Description for the Acoustic Edge
 * Sentinel. Declared in device_td.h. See that header for the rationale on
 * which fields are kept vs. dropped relative to docs/td-acoustic-edge-sentinel.json.
 */
#include "device_td.h"

const char *device_profile_json =
"{"
  "\"@context\":\"https://www.w3.org/2022/wot/td/v1.1\","
  "\"id\":\"urn:dev:ops:stm32-01\","
  "\"title\":\"Acoustic Edge Sentinel\","
  "\"@type\":[\"Thing\",\"saref:Sensor\"],"
  "\"functionality_tags\":[\"environmental\",\"security\",\"edge-logic\"],"
  "\"properties\":{"
    "\"temperature\":{\"type\":\"number\",\"unit\":\"Cel\",\"observable\":true,"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/properties/temperature\",\"op\":\"observeproperty\",\"mqv:retain\":true}]},"
    "\"humidity\":{\"type\":\"number\",\"unit\":\"%RH\",\"observable\":true,"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/properties/humidity\",\"op\":\"observeproperty\",\"mqv:retain\":true}]},"
    "\"pressure\":{\"type\":\"number\",\"unit\":\"hPa\",\"observable\":true,"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/properties/pressure\",\"op\":\"observeproperty\",\"mqv:retain\":true}]},"
    "\"illuminance\":{\"type\":\"number\",\"unit\":\"lux\",\"observable\":true,"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/properties/illuminance\",\"op\":\"observeproperty\",\"mqv:retain\":true}]},"
    "\"pm25\":{\"type\":\"number\",\"unit\":\"ug/m3\",\"observable\":true,"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/properties/pm25\",\"op\":\"observeproperty\",\"mqv:retain\":true}]}"
  "},"
  "\"actions\":{"
    "\"configure_rule_engine\":{"
      "\"title\":\"Configure Edge Rule Engine\","
      "\"forms\":[{\"mqv:topic\":\"/stm32-01/commands/trigger\",\"op\":\"invokeaction\",\"mqv:qos\":1}]"
    "}"
  "},"
  "\"events\":{"
    "\"audio_anomaly_detected\":{\"data\":{\"type\":\"integer\"},"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/events/audio_trigger\",\"op\":\"subscribeevent\",\"mqv:qos\":0}]},"
    "\"motion_detected\":{\"data\":{\"type\":\"string\",\"format\":\"date-time\"},"
      "\"forms\":[{\"mqv:filter\":\"/stm32-01/events/motion_trigger\",\"op\":\"subscribeevent\",\"mqv:qos\":0}]}"
  "}"
"}";
