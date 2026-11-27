
/*
 * ================================================================
 * ONETRONIX ESP-SR VOICE RGB
 * ================================================================
 *
 * Controller : ESP32-S3 N16R8
 * Framework  : ESP-IDF 6.1
 * Language   : C++
 *
 * SPEECH ENGINE:
 *   WakeNet 9  : "Hi ESP"
 *   MultiNet 6 : English colour commands
 *
 * MICROPHONE:
 *   INMP441 digital I2S microphone
 *
 * RGB:
 *   WS2812-compatible addressable RGB pixel
 *   GPIO48
 *
 * OPERATION:
 *
 *   1. Wait for "Hi ESP".
 *   2. Activate MultiNet recognition.
 *   3. Recognize one colour command.
 *   4. Change the RGB LED.
 *   5. Return to WakeNet immediately.
 *
 * TIMEOUT:
 *   6000 milliseconds.
 *
 * INTERNET:
 *   Not required.
 *
 * HARDWARE WIRING:
 *
 *   INMP441:
 *     VDD  -> 3.3V
 *     GND  -> GND
 *     L/R  -> GND (LEFT channel)
 *     SCK  -> GPIO38 (BCLK)
 *     WS   -> GPIO39 (LRCLK)
 *     SD   -> GPIO40 (DATA OUT)
 *
 *   RGB pixel:
 *     DATA -> GPIO48
 *
 * IMPORTANT:
 *   GPIO38, GPIO39 and GPIO40 are provisional defaults.
 *   Change these definitions to match your actual wiring.
 *
 * ================================================================
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <limits.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"

#include "driver/i2s_std.h"

#include "led_strip.h"
#include "led_strip_rmt.h"

#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"

#include "esp_wn_iface.h"
#include "esp_wn_models.h"

#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"

#include "model_path.h"

// ================================================================
// 1. USER CONFIGURATION
// ================================================================

// ---------------- RGB LED ----------------

#define RGB_GPIO                48
#define RGB_LED_COUNT           1

// Brightness from 0 to 255.
#define RGB_BRIGHTNESS          70

// ---------------- INMP441 ----------------

// EDIT THESE PINS TO MATCH YOUR WIRING.

#define MIC_BCLK_GPIO           38
#define MIC_WS_GPIO             39
#define MIC_DOUT_GPIO           40

// I2S audio configuration.
#define MIC_SAMPLE_RATE         16000

// INMP441 supplies 24-bit audio in a 32-bit I2S slot.
// Right-shift 16 bits to obtain signed 16-bit PCM.
#define MIC_SAMPLE_SHIFT        16

// ---------------- MultiNet ----------------

#define COMMAND_TIMEOUT_MS      6000

// ---------------- Audio ----------------

#define AUDIO_SAMPLE_BITS       I2S_DATA_BIT_WIDTH_32BIT

// ================================================================
// 2. GLOBAL VARIABLES
// ================================================================

static const char *TAG = "ONETRONIX_SR";

static i2s_chan_handle_t mic_rx = nullptr;

static led_strip_handle_t rgb_led = nullptr;

static const esp_afe_sr_iface_t *afe_handle = nullptr;

static esp_afe_sr_data_t *afe_data = nullptr;

static srmodel_list_t *models = nullptr;

// ================================================================
// 3. RGB LED FUNCTIONS
// ================================================================

static void set_rgb(uint8_t red,
                    uint8_t green,
                    uint8_t blue)
{
    // Apply brightness scaling safely.
    red = ((uint16_t)red * RGB_BRIGHTNESS) / 255;
    green = ((uint16_t)green * RGB_BRIGHTNESS) / 255;
    blue = ((uint16_t)blue * RGB_BRIGHTNESS) / 255;

    ESP_ERROR_CHECK(
        led_strip_set_pixel(
            rgb_led,
            0,
            red,
            green,
            blue
        )
    );

    ESP_ERROR_CHECK(led_strip_refresh(rgb_led));
}

static void rgb_off()
{
    ESP_ERROR_CHECK(led_strip_clear(rgb_led));
}

static void initialize_rgb()
{
    led_strip_config_t strip_config = {};

    strip_config.strip_gpio_num = RGB_GPIO;
    strip_config.max_leds = RGB_LED_COUNT;
    strip_config.led_model = LED_MODEL_WS2812;

    // WS2812 standard GRB colour order.
    strip_config.color_component_format =
        LED_STRIP_COLOR_COMPONENT_FMT_GRB;

    strip_config.flags.invert_out = false;

    led_strip_rmt_config_t rmt_config = {};

    rmt_config.clk_src = RMT_CLK_SRC_DEFAULT;
    rmt_config.resolution_hz = 10000000;
    rmt_config.mem_block_symbols = 64;
    rmt_config.flags.with_dma = false;

    ESP_ERROR_CHECK(
        led_strip_new_rmt_device(
            &strip_config,
            &rmt_config,
            &rgb_led
        )
    );

    rgb_off();

    ESP_LOGI(TAG, "RGB pixel initialized on GPIO%d", RGB_GPIO);
}

// ================================================================
// 4. COLOUR COMMAND HANDLER
// ================================================================

static void handle_colour_command(int command_id)
{
    switch (command_id)
    {
        case 1:
            ESP_LOGI(TAG, "COLOUR: RED");
            set_rgb(255, 0, 0);
            break;

        case 2:
            ESP_LOGI(TAG, "COLOUR: GREEN");
            set_rgb(0, 255, 0);
            break;

        case 3:
            ESP_LOGI(TAG, "COLOUR: BLUE");
            set_rgb(0, 0, 255);
            break;

        case 4:
            ESP_LOGI(TAG, "COLOUR: YELLOW");
            set_rgb(255, 255, 0);
            break;

        case 5:
            ESP_LOGI(TAG, "COLOUR: PURPLE");
            set_rgb(160, 0, 255);
            break;

        case 6:
            ESP_LOGI(TAG, "COLOUR: WHITE");
            set_rgb(255, 255, 255);
            break;

        case 7:
            ESP_LOGI(TAG, "COLOUR: ORANGE");
            set_rgb(255, 90, 0);
            break;

        case 8:
            ESP_LOGI(TAG, "RGB OFF");
            rgb_off();
            break;

        default:
            ESP_LOGW(TAG, "Unknown command ID: %d", command_id);
            break;
    }
}

// ================================================================
// 5. INMP441 MICROPHONE INITIALIZATION
// ================================================================

static void initialize_microphone()
{
    // Create an I2S RX channel.
    i2s_chan_config_t channel_config =
        I2S_CHANNEL_DEFAULT_CONFIG(
            I2S_NUM_0,
            I2S_ROLE_MASTER
        );

    ESP_ERROR_CHECK(
        i2s_new_channel(
            &channel_config,
            nullptr,
            &mic_rx
        )
    );

    // Standard I2S configuration.
    i2s_std_config_t standard_config = {};

    standard_config.clk_cfg =
        I2S_STD_CLK_DEFAULT_CONFIG(MIC_SAMPLE_RATE);

    standard_config.slot_cfg =
        I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            AUDIO_SAMPLE_BITS,
            I2S_SLOT_MODE_MONO
        );

    // INMP441 L/R is connected to GND.
    // Therefore, select LEFT channel.
    standard_config.slot_cfg.slot_mask =
        I2S_STD_SLOT_LEFT;

    // GPIO assignments.
    standard_config.gpio_cfg.mclk = I2S_GPIO_UNUSED;

    standard_config.gpio_cfg.bclk =
        (gpio_num_t)MIC_BCLK_GPIO;

    standard_config.gpio_cfg.ws =
        (gpio_num_t)MIC_WS_GPIO;

    standard_config.gpio_cfg.dout = I2S_GPIO_UNUSED;

    standard_config.gpio_cfg.din =
        (gpio_num_t)MIC_DOUT_GPIO;

    standard_config.gpio_cfg.invert_flags.mclk_inv = false;
    standard_config.gpio_cfg.invert_flags.bclk_inv = false;
    standard_config.gpio_cfg.invert_flags.ws_inv = false;

    ESP_ERROR_CHECK(
        i2s_channel_init_std_mode(
            mic_rx,
            &standard_config
        )
    );

    ESP_ERROR_CHECK(i2s_channel_enable(mic_rx));

    ESP_LOGI(TAG, "INMP441 microphone initialized");
}

// ================================================================
// 6. MICROPHONE AUDIO FEED TASK
// ================================================================

static void microphone_feed_task(void *argument)
{
    esp_afe_sr_data_t *data =
        (esp_afe_sr_data_t *)argument;

    // Get required frame length from ESP-SR.
    const int chunk_size =
        afe_handle->get_feed_chunksize(data);

    const int feed_channels =
        afe_handle->get_feed_channel_num(data);

    if (feed_channels != 1)
    {
        ESP_LOGE(
            TAG,
            "Expected one microphone channel, got %d",
            feed_channels
        );

        vTaskDelete(nullptr);
        return;
    }

    // Allocate raw 32-bit and converted 16-bit buffers.
    int32_t *raw_buffer =
        (int32_t *)malloc(chunk_size * sizeof(int32_t));

    int16_t *pcm_buffer =
        (int16_t *)malloc(chunk_size * sizeof(int16_t));

    if (!raw_buffer || !pcm_buffer)
    {
        ESP_LOGE(TAG, "Microphone buffer allocation failed");

        free(raw_buffer);
        free(pcm_buffer);

        vTaskDelete(nullptr);
        return;
    }

    const size_t required_bytes =
        chunk_size * sizeof(int32_t);

    while (true)
    {
        size_t total_bytes = 0;

        // Read one complete I2S audio frame.
        while (total_bytes < required_bytes)
        {
            size_t bytes_read = 0;

            esp_err_t result = i2s_channel_read(
                mic_rx,
                (uint8_t *)raw_buffer + total_bytes,
                required_bytes - total_bytes,
                &bytes_read,
                portMAX_DELAY
            );

            if (result != ESP_OK || bytes_read == 0)
            {
                ESP_LOGE(TAG, "I2S read error");
                continue;
            }

            total_bytes += bytes_read;
        }

        // Convert INMP441 samples to signed 16-bit PCM.
        for (int i = 0; i < chunk_size; i++)
        {
            int32_t sample =
                raw_buffer[i] >> MIC_SAMPLE_SHIFT;

            if (sample > INT16_MAX)
                sample = INT16_MAX;

            if (sample < INT16_MIN)
                sample = INT16_MIN;

            pcm_buffer[i] = (int16_t)sample;
        }

        // Feed microphone audio into ESP-SR AFE.
        afe_handle->feed(data, pcm_buffer);
    }
}

// ================================================================
// 7. MULTINET COMMAND INITIALIZATION
// ================================================================

static esp_mn_iface_t *multinet = nullptr;

static model_iface_data_t *multinet_data = nullptr;

static bool initialize_multinet()
{
    // Find the selected English MultiNet model.
    char *mn_name = esp_srmodel_filter(
        models,
        ESP_MN_PREFIX,
        ESP_MN_ENGLISH
    );

    if (!mn_name)
    {
        ESP_LOGE(TAG, "English MultiNet model not found");

        return false;
    }

    ESP_LOGI(TAG, "MultiNet model: %s", mn_name);

    // Get MultiNet interface.
    multinet = esp_mn_handle_from_name(mn_name);

    if (!multinet)
    {
        ESP_LOGE(TAG, "MultiNet interface unavailable");

        return false;
    }

    // Create model instance with 6-second timeout.
    multinet_data = multinet->create(
        mn_name,
        COMMAND_TIMEOUT_MS
    );

    if (!multinet_data)
    {
        ESP_LOGE(TAG, "MultiNet model initialization failed");

        return false;
    }

    // Initialize the global command registration system.
    ESP_ERROR_CHECK(
        esp_mn_commands_alloc(
            multinet,
            multinet_data
        )
    );

    // ------------------------------------------------------------
    // REGISTER ENGLISH COMMANDS
    //
    // MultiNet6 uses grapheme/text input for these commands.
    // Command IDs are used by handle_colour_command().
    // ------------------------------------------------------------

    ESP_ERROR_CHECK(esp_mn_commands_add(1, "red"));

    ESP_ERROR_CHECK(esp_mn_commands_add(2, "green"));

    ESP_ERROR_CHECK(esp_mn_commands_add(3, "blue"));

    ESP_ERROR_CHECK(esp_mn_commands_add(4, "yellow"));

    ESP_ERROR_CHECK(esp_mn_commands_add(5, "purple"));

    ESP_ERROR_CHECK(esp_mn_commands_add(6, "white"));

    ESP_ERROR_CHECK(esp_mn_commands_add(7, "orange"));

    ESP_ERROR_CHECK(esp_mn_commands_add(8, "off"));

    // Apply the registered commands to MultiNet.
    esp_mn_error_t *errors =
        esp_mn_commands_update();

    if (errors != nullptr)
    {
        ESP_LOGE(
            TAG,
            "MultiNet command registration reported %d errors",
            errors->num
        );

        return false;
    }

    esp_mn_commands_print();

    // Verify that MultiNet and AFE use identical frame lengths.
    const int afe_chunk =
        afe_handle->get_fetch_chunksize(afe_data);

    const int mn_chunk =
        multinet->get_samp_chunksize(multinet_data);

    if (afe_chunk != mn_chunk)
    {
        ESP_LOGE(
            TAG,
            "Audio frame mismatch: AFE=%d MultiNet=%d",
            afe_chunk,
            mn_chunk
        );

        return false;
    }

    ESP_LOGI(TAG, "MultiNet ready");

    return true;
}

// ================================================================
// 8. SPEECH DETECTION TASK
// ================================================================

static void speech_detection_task(void *argument)
{
    esp_afe_sr_data_t *data =
        (esp_afe_sr_data_t *)argument;

    // Initialize MultiNet before recognition begins.
    if (!initialize_multinet())
    {
        ESP_LOGE(TAG, "Speech recognition setup failed");

        vTaskDelete(nullptr);
        return;
    }

    bool command_mode = false;

    ESP_LOGI(TAG, "================================");
    ESP_LOGI(TAG, "SYSTEM READY");
    ESP_LOGI(TAG, "Say: HI ESP");
    ESP_LOGI(TAG, "================================");

    while (true)
    {
        // Fetch audio processed by the ESP-SR AFE.
        afe_fetch_result_t *result =
            afe_handle->fetch(data);

        if (!result || result->ret_value == ESP_FAIL)
        {
            ESP_LOGE(TAG, "AFE fetch error");
            continue;
        }

        // --------------------------------------------------------
        // WAKE WORD DETECTION
        // --------------------------------------------------------

        if (!command_mode &&
            result->wakeup_state == WAKENET_DETECTED)
        {
            ESP_LOGI(TAG, "WAKE WORD DETECTED: HI ESP");

            // Reset MultiNet for a fresh command.
            multinet->clean(multinet_data);

            command_mode = true;

            ESP_LOGI(TAG, "Listening for colour command...");
        }

        // --------------------------------------------------------
        // COMMAND RECOGNITION
        // --------------------------------------------------------

        if (command_mode)
        {
            esp_mn_state_t state =
                multinet->detect(
                    multinet_data,
                    result->data
                );

            // Still listening for a command.
            if (state == ESP_MN_STATE_DETECTING)
            {
                continue;
            }

            // ----------------------------------------------------
            // SUCCESSFUL COMMAND
            // ----------------------------------------------------

            if (state == ESP_MN_STATE_DETECTED)
            {
                esp_mn_results_t *mn_result =
                    multinet->get_results(multinet_data);

                if (mn_result && mn_result->num > 0)
                {
                    const int command_id =
                        mn_result->command_id[0];

                    ESP_LOGI(
                        TAG,
                        "Recognized command ID: %d",
                        command_id
                    );

                    ESP_LOGI(
                        TAG,
                        "Recognition text: %s",
                        mn_result->string
                    );

                    // Execute the RGB command.
                    handle_colour_command(command_id);
                }
                else
                {
                    ESP_LOGW(TAG, "No valid command result");
                }

                // Reset command recognition.
                multinet->clean(multinet_data);

                // Immediately reactivate WakeNet.
                afe_handle->enable_wakenet(data);

                command_mode = false;

                ESP_LOGI(TAG, "Returned to wake-word mode");
                ESP_LOGI(TAG, "Say: HI ESP");

                continue;
            }

            // ----------------------------------------------------
            // COMMAND TIMEOUT
            // ----------------------------------------------------

            if (state == ESP_MN_STATE_TIMEOUT)
            {
                ESP_LOGW(TAG, "Command timeout");

                multinet->clean(multinet_data);

                // Return to WakeNet.
                afe_handle->enable_wakenet(data);

                command_mode = false;

                ESP_LOGI(TAG, "Waiting for HI ESP again");

                continue;
            }
        }
    }
}

// ================================================================
// 9. MAIN APPLICATION
// ================================================================

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "====================================");
    ESP_LOGI(TAG, " ONETRONIX ESP-SR VOICE RGB");
    ESP_LOGI(TAG, " ESP32-S3 N16R8");
    ESP_LOGI(TAG, "====================================");

    // ------------------------------------------------------------
    // STEP 1: Initialize RGB LED.
    // ------------------------------------------------------------

    initialize_rgb();

    // ------------------------------------------------------------
    // STEP 2: Initialize microphone.
    // ------------------------------------------------------------

    initialize_microphone();

    // ------------------------------------------------------------
    // STEP 3: Load speech models from flash partition.
    // ------------------------------------------------------------

    models = esp_srmodel_init("model");

    if (!models)
    {
        ESP_LOGE(TAG, "Cannot load speech model partition");

        return;
    }

    // ------------------------------------------------------------
    // STEP 4: Find Hi ESP WakeNet model.
    // ------------------------------------------------------------

    char *wake_model = esp_srmodel_filter(
        models,
        ESP_WN_PREFIX,
        "hiesp"
    );

    if (!wake_model)
    {
        ESP_LOGE(TAG, "Hi ESP WakeNet model unavailable");

        return;
    }

    ESP_LOGI(TAG, "WakeNet model: %s", wake_model);

    // ------------------------------------------------------------
    // STEP 5: Configure ESP-SR AFE.
    // ------------------------------------------------------------

    // "M" = one microphone channel.
    afe_config_t *afe_config =
        afe_config_init(
            "M",
            models,
            AFE_TYPE_SR,
            AFE_MODE_LOW_COST
        );

    if (!afe_config)
    {
        ESP_LOGE(TAG, "AFE configuration failed");

        return;
    }

    // Explicitly select the Hi ESP model.
    afe_config->wakenet_init = true;
    afe_config->wakenet_model_name = wake_model;

    // This project uses one microphone and no speaker reference.
    // Disable unnecessary audio-processing functions.
    afe_config->aec_init = false;
    afe_config->se_init = false;
    afe_config->ns_init = false;
    afe_config->vad_init = false;
    afe_config->agc_init = false;

    // ------------------------------------------------------------
    // STEP 6: Create AFE instance.
    // ------------------------------------------------------------

    afe_handle =

// Prefer external PSRAM for large speech-processing allocations.
afe_config->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;

        esp_afe_handle_from_config(afe_config);

    if (!afe_handle)
    {
        ESP_LOGE(TAG, "AFE interface creation failed");

        afe_config_free(afe_config);

        return;
    }

    afe_data =
        afe_handle->create_from_config(afe_config);

    afe_config_free(afe_config);

    if (!afe_data)
    {
        ESP_LOGE(TAG, "AFE instance creation failed");

        return;
    }

    // Print the active AFE pipeline.
    afe_handle->print_pipeline(afe_data);

    // ------------------------------------------------------------
    // STEP 7: Create speech detection task.
    // ------------------------------------------------------------

    BaseType_t detect_result =
        xTaskCreatePinnedToCore(
            speech_detection_task,
            "SR_DETECT",
            12288,
            afe_data,
            5,
            nullptr,
            1
        );

    if (detect_result != pdPASS)
    {
        ESP_LOGE(TAG, "Failed to create detection task");

        return;
    }

    // ------------------------------------------------------------
    // STEP 8: Create microphone feed task.
    // ------------------------------------------------------------

    BaseType_t feed_result =
        xTaskCreatePinnedToCore(
            microphone_feed_task,
            "MIC_FEED",
            6144,
            afe_data,
            5,
            nullptr,
            0
        );

    if (feed_result != pdPASS)
    {
        ESP_LOGE(TAG, "Failed to create microphone task");

        return;
    }

    ESP_LOGI(TAG, "Speech RGB application started");
}
