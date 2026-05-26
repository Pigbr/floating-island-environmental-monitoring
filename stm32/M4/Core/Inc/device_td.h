/*
 * device_td.h
 *
 * W3C WoT Thing Description for the Acoustic Edge Sentinel, embedded as a
 * compile-time C string. This is the compact ("registration") flavour: it
 * keeps every WoT-significant field (id, @type, properties, actions, events,
 * forms with the MQTT topic info) but drops:
 *
 *   - securityDefinitions / security        (only basic auth, not used here)
 *   - forms[].href                          (every endpoint shares the same broker)
 *   - the full JSON schema of action input  (the rule-engine binding documents it)
 *
 * The full TD (with the dropped fields) lives in docs/td-acoustic-edge-sentinel.json.
 *
 * Size budget: ~1.2 KB so the whole MQTT PUBLISH packet fits inside the
 * ESP8266 AT+CIPSEND 2 KB limit.
 */
#ifndef INC_DEVICE_TD_H_
#define INC_DEVICE_TD_H_

/* When this string is published, the registry's parse_registration() helper
 * recognises the W3C WoT shape (presence of "id" + "properties"/"actions")
 * and maps it onto the registry's internal device-document schema.
 */
extern const char *device_profile_json;

#endif /* INC_DEVICE_TD_H_ */
