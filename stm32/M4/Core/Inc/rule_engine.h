/*
 * rule_engine.h
 *
 *  Created on: Apr 1, 2026
 *      Author: User
 */

#ifndef INC_RULE_ENGINE_H_
#define INC_RULE_ENGINE_H_

#include "main.h"
#include <stdbool.h>

#define MAX_RULES 5  // STM32 記憶體有限，我們先允許同時存在 5 條規則
#define MAX_CONDITIONS_PER_RULE 3
// 定義判斷來源與運算符
typedef enum {
    SRC_PMS,
    SRC_TEMP,
    SRC_HUM,
    SRC_LIGHT,
    SRC_PRESS,
    SRC_PIR,
    SRC_AUDIO   /* 0.0~1.0 confidence from the on-device bird-call CNN */
} RuleSource_t;
typedef enum { OP_GREATER, OP_LESS, OP_EQUAL, OP_UNKNOWN } RuleOperator_t;
typedef enum { LOGIC_AND, LOGIC_NONE } RuleLogic_t;

typedef struct {
    RuleSource_t source;
    RuleOperator_t operator;
    float threshold;
} Condition_t;


typedef struct {
    uint32_t t0_interrupt;
    uint32_t t1_pir_task;
    uint32_t t2_rule_start;
    uint32_t t3_mqtt_done;
} Latency_Timer_t;


extern volatile Latency_Timer_t lat_timer;

void Print_Latency_Report(void);

// 🌟 規則結構體 (存放從 JSON 拆解出來的設定)
typedef struct {
    int rule_id;
    bool enabled;
    RuleLogic_t logic;
    int condition_count;
    Condition_t conditions[MAX_CONDITIONS_PER_RULE];
    char target_topic[64];
    char action_payload[128]; // 直接把要發送的 JSON 存成字串，觸發時直接送！
} Rule_t;

// 函式宣告
void RuleEngine_Init(void);
void RuleEngine_Process_JSON(const char *json_string);
void RuleEngine_UpdateState(RuleSource_t current_source, float current_value);
void RuleEngine_Evaluate(void);

// Rule Engine 任務
void vRuleEngine_Task(void *pvParameters);
void vRuleEvaluation_Task(void *pvParameters);


#endif /* INC_RULE_ENGINE_H_ */
