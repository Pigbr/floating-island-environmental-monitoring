/*
 * audio.h
 *
 * Real-time audio inference pipeline:
 *   I2S2 + DMA double-buffer  ->  CMSIS-DSP MFCC  ->  X-CUBE-AI int8 CNN
 *
 * The half / full DMA-complete callbacks notify AudioTaskHandle which then
 * pulls one HOP_LENGTH-sized chunk out of the I2S buffer, runs FFT + Mel
 * filterbank + DCT, and once 32 frames are accumulated, calls the CNN.
 *
 * The inference result (0..1 confidence) is pushed into the rule engine as
 * SRC_AUDIO so user-defined rules can combine it with PIR / PM2.5 / etc.
 * If the result clears AUDIO_TRIGGER_THRESHOLD, an MQTT event is also
 * published on `/stm32-01/events/audio_trigger`.
 */
#ifndef INC_AUDIO_H_
#define INC_AUDIO_H_

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"

#define AUDIO_HOP_LENGTH      1000
#define AUDIO_I2S_BUFFER_SIZE 8000   /* 16-bit half-words; ~250 ms @ 16 kHz */
#define AUDIO_N_MFCC          32
#define AUDIO_MAX_TIME_STEPS  32     /* 32x32 feature image fed to CNN */

#define AUDIO_EVENT_HALF_BUFFER (1UL << 0)
#define AUDIO_EVENT_FULL_BUFFER (1UL << 1)

#define AUDIO_TRIGGER_THRESHOLD 0.5f

/* Shared with HAL I2S RX DMA callbacks. */
extern TaskHandle_t AudioTaskHandle;
extern int16_t      i2s_rx_buffer[AUDIO_I2S_BUFFER_SIZE];

/* Public entry points. */
void Audio_Init(void);                            /* call once before scheduler */
void vAudioInference_Task(void *pvParameters);    /* FreeRTOS task body */

#endif /* INC_AUDIO_H_ */
