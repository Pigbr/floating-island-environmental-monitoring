/*
 * audio.c
 *
 * Integrated I2S microphone -> MFCC -> CNN inference pipeline, ported from
 * the standalone audio_RTOS project. Differences from the original:
 *
 *   1. Debug output goes through ITM via printf() instead of HAL_UART_Transmit
 *      because USART2 is now owned by the ESP8266 driver.
 *   2. Inference result is forwarded to the rule engine (SRC_AUDIO) so it can
 *      participate in user-defined compound rules.
 *   3. When confidence clears AUDIO_TRIGGER_THRESHOLD, an MQTT event is
 *      published so any downstream subscriber (e.g. Pi5 vision) can react.
 *   4. LED-flicker debug behaviour from the standalone version was dropped to
 *      free the LD4/LD5 lines for the rule-engine status indicators.
 */
#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "arm_math.h"
#include "mel_constants.h"
#include "app_x-cube-ai.h"
#include "rule_engine.h"
#include "wifi.h"

extern I2S_HandleTypeDef hi2s2;   /* defined in main.c after MX_I2S2_Init */
extern TaskHandle_t xRuleEvaluationTaskHandle;  /* defined in rule_engine.c */

/* --------------------------------------------------------------------- state */
TaskHandle_t AudioTaskHandle = NULL;
int16_t      i2s_rx_buffer[AUDIO_I2S_BUFFER_SIZE];

static float ai_input_buffer[AUDIO_HOP_LENGTH];
static float cnn_input_image[AUDIO_N_MFCC][AUDIO_MAX_TIME_STEPS];
static volatile uint8_t mfcc_frame_index = 0;

/* CMSIS-DSP scratch buffers (global, not stack, to keep task stack small). */
static arm_rfft_fast_instance_f32 fft_handler;
static float fft_buffer[1024];
static float fft_output[1024];
static float fft_mag[513];
static float mel_energies[40];
static float current_mfcc[AUDIO_N_MFCC];

static arm_matrix_instance_f32 Mat_Mel, Mat_Mag, Mat_MelOut, Mat_DCT, Mat_MFCC_Out;


/* ----------------------------------------------------------- MFCC computation */
static void Compute_MFCC_CMSIS(const float *input_frame, float *output_mfcc)
{
    /* Hanning window. */
    for (int i = 0; i < AUDIO_HOP_LENGTH; i++) {
        fft_buffer[i] = input_frame[i] * hanning_window[i];
    }
    memset(&fft_buffer[AUDIO_HOP_LENGTH], 0,
           (1024 - AUDIO_HOP_LENGTH) * sizeof(float));

    arm_rfft_fast_f32(&fft_handler, fft_buffer, fft_output, 0);

    /* Power spectrum (real-FFT packs DC/Nyquist into [0] and [1]). */
    fft_mag[0]   = fft_output[0] * fft_output[0];
    fft_mag[512] = fft_output[1] * fft_output[1];
    for (int i = 1; i < 512; i++) {
        fft_mag[i] = (fft_output[2 * i]     * fft_output[2 * i]) +
                     (fft_output[2 * i + 1] * fft_output[2 * i + 1]);
    }

    /* Mel filterbank: mel_energies = mel_matrix x fft_mag. */
    arm_mat_mult_f32(&Mat_Mel, &Mat_Mag, &Mat_MelOut);

    /* Log compression in-place. */
    for (int i = 0; i < 40; i++) {
        if (mel_energies[i] < 1e-10f) mel_energies[i] = 1e-10f;
        mel_energies[i] = 10.0f * log10f(mel_energies[i]);
    }

    /* DCT: current_mfcc = dct_matrix x mel_energies. */
    arm_mat_mult_f32(&Mat_DCT, &Mat_MelOut, &Mat_MFCC_Out);

    memcpy(output_mfcc, current_mfcc, sizeof(float) * AUDIO_N_MFCC);
}


/* ----------------------------- DMA half/full -> task notification (in ISR) */
void HAL_I2S_RxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
    if (hi2s->Instance == SPI2 && AudioTaskHandle != NULL) {
        BaseType_t woken = pdFALSE;
        xTaskNotifyFromISR(AudioTaskHandle,
                           AUDIO_EVENT_HALF_BUFFER, eSetBits, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

void HAL_I2S_RxCpltCallback(I2S_HandleTypeDef *hi2s)
{
    if (hi2s->Instance == SPI2 && AudioTaskHandle != NULL) {
        BaseType_t woken = pdFALSE;
        xTaskNotifyFromISR(AudioTaskHandle,
                           AUDIO_EVENT_FULL_BUFFER, eSetBits, &woken);
        portYIELD_FROM_ISR(woken);
    }
}


/* --------------------------------------------- per-chunk processing pipeline */
static void publish_audio_event(float confidence)
{
    char payload[64];
    int pct = (int)(confidence * 100.0f);
    snprintf(payload, sizeof(payload),
             "{\"confidence\":%d}", pct);
    Safe_MQTT_Publish(MQTT_BROKER_IP, MQTT_BROKER_PORT,
                      "/stm32-01/events/audio_trigger", payload);
}

static void Process_Audio_Chunk(int16_t *raw_stereo_data)
{
    /* 1. Convert 24-in-32-bit stereo PCM (LSB / MSB packed into two
     *    consecutive 16-bit DMA words) to normalised float, left channel only.
     */
    int sample_count = 0;
    for (int i = 0; i < (AUDIO_I2S_BUFFER_SIZE / 2); i += 4) {
        uint16_t high = (uint16_t)raw_stereo_data[i];
        uint16_t low  = (uint16_t)raw_stereo_data[i + 1];
        int32_t combined = (int32_t)((high << 16) | low);
        ai_input_buffer[sample_count++] = (float)combined / 2147483648.0f;
        if (sample_count >= AUDIO_HOP_LENGTH) break;
    }

    /* 2. MFCC of this frame. */
    Compute_MFCC_CMSIS(ai_input_buffer, current_mfcc);

    /* 3. Accumulate column into the 32x32 feature image. */
    if (mfcc_frame_index < AUDIO_MAX_TIME_STEPS) {
        for (int j = 0; j < AUDIO_N_MFCC; j++) {
            cnn_input_image[j][mfcc_frame_index] = current_mfcc[j];
        }
        mfcc_frame_index++;
    }

    /* 4. Once we have 32 frames, run inference and react. */
    if (mfcc_frame_index >= AUDIO_MAX_TIME_STEPS) {
        mfcc_frame_index = 0;

        float confidence = AI_Run_Inference((float *)cnn_input_image,
                                            AUDIO_MAX_TIME_STEPS,
                                            AUDIO_N_MFCC);

        printf("[audio] confidence=%d%%\r\n", (int)(confidence * 100.0f));

        /* Always push the latest reading into the rule engine. */
        RuleEngine_UpdateState(SRC_AUDIO, confidence);
        if (xRuleEvaluationTaskHandle != NULL) {
            xTaskNotifyGive(xRuleEvaluationTaskHandle);
        }

        /* Also fire a standalone MQTT event when the model is confident. */
        if (confidence > AUDIO_TRIGGER_THRESHOLD) {
            publish_audio_event(confidence);
        }
    }
}


/* ---------------------------------------------------------- public lifecycle */
void Audio_Init(void)
{
    arm_rfft_fast_init_f32(&fft_handler, 1024);

    arm_mat_init_f32(&Mat_Mel,      40, 513, (float *)mel_matrix);
    arm_mat_init_f32(&Mat_Mag,      513, 1,  fft_mag);
    arm_mat_init_f32(&Mat_MelOut,   40, 1,   mel_energies);
    arm_mat_init_f32(&Mat_DCT,      32, 40,  (float *)dct_matrix);
    arm_mat_init_f32(&Mat_MFCC_Out, 32, 1,   current_mfcc);

    /* X-CUBE-AI engine: load network + activations. */
    MX_X_CUBE_AI_Init();
}


void vAudioInference_Task(void *pvParameters)
{
    AudioTaskHandle = xTaskGetCurrentTaskHandle();

    /* Wait a moment so the ESP8266 setup task can monopolise the bus first. */
    vTaskDelay(pdMS_TO_TICKS(20000));

    /* Start the I2S DMA. With DataFormat=24B the HAL doubles the size
     * internally, so we pass half the buffer count. */
    HAL_I2S_Receive_DMA(&hi2s2,
                        (uint16_t *)i2s_rx_buffer,
                        AUDIO_I2S_BUFFER_SIZE / 2);

    printf("[audio] microphone DMA started\r\n");

    uint32_t notified;
    for (;;) {
        if (xTaskNotifyWait(0x00, 0xFFFFFFFF, &notified, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (notified & AUDIO_EVENT_HALF_BUFFER) {
            Process_Audio_Chunk(&i2s_rx_buffer[0]);
        }
        if (notified & AUDIO_EVENT_FULL_BUFFER) {
            Process_Audio_Chunk(&i2s_rx_buffer[AUDIO_I2S_BUFFER_SIZE / 2]);
        }
    }
}
