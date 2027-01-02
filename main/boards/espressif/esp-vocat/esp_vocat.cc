#include "application.h"
#include "backlight.h"
#include "button.h"
#include "codecs/box_audio_codec.h"
#include "config.h"
#include "espvocat_lang.h"
#include "display/emote_display.h"
#include "display/lcd_display.h"
#include "esp_video.h"
#include "wifi_board.h"

#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <cinttypes>
#include <cstring>
#include <mutex>
#include "esp_idf_version.h"
#include <esp_app_desc.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <cJSON.h>
#include <wifi_manager.h>

#define ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR (ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(6, 0, 0))

#include <driver/i2c_master.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_st77916.h>
#include <cstdlib>
#include "bmi270_api.h"
#include <esp_lcd_touch_cst816s.h>
#include "i2c_bus.h"
#include "i2c_device.h"
#include "settings.h"
#include "touch.h"

#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
extern "C" {
#include "touch_button_sensor.h"
#include "touch_slider_sensor.h"
}
#endif

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "driver/temperature_sensor.h"

#define TAG "ESP-VoCat"

namespace Bmi270Motion {
static bmi270_handle_t bmi_handle_ = nullptr;

esp_err_t Initialize(i2c_bus_handle_t i2c_bus) {
    if (bmi_handle_) {
        return ESP_OK;
    }
    if (!i2c_bus) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = bmi270_sensor_create(i2c_bus, &bmi_handle_, bmi270_config_file,
                                         BMI2_GYRO_CROSS_SENS_ENABLE | BMI2_CRT_RTOSK_ENABLE);
    if (ret != ESP_OK || !bmi_handle_) {
        ESP_LOGW(TAG, "BMI270 init failed: %s", esp_err_to_name(ret));
        return ret == ESP_OK ? ESP_FAIL : ret;
    }

    const uint8_t sens_list[] = {BMI2_ACCEL};
    int8_t rslt = bmi270_sensor_enable(sens_list, 1, bmi_handle_);
    if (rslt != BMI2_OK) {
        ESP_LOGW(TAG, "BMI270 accel enable failed: %d", rslt);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "BMI270 initialized");
    return ESP_OK;
}

bool ReadAccelRaw(struct bmi2_sens_data& accel) {
    if (!bmi_handle_) {
        return false;
    }
    int8_t rslt = bmi2_get_sensor_data(&accel, bmi_handle_);
    return rslt == BMI2_OK;
}
}  // namespace Bmi270Motion

temperature_sensor_handle_t temp_sensor = NULL;
static const st77916_lcd_init_cmd_t vendor_specific_init_yysj[] = {
    {0xF0, (uint8_t[]){0x28}, 1, 0},
    {0xF2, (uint8_t[]){0x28}, 1, 0},
    {0x73, (uint8_t[]){0xF0}, 1, 0},
    {0x7C, (uint8_t[]){0xD1}, 1, 0},
    {0x83, (uint8_t[]){0xE0}, 1, 0},
    {0x84, (uint8_t[]){0x61}, 1, 0},
    {0xF2, (uint8_t[]){0x82}, 1, 0},
    {0xF0, (uint8_t[]){0x00}, 1, 0},
    {0xF0, (uint8_t[]){0x01}, 1, 0},
    {0xF1, (uint8_t[]){0x01}, 1, 0},
    {0xB0, (uint8_t[]){0x56}, 1, 0},
    {0xB1, (uint8_t[]){0x4D}, 1, 0},
    {0xB2, (uint8_t[]){0x24}, 1, 0},
    {0xB4, (uint8_t[]){0x87}, 1, 0},
    {0xB5, (uint8_t[]){0x44}, 1, 0},
    {0xB6, (uint8_t[]){0x8B}, 1, 0},
    {0xB7, (uint8_t[]){0x40}, 1, 0},
    {0xB8, (uint8_t[]){0x86}, 1, 0},
    {0xBA, (uint8_t[]){0x00}, 1, 0},
    {0xBB, (uint8_t[]){0x08}, 1, 0},
    {0xBC, (uint8_t[]){0x08}, 1, 0},
    {0xBD, (uint8_t[]){0x00}, 1, 0},
    {0xC0, (uint8_t[]){0x80}, 1, 0},
    {0xC1, (uint8_t[]){0x10}, 1, 0},
    {0xC2, (uint8_t[]){0x37}, 1, 0},
    {0xC3, (uint8_t[]){0x80}, 1, 0},
    {0xC4, (uint8_t[]){0x10}, 1, 0},
    {0xC5, (uint8_t[]){0x37}, 1, 0},
    {0xC6, (uint8_t[]){0xA9}, 1, 0},
    {0xC7, (uint8_t[]){0x41}, 1, 0},
    {0xC8, (uint8_t[]){0x01}, 1, 0},
    {0xC9, (uint8_t[]){0xA9}, 1, 0},
    {0xCA, (uint8_t[]){0x41}, 1, 0},
    {0xCB, (uint8_t[]){0x01}, 1, 0},
    {0xD0, (uint8_t[]){0x91}, 1, 0},
    {0xD1, (uint8_t[]){0x68}, 1, 0},
    {0xD2, (uint8_t[]){0x68}, 1, 0},
    {0xF5, (uint8_t[]){0x00, 0xA5}, 2, 0},
    {0xDD, (uint8_t[]){0x4F}, 1, 0},
    {0xDE, (uint8_t[]){0x4F}, 1, 0},
    {0xF1, (uint8_t[]){0x10}, 1, 0},
    {0xF0, (uint8_t[]){0x00}, 1, 0},
    {0xF0, (uint8_t[]){0x02}, 1, 0},
    {0xE0,
     (uint8_t[]){0xF0, 0x0A, 0x10, 0x09, 0x09, 0x36, 0x35, 0x33, 0x4A, 0x29, 0x15, 0x15, 0x2E,
                 0x34},
     14, 0},
    {0xE1,
     (uint8_t[]){0xF0, 0x0A, 0x0F, 0x08, 0x08, 0x05, 0x34, 0x33, 0x4A, 0x39, 0x15, 0x15, 0x2D,
                 0x33},
     14, 0},
    {0xF0, (uint8_t[]){0x10}, 1, 0},
    {0xF3, (uint8_t[]){0x10}, 1, 0},
    {0xE0, (uint8_t[]){0x07}, 1, 0},
    {0xE1, (uint8_t[]){0x00}, 1, 0},
    {0xE2, (uint8_t[]){0x00}, 1, 0},
    {0xE3, (uint8_t[]){0x00}, 1, 0},
    {0xE4, (uint8_t[]){0xE0}, 1, 0},
    {0xE5, (uint8_t[]){0x06}, 1, 0},
    {0xE6, (uint8_t[]){0x21}, 1, 0},
    {0xE7, (uint8_t[]){0x01}, 1, 0},
    {0xE8, (uint8_t[]){0x05}, 1, 0},
    {0xE9, (uint8_t[]){0x02}, 1, 0},
    {0xEA, (uint8_t[]){0xDA}, 1, 0},
    {0xEB, (uint8_t[]){0x00}, 1, 0},
    {0xEC, (uint8_t[]){0x00}, 1, 0},
    {0xED, (uint8_t[]){0x0F}, 1, 0},
    {0xEE, (uint8_t[]){0x00}, 1, 0},
    {0xEF, (uint8_t[]){0x00}, 1, 0},
    {0xF8, (uint8_t[]){0x00}, 1, 0},
    {0xF9, (uint8_t[]){0x00}, 1, 0},
    {0xFA, (uint8_t[]){0x00}, 1, 0},
    {0xFB, (uint8_t[]){0x00}, 1, 0},
    {0xFC, (uint8_t[]){0x00}, 1, 0},
    {0xFD, (uint8_t[]){0x00}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xFF, (uint8_t[]){0x00}, 1, 0},
    {0x60, (uint8_t[]){0x40}, 1, 0},
    {0x61, (uint8_t[]){0x04}, 1, 0},
    {0x62, (uint8_t[]){0x00}, 1, 0},
    {0x63, (uint8_t[]){0x42}, 1, 0},
    {0x64, (uint8_t[]){0xD9}, 1, 0},
    {0x65, (uint8_t[]){0x00}, 1, 0},
    {0x66, (uint8_t[]){0x00}, 1, 0},
    {0x67, (uint8_t[]){0x00}, 1, 0},
    {0x68, (uint8_t[]){0x00}, 1, 0},
    {0x69, (uint8_t[]){0x00}, 1, 0},
    {0x6A, (uint8_t[]){0x00}, 1, 0},
    {0x6B, (uint8_t[]){0x00}, 1, 0},
    {0x70, (uint8_t[]){0x40}, 1, 0},
    {0x71, (uint8_t[]){0x03}, 1, 0},
    {0x72, (uint8_t[]){0x00}, 1, 0},
    {0x73, (uint8_t[]){0x42}, 1, 0},
    {0x74, (uint8_t[]){0xD8}, 1, 0},
    {0x75, (uint8_t[]){0x00}, 1, 0},
    {0x76, (uint8_t[]){0x00}, 1, 0},
    {0x77, (uint8_t[]){0x00}, 1, 0},
    {0x78, (uint8_t[]){0x00}, 1, 0},
    {0x79, (uint8_t[]){0x00}, 1, 0},
    {0x7A, (uint8_t[]){0x00}, 1, 0},
    {0x7B, (uint8_t[]){0x00}, 1, 0},
    {0x80, (uint8_t[]){0x48}, 1, 0},
    {0x81, (uint8_t[]){0x00}, 1, 0},
    {0x82, (uint8_t[]){0x06}, 1, 0},
    {0x83, (uint8_t[]){0x02}, 1, 0},
    {0x84, (uint8_t[]){0xD6}, 1, 0},
    {0x85, (uint8_t[]){0x04}, 1, 0},
    {0x86, (uint8_t[]){0x00}, 1, 0},
    {0x87, (uint8_t[]){0x00}, 1, 0},
    {0x88, (uint8_t[]){0x48}, 1, 0},
    {0x89, (uint8_t[]){0x00}, 1, 0},
    {0x8A, (uint8_t[]){0x08}, 1, 0},
    {0x8B, (uint8_t[]){0x02}, 1, 0},
    {0x8C, (uint8_t[]){0xD8}, 1, 0},
    {0x8D, (uint8_t[]){0x04}, 1, 0},
    {0x8E, (uint8_t[]){0x00}, 1, 0},
    {0x8F, (uint8_t[]){0x00}, 1, 0},
    {0x90, (uint8_t[]){0x48}, 1, 0},
    {0x91, (uint8_t[]){0x00}, 1, 0},
    {0x92, (uint8_t[]){0x0A}, 1, 0},
    {0x93, (uint8_t[]){0x02}, 1, 0},
    {0x94, (uint8_t[]){0xDA}, 1, 0},
    {0x95, (uint8_t[]){0x04}, 1, 0},
    {0x96, (uint8_t[]){0x00}, 1, 0},
    {0x97, (uint8_t[]){0x00}, 1, 0},
    {0x98, (uint8_t[]){0x48}, 1, 0},
    {0x99, (uint8_t[]){0x00}, 1, 0},
    {0x9A, (uint8_t[]){0x0C}, 1, 0},
    {0x9B, (uint8_t[]){0x02}, 1, 0},
    {0x9C, (uint8_t[]){0xDC}, 1, 0},
    {0x9D, (uint8_t[]){0x04}, 1, 0},
    {0x9E, (uint8_t[]){0x00}, 1, 0},
    {0x9F, (uint8_t[]){0x00}, 1, 0},
    {0xA0, (uint8_t[]){0x48}, 1, 0},
    {0xA1, (uint8_t[]){0x00}, 1, 0},
    {0xA2, (uint8_t[]){0x05}, 1, 0},
    {0xA3, (uint8_t[]){0x02}, 1, 0},
    {0xA4, (uint8_t[]){0xD5}, 1, 0},
    {0xA5, (uint8_t[]){0x04}, 1, 0},
    {0xA6, (uint8_t[]){0x00}, 1, 0},
    {0xA7, (uint8_t[]){0x00}, 1, 0},
    {0xA8, (uint8_t[]){0x48}, 1, 0},
    {0xA9, (uint8_t[]){0x00}, 1, 0},
    {0xAA, (uint8_t[]){0x07}, 1, 0},
    {0xAB, (uint8_t[]){0x02}, 1, 0},
    {0xAC, (uint8_t[]){0xD7}, 1, 0},
    {0xAD, (uint8_t[]){0x04}, 1, 0},
    {0xAE, (uint8_t[]){0x00}, 1, 0},
    {0xAF, (uint8_t[]){0x00}, 1, 0},
    {0xB0, (uint8_t[]){0x48}, 1, 0},
    {0xB1, (uint8_t[]){0x00}, 1, 0},
    {0xB2, (uint8_t[]){0x09}, 1, 0},
    {0xB3, (uint8_t[]){0x02}, 1, 0},
    {0xB4, (uint8_t[]){0xD9}, 1, 0},
    {0xB5, (uint8_t[]){0x04}, 1, 0},
    {0xB6, (uint8_t[]){0x00}, 1, 0},
    {0xB7, (uint8_t[]){0x00}, 1, 0},
    {0xB8, (uint8_t[]){0x48}, 1, 0},
    {0xB9, (uint8_t[]){0x00}, 1, 0},
    {0xBA, (uint8_t[]){0x0B}, 1, 0},
    {0xBB, (uint8_t[]){0x02}, 1, 0},
    {0xBC, (uint8_t[]){0xDB}, 1, 0},
    {0xBD, (uint8_t[]){0x04}, 1, 0},
    {0xBE, (uint8_t[]){0x00}, 1, 0},
    {0xBF, (uint8_t[]){0x00}, 1, 0},
    {0xC0, (uint8_t[]){0x10}, 1, 0},
    {0xC1, (uint8_t[]){0x47}, 1, 0},
    {0xC2, (uint8_t[]){0x56}, 1, 0},
    {0xC3, (uint8_t[]){0x65}, 1, 0},
    {0xC4, (uint8_t[]){0x74}, 1, 0},
    {0xC5, (uint8_t[]){0x88}, 1, 0},
    {0xC6, (uint8_t[]){0x99}, 1, 0},
    {0xC7, (uint8_t[]){0x01}, 1, 0},
    {0xC8, (uint8_t[]){0xBB}, 1, 0},
    {0xC9, (uint8_t[]){0xAA}, 1, 0},
    {0xD0, (uint8_t[]){0x10}, 1, 0},
    {0xD1, (uint8_t[]){0x47}, 1, 0},
    {0xD2, (uint8_t[]){0x56}, 1, 0},
    {0xD3, (uint8_t[]){0x65}, 1, 0},
    {0xD4, (uint8_t[]){0x74}, 1, 0},
    {0xD5, (uint8_t[]){0x88}, 1, 0},
    {0xD6, (uint8_t[]){0x99}, 1, 0},
    {0xD7, (uint8_t[]){0x01}, 1, 0},
    {0xD8, (uint8_t[]){0xBB}, 1, 0},
    {0xD9, (uint8_t[]){0xAA}, 1, 0},
    {0xF3, (uint8_t[]){0x01}, 1, 0},
    {0xF0, (uint8_t[]){0x00}, 1, 0},
    {0x21, (uint8_t[]){}, 0, 0},
    {0x11, (uint8_t[]){}, 0, 0},
    {0x00, (uint8_t[]){}, 0, 120},
};
float tsens_value;
gpio_num_t AUDIO_I2S_GPIO_DIN = AUDIO_I2S_GPIO_DIN_1;
gpio_num_t AUDIO_CODEC_PA_PIN = AUDIO_CODEC_PA_PIN_1;
gpio_num_t QSPI_PIN_NUM_LCD_RST = QSPI_PIN_NUM_LCD_RST_1;
gpio_num_t TOUCH_PAD2 = TOUCH_PAD2_1;
gpio_num_t UART1_TX = UART1_TX_1;
gpio_num_t UART1_RX = UART1_RX_1;

// The PCB version is cached in RTC noinit memory so it survives every reset
// except a real power cycle. Probing after a soft reset is unreliable: the
// codec supply rail keeps residual charge (see DetectPcbVersion).
static constexpr uint32_t kPcbVersionMagic = 0x31434256;  // "VBC1"
static RTC_NOINIT_ATTR uint32_t s_pcb_version_magic;
static RTC_NOINIT_ATTR uint8_t s_pcb_version_cached;

class EspVocat;

// Battery retries run only on its worker. Touch uses one checked transfer so
// a failed sample cannot synthesize a press/release or stall other callbacks.
static esp_err_t ReadPeripheralRegs(i2c_master_dev_handle_t device, uint8_t reg, uint8_t* data,
                                    size_t length, int attempts) {
    esp_err_t error = ESP_FAIL;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        error = i2c_master_transmit_receive(device, &reg, 1, data, length, 50);
        if (error == ESP_OK)
            return ESP_OK;
        if (error != ESP_ERR_TIMEOUT && error != ESP_ERR_INVALID_RESPONSE && error != ESP_FAIL)
            break;
        if (attempt + 1 < attempts)
            vTaskDelay(pdMS_TO_TICKS(10 << attempt));
    }
    return error;
}

class Charge : public I2cDevice {
public:
    struct Diag {
        bool valid = false;
        int soc = 0;
        bool charging = false;
        bool discharging = false;
        int voltage_mv = 0;
        int current_ma = 0;
        int average_current_ma = 0;
        int remaining_mah = 0;
        int full_charge_mah = 0;
        int design_mah = 0;
        int cycles = 0;
        int soh = 0;
        uint16_t status = 0;
        uint16_t op_status = 0;
    };

    static constexpr uint8_t kRegControl = 0x00;
    static constexpr uint8_t kRegVoltage = 0x08;
    static constexpr uint8_t kRegBatteryStatus = 0x0A;
    static constexpr uint8_t kRegCurrent = 0x0C;
    static constexpr uint8_t kRegRemainingCapacity = 0x10;
    static constexpr uint8_t kRegFullChargeCapacity = 0x12;
    static constexpr uint8_t kRegAverageCurrent = 0x14;
    static constexpr uint8_t kRegCycleCount = 0x2A;
    static constexpr uint8_t kRegStateOfCharge = 0x2C;
    static constexpr uint8_t kRegStateOfHealth = 0x2E;
    static constexpr uint8_t kRegOperationStatus = 0x3A;
    static constexpr uint8_t kRegDesignCapacity = 0x3C;
    static constexpr int kChargingCurrentMa = 30;
    static constexpr uint16_t kBatteryStatusDsg = BIT0;
    static constexpr uint16_t kBatteryStatusOcvcomp = BIT9;
    static constexpr uint16_t kBatteryStatusOcvfail = BIT10;

    Charge(i2c_master_bus_handle_t i2c_bus, uint8_t addr) : I2cDevice(i2c_bus, addr) {}

    bool ReadWord(uint8_t reg, uint16_t& value) {
        uint8_t data[2] = {0};
        const esp_err_t error = ReadPeripheralRegs(i2c_device_, reg, data, sizeof(data), 3);
        if (error != ESP_OK) {
            const int64_t now = esp_timer_get_time() / 1000;
            if (now >= next_error_log_ms_) {
                ESP_LOGW(TAG, "Battery read unavailable reg=0x%02x error=%s", reg,
                         esp_err_to_name(error));
                next_error_log_ms_ = now + 10000;
            }
            return false;
        }
        value = static_cast<uint16_t>(data[0]) | (static_cast<uint16_t>(data[1]) << 8);
        return true;
    }

    bool GetSnapshot(int& level, bool& charging, bool& discharging) {
        std::lock_guard<std::mutex> lock(sample_mutex_);
        const int64_t now = esp_timer_get_time() / 1000;
        if (!sample_valid_ || now - sample_at_ms_ > 10000)
            return false;
        level = level_;
        charging = charging_;
        discharging = discharging_;
        return true;
    }

    bool GetDiagnostics(Diag& out) {
        std::lock_guard<std::mutex> lock(sample_mutex_);
        const int64_t now = esp_timer_get_time() / 1000;
        if (!sample_valid_ || now - sample_at_ms_ > 10000)
            return false;
        out.valid = true;
        out.soc = level_;
        out.charging = charging_;
        out.discharging = discharging_;
        out.voltage_mv = voltage_mv_;
        out.current_ma = current_ma_;
        out.average_current_ma = average_current_ma_;
        out.remaining_mah = remaining_mah_;
        out.full_charge_mah = full_charge_mah_;
        out.design_mah = design_mah_;
        out.cycles = cycles_;
        out.soh = soh_;
        out.status = status_;
        out.op_status = op_status_;
        return true;
    }

    // Pedir ao gauge uma nova medição de OCV (Control() 0x000C). Não apaga
    // aprendizado nem configuração; só é qualificada com corrente < C/20
    // (senão o gauge marca [OCVFAIL] e mantém o SoC atual).
    bool RequestOcv() {
        const uint8_t lo[2] = {kRegControl, 0x0C};
        const uint8_t hi[2] = {kRegControl + 1, 0x00};
        esp_err_t err = i2c_master_transmit(i2c_device_, lo, sizeof(lo), 100);
        vTaskDelay(pdMS_TO_TICKS(1));  // ≥66 µs entre pacotes (TRM 5.3)
        if (err == ESP_OK) {
            err = i2c_master_transmit(i2c_device_, hi, sizeof(hi), 100);
        }
        ESP_LOGI(TAG, "Battery OCV_CMD: %s", esp_err_to_name(err));
        return err == ESP_OK;
    }

    bool Update() {
        uint16_t level, status, average, current;
        if (!ReadWord(kRegStateOfCharge, level) || !ReadWord(kRegBatteryStatus, status) ||
            !ReadWord(kRegAverageCurrent, average) || !ReadWord(kRegCurrent, current) ||
            level > 100)
            return false;
        ESP_ERROR_CHECK(temperature_sensor_get_celsius(temp_sensor, &tsens_value));
        const int64_t now_ms = esp_timer_get_time() / 1000;
        bool diag_due = false;
        {
            std::lock_guard<std::mutex> lock(sample_mutex_);
            level_ = level;
            status_ = status;
            current_ma_ = static_cast<int16_t>(current);
            average_current_ma_ = static_cast<int16_t>(average);
            discharging_ = (status & kBatteryStatusDsg) != 0;
            // Current is a fallback: AverageCurrent can lag charger insertion.
            charging_ = !discharging_ || static_cast<int16_t>(average) > kChargingCurrentMa ||
                        static_cast<int16_t>(current) > kChargingCurrentMa;
            sample_at_ms_ = now_ms;
            sample_valid_ = true;
            if (now_ms - last_diag_ms_ >= 30000) {
                last_diag_ms_ = now_ms;
                diag_due = true;
            }
        }
        if (diag_due) {
            ReadDiagnostics();
        }
        return true;
    }

private:
    void ReadDiagnostics() {
        uint16_t v = 0, rm = 0, fcc = 0, dc = 0, cyc = 0, soh = 0, op = 0;
        const bool ok = ReadWord(kRegVoltage, v) && ReadWord(kRegRemainingCapacity, rm) &&
                        ReadWord(kRegFullChargeCapacity, fcc) && ReadWord(kRegDesignCapacity, dc) &&
                        ReadWord(kRegCycleCount, cyc) && ReadWord(kRegStateOfHealth, soh) &&
                        ReadWord(kRegOperationStatus, op);
        if (!ok) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(sample_mutex_);
            voltage_mv_ = v;
            remaining_mah_ = rm;
            full_charge_mah_ = fcc;
            design_mah_ = dc;
            cycles_ = cyc;
            soh_ = soh;
            op_status_ = op;
        }
        ESP_LOGI(TAG,
                 "BATT soc=%d%% v=%umV i=%dmA avg=%dmA rm=%u fcc=%u dc=%u cyc=%u soh=%u "
                 "st=0x%04x(ocv=%d%s fail=%d) op=0x%04x",
                 level_, v, current_ma_, average_current_ma_, rm, fcc, dc, cyc, soh, status_,
                 (status_ & kBatteryStatusOcvcomp) ? 1 : 0,
                 (status_ & kBatteryStatusOcvcomp) ? "comp" : "", 
                 (status_ & kBatteryStatusOcvfail) ? 1 : 0, op);
    }

    std::mutex sample_mutex_;
    int level_ = 0;
    bool charging_ = false;
    bool discharging_ = false;
    bool sample_valid_ = false;
    int64_t sample_at_ms_ = 0;
    int64_t next_error_log_ms_ = 0;
    int64_t last_diag_ms_ = 0;
    uint16_t status_ = 0;
    uint16_t op_status_ = 0;
    int voltage_mv_ = 0;
    int current_ma_ = 0;
    int average_current_ma_ = 0;
    int remaining_mah_ = 0;
    int full_charge_mah_ = 0;
    int design_mah_ = 0;
    int cycles_ = 0;
    int soh_ = 0;
};

class Cst816s : public I2cDevice {
public:
    struct TouchPoint_t {
        int num = 0;
        int x = -1;
        int y = -1;
    };

    enum TouchEvent { TOUCH_NONE, TOUCH_PRESS, TOUCH_RELEASE, TOUCH_HOLD };

    Cst816s(i2c_master_bus_handle_t i2c_bus, uint8_t addr) : I2cDevice(i2c_bus, addr) {
        read_buffer_ = new uint8_t[6];
        was_touched_ = false;
        press_count_ = 0;

        // Create touch interrupt semaphore
        touch_isr_mux_ = xSemaphoreCreateBinary();
        if (touch_isr_mux_ == NULL) {
            ESP_LOGE(TAG, "Failed to create touch semaphore");
        }
    }

    ~Cst816s() {
        delete[] read_buffer_;

        // Delete semaphore if it exists
        if (touch_isr_mux_ != NULL) {
            vSemaphoreDelete(touch_isr_mux_);
            touch_isr_mux_ = NULL;
        }
    }

    bool UpdateTouchPoint() {
        if (ReadPeripheralRegs(i2c_device_, 0x02, read_buffer_, 6, 1) != ESP_OK)
            return false;
        tp_.num = read_buffer_[0] & 0x0F;
        tp_.x = ((read_buffer_[1] & 0x0F) << 8) | read_buffer_[2];
        tp_.y = ((read_buffer_[3] & 0x0F) << 8) | read_buffer_[4];
        return true;
    }

    // Solta um toque preso (leitura I2C que falhou na borda de release):
    // sem isso o próximo toque vira HOLD e a tela para de responder.
    void ForceRelease() {
        was_touched_ = false;
        tp_.num = 0;
    }

    const TouchPoint_t& GetTouchPoint() { return tp_; }

    TouchEvent CheckTouchEvent() {
        bool is_touched = (tp_.num > 0);
        TouchEvent event = TOUCH_NONE;

        if (is_touched && !was_touched_) {
            // Press event (transition from not touched to touched)
            press_count_++;
            event = TOUCH_PRESS;
            ESP_LOGI(TAG, "TOUCH PRESS - count: %d, x: %d, y: %d", press_count_, tp_.x, tp_.y);
        } else if (!is_touched && was_touched_) {
            // Release event (transition from touched to not touched)
            event = TOUCH_RELEASE;
            ESP_LOGI(TAG, "TOUCH RELEASE - total presses: %d", press_count_);
        } else if (is_touched && was_touched_) {
            // Continuous touch (hold)
            event = TOUCH_HOLD;
            ESP_LOGD(TAG, "TOUCH HOLD - x: %d, y: %d", tp_.x, tp_.y);
        }

        // Update previous state
        was_touched_ = is_touched;
        return event;
    }

    int GetPressCount() const { return press_count_; }

    void ResetPressCount() { press_count_ = 0; }

    // Semaphore management methods
    SemaphoreHandle_t GetTouchSemaphore() { return touch_isr_mux_; }

    bool WaitForTouchEvent(TickType_t timeout = portMAX_DELAY) {
        if (touch_isr_mux_ != NULL) {
            return xSemaphoreTake(touch_isr_mux_, timeout) == pdTRUE;
        }
        return false;
    }

    void NotifyTouchEvent() {
        if (touch_isr_mux_ != NULL) {
            BaseType_t xHigherPriorityTaskWoken = pdFALSE;
            xSemaphoreGiveFromISR(touch_isr_mux_, &xHigherPriorityTaskWoken);
            portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
        }
    }

private:
    uint8_t* read_buffer_ = nullptr;
    TouchPoint_t tp_;

    // Touch state tracking
    bool was_touched_;
    int press_count_;

    // Touch interrupt semaphore
    SemaphoreHandle_t touch_isr_mux_;
};

class EspVocat : public WifiBoard {
private:
    i2c_master_bus_handle_t i2c_bus_;
    i2c_bus_handle_t shared_i2c_bus_handle_ = nullptr;
    Cst816s* cst816s_;
    Charge* charge_;
    Button boot_button_;
    Display* display_ = nullptr;
    PwmBacklight* backlight_ = nullptr;
    esp_timer_handle_t touchpad_timer_;
    esp_lcd_touch_handle_t tp;  // LCD touch handle
    EspVideo* camera_ = nullptr;
    TaskHandle_t charge_task_handle_ = nullptr;
    TaskHandle_t touch_task_handle_ = nullptr;
    TaskHandle_t imu_task_handle_ = nullptr;
#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
    TaskHandle_t touch_slider_task_handle_ = nullptr;
#endif
    esp_timer_handle_t emotion_reset_timer_ = nullptr;
    esp_timer_handle_t idle_ui_timer_ = nullptr;
    int idle_seconds_ = 0;
    int sleep_countdown_ = 0;
    int idle_mood_index_ = 0;
    bool screen_sleeping_ = false;
    static constexpr int kIdleSleepSeconds = 300;      // 5 min ocioso -> apaga tela
    static constexpr int kIdleAlertLeadSeconds = 6;    // alerta na tela antes de apagar
    static constexpr int kIdleMoodPeriodSeconds = 12;  // troca a expressão ociosa
    bool bmi270_ready_ = false;
    bool was_charging_ = false;
    bool battery_status_initialized_ = false;
    uint8_t low_battery_alert_mask_ = 0;
    int low_battery_plays_left_ = 0;
    int64_t next_low_battery_play_ms_ = 0;
#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
    touch_slider_handle_t touch_slider_handle_ = nullptr;
    touch_button_handle_t touch_button_handle_ = nullptr;
#endif

    static void emotion_reset_timer_callback(void* arg) {
        auto* self = static_cast<EspVocat*>(arg);
        if (self && self->display_ != nullptr) {
            self->display_->SetEmotion("neutral");
        }
    }

    static void idle_ui_timer_callback(void* arg) {
        auto* self = static_cast<EspVocat*>(arg);
        if (self != nullptr) {
            self->HandleIdleUiTick();
        }
    }

    void WakeScreenIfSleeping(bool announce = true) {
        if (!screen_sleeping_) {
            return;
        }
        screen_sleeping_ = false;
        idle_seconds_ = 0;
        sleep_countdown_ = 0;
        idle_mood_index_ = 0;
        if (display_ != nullptr) {
            display_->SetPowerSaveMode(false);  // DISPON no painel
        }
        if (backlight_ != nullptr) {
            backlight_->RestoreBrightness();
        }
        if (display_ != nullptr && announce) {
            display_->SetEmotion("happy");
            display_->ShowNotification(espvocat_i18n::str(espvocat_i18n::Str::TOAST_HERE), 2500);
        }
        ESP_LOGI(TAG, "Screen awake");
    }

    // Mantém o anel de bateria na borda sincronizado com a leitura do gauge.
    void SyncBatteryRing() {
        if (display_ == nullptr) {
            return;
        }
        int level = 0;
        bool charging = false, discharging = false;
        if (!GetBatteryLevel(level, charging, discharging)) {
            return;  // sem leitura válida: mantém o último desenho
        }
        bool full = charging && level >= 100;
        display_->SetBatteryRing(level, charging, full);
    }

    void HandleIdleUiTick() {
        // menu ou QR do modo AP aberto: não deixa a tela dormir
        auto& app = Application::GetInstance();
        const auto state = app.GetDeviceState();
        // a tela pode dormir em idle e em listening (escuta aberta, sem fala);
        // speaking/connecting/notifying mantêm a tela acesa
        const bool can_sleep = (state == kDeviceStateIdle || state == kDeviceStateListening);
        if (screen_sleeping_) {
            if (!can_sleep) {
                WakeScreenIfSleeping();
            }
            // Tela apagada: não redesenha overlay nenhum — o painel
            // está com DISPOFF e o emote parado; nada de acordar o QSPI/PSRAM
            // a cada segundo por causa do anel/slider.
            return;
        }
        // slider de volume sempre visível, sincronizado com o volume real
        SyncVolumeSlider();
        // anel de bateria na borda da tela (8 seções de 12,5%)
        SyncBatteryRing();
        if (menu_page_ >= 0 || ap_qr_active_) {
            idle_seconds_ = 0;
            sleep_countdown_ = 0;
            return;
        }
        if (!can_sleep) {
            idle_seconds_ = 0;
            sleep_countdown_ = 0;
            return;
        }
        idle_seconds_++;
        if (sleep_countdown_ > 0) {
            if (--sleep_countdown_ <= 0) {
                screen_sleeping_ = true;
                if (display_ != nullptr) {
                    // emoção estática (loop=false): a animação "sleepy" rodava
                    // a 20 fps para sempre, com o backlight já apagado
                    display_->SetEmotion("idle");
                    display_->SetPowerSaveMode(true);  // DISPOFF no painel
                }
                if (backlight_ != nullptr) {
                    backlight_->SetBrightness(0);
                }
                ESP_LOGI(TAG, "Idle %d s: screen off", idle_seconds_);
            }
            return;
        }
        if (idle_seconds_ == kIdleSleepSeconds - kIdleAlertLeadSeconds) {
            if (display_ != nullptr) {
                display_->SetEmotion("sleepy");
                display_->ShowNotification(espvocat_i18n::str(espvocat_i18n::Str::TOAST_SLEEP),
                                           kIdleAlertLeadSeconds * 1000);
            }
            sleep_countdown_ = kIdleAlertLeadSeconds;
            ESP_LOGI(TAG, "Idle %d s: preparando para dormir", idle_seconds_);
            return;
        }
        if (state == kDeviceStateIdle && idle_seconds_ % kIdleMoodPeriodSeconds == 0) {
            static const char* const moods[] = {
                "winking", "happy", "confused", "sleepy", "shocked", "neutral"
            };
            const char* mood = moods[idle_mood_index_ % (sizeof(moods) / sizeof(moods[0]))];
            idle_mood_index_++;
            if (display_ != nullptr) {
                display_->SetEmotion(mood);
            }
            ESP_LOGI(TAG, "Idle mood: %s", mood);
        }
    }

    void ShowTemporaryEmotion(const char* emotion, uint32_t duration_ms) {
        if (display_ == nullptr || emotion == nullptr) {
            return;
        }
        display_->SetEmotion(emotion);
        if (emotion_reset_timer_ != nullptr) {
            esp_timer_stop(emotion_reset_timer_);
            esp_timer_start_once(emotion_reset_timer_,
                                 static_cast<uint64_t>(duration_ms) * 1000ULL);
        }
    }

    void ShowHappyTouchFeedback() {
        static int64_t s_last_us = 0;
        constexpr int64_t kCooldownUs = 1200000;
        const int64_t now = esp_timer_get_time();
        if ((now - s_last_us) < kCooldownUs) {
            return;
        }
        s_last_us = now;
        WakeScreenIfSleeping();
        ShowTemporaryEmotion("happy", 2000);
    }

    void PlayBatteryEmotion(const char* emotion, uint32_t duration_ms) {
#if CONFIG_USE_EMOTE_MESSAGE_STYLE
        if (display_ == nullptr || emotion == nullptr) {
            return;
        }
        if (display_->InsertAnimDialog(emotion, duration_ms)) {
            return;
        }
#endif
        ShowTemporaryEmotion(emotion, duration_ms);
    }

    void StartLowBatteryAlertSequence() {
        constexpr int kMaxPlays = 3;
        constexpr int64_t kIntervalMs = 5 * 60 * 1000;

        low_battery_plays_left_ = kMaxPlays - 1;
        next_low_battery_play_ms_ = (esp_timer_get_time() / 1000) + kIntervalMs;
        PlayBatteryEmotion("low_battery", 4000);
    }

    void HandleBatteryEmotions() {
        if (charge_ == nullptr) {
            return;
        }

        int level;
        bool charging, discharging;
        if (!charge_->GetSnapshot(level, charging, discharging))
            return;
        if (!battery_status_initialized_) {
            was_charging_ = charging;
            battery_status_initialized_ = true;
        }

        // Tensão como rede de segurança: o SoC do gauge pode continuar alto
        // enquanto a célula já está abaixo de 3,5 V (sob carga), e o aviso de
        // bateria baixa só chegava depois que o aparelho já tinha morrido.
        Charge::Diag diag;
        if (!charging && charge_->GetDiagnostics(diag) && diag.voltage_mv > 0) {
            if (diag.voltage_mv <= 3300) {
                level = std::min(level, 2);
            } else if (diag.voltage_mv <= 3450) {
                level = std::min(level, 5);
            } else if (diag.voltage_mv <= 3550) {
                level = std::min(level, 10);
            }
            if (diag.voltage_mv <= 3450) {
                ESP_LOGW(TAG, "Battery LOW by voltage: %dmV (soc=%d%%)", diag.voltage_mv, level);
            }
        }

        if (charging && !was_charging_) {
            PlayBatteryEmotion("battery_connected", 4000);
            low_battery_alert_mask_ = 0;
            low_battery_plays_left_ = 0;
            next_low_battery_play_ms_ = 0;
        }
        was_charging_ = charging;

        if (charging) {
            return;
        }

        if (level > 12) {
            low_battery_alert_mask_ = 0;
            low_battery_plays_left_ = 0;
            next_low_battery_play_ms_ = 0;
            return;
        }

        const int64_t now_ms = esp_timer_get_time() / 1000;
        if (low_battery_plays_left_ > 0 && now_ms >= next_low_battery_play_ms_) {
            PlayBatteryEmotion("low_battery", 4000);
            low_battery_plays_left_--;
            if (low_battery_plays_left_ > 0) {
                next_low_battery_play_ms_ = now_ms + 5 * 60 * 1000;
            }
        }

        if (level <= 5 && (low_battery_alert_mask_ & 0x02) == 0) {
            low_battery_alert_mask_ |= 0x02;
            StartLowBatteryAlertSequence();
            return;
        }

        if (level <= 10 && (low_battery_alert_mask_ & 0x01) == 0) {
            low_battery_alert_mask_ |= 0x01;
            StartLowBatteryAlertSequence();
        }
    }

    static void battery_task(void* arg) {
        auto* self = static_cast<EspVocat*>(arg);
        while (true) {
            bool healthy = false;
            if (self != nullptr && self->charge_ != nullptr) {
                healthy = self->charge_->Update();
                if (healthy)
                    self->HandleBatteryEmotions();
            }
            vTaskDelay(pdMS_TO_TICKS(healthy ? 2000 : 5000));
        }
    }

    static void imu_event_task(void* arg) {
        auto* self = static_cast<EspVocat*>(arg);
        if (self == nullptr || !self->bmi270_ready_) {
            vTaskDelete(NULL);
            return;
        }

        struct bmi2_sens_data prev = {};
        struct bmi2_sens_data cur = {};
        bool has_prev = false;
        int64_t last_shake_ms = 0;
        constexpr int kShakeDeltaThreshold = 20000;
        constexpr int64_t kShakeCooldownMs = 2000;

        while (true) {
            if (Bmi270Motion::ReadAccelRaw(cur)) {
                if (has_prev) {
                    int dx = abs(static_cast<int>(cur.acc.x) - static_cast<int>(prev.acc.x));
                    int dy = abs(static_cast<int>(cur.acc.y) - static_cast<int>(prev.acc.y));
                    int dz = abs(static_cast<int>(cur.acc.z) - static_cast<int>(prev.acc.z));
                    int shake_score = dx + dy + dz;

                    int64_t now_ms = esp_timer_get_time() / 1000;
                    if (shake_score > kShakeDeltaThreshold &&
                        (now_ms - last_shake_ms) > kShakeCooldownMs) {
                        last_shake_ms = now_ms;
                        // "dizzy/nauseated" are not guaranteed in current assets, use supported
                        // fallback.
                        self->ShowTemporaryEmotion("confused", 1800);
                    }
                }
                prev = cur;
                has_prev = true;
            }
            vTaskDelay(pdMS_TO_TICKS(80));
        }
    }

    void InitializeI2c() {
        i2c_config_t i2c_cfg = {
            .mode = I2C_MODE_MASTER,
            .sda_io_num = AUDIO_CODEC_I2C_SDA_PIN,
            .scl_io_num = AUDIO_CODEC_I2C_SCL_PIN,
            .sda_pullup_en = true,
            .scl_pullup_en = true,
            .master =
                {
                    .clk_speed = 400000,
                },
            .clk_flags = 0,
        };
        shared_i2c_bus_handle_ = i2c_bus_create(I2C_NUM_0, &i2c_cfg);
        if (!shared_i2c_bus_handle_) {
            ESP_LOGE(TAG, "Failed to create shared I2C bus");
            ESP_ERROR_CHECK(ESP_FAIL);
        }
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0) && !CONFIG_I2C_BUS_BACKWARD_CONFIG
        i2c_bus_ = i2c_bus_get_internal_bus_handle(shared_i2c_bus_handle_);
#else
#error "ESP-VoCat board requires i2c_bus_get_internal_bus_handle() support"
#endif
        if (!i2c_bus_) {
            ESP_LOGE(TAG, "Failed to get I2C master handle");
            ESP_ERROR_CHECK(ESP_FAIL);
        }

        temperature_sensor_config_t temp_sensor_config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 50);
        ESP_ERROR_CHECK(temperature_sensor_install(&temp_sensor_config, &temp_sensor));
        ESP_ERROR_CHECK(temperature_sensor_enable(temp_sensor));
    }
    // Switch the board-level pin variables from their V1.0 defaults to the
    // V1.2 layout. Must run on every boot that resolves to V1.2, including
    // the cached path: these globals start at the _1 values and GetAudioCodec()
    // reads them long after this function has returned.
    static void ApplyV12Pins() {
        AUDIO_I2S_GPIO_DIN = AUDIO_I2S_GPIO_DIN_2;
        AUDIO_CODEC_PA_PIN = AUDIO_CODEC_PA_PIN_2;
        QSPI_PIN_NUM_LCD_RST = QSPI_PIN_NUM_LCD_RST_2;
        TOUCH_PAD2 = TOUCH_PAD2_2;
        UART1_TX = UART1_TX_2;
        UART1_RX = UART1_RX_2;
    }

    uint8_t DetectPcbVersion() {
        // Pre-set the output latch before switching the pin to output mode:
        // after an external reset the latch defaults to 0, and driving 0 on
        // GPIO48 for even a moment cuts the codec rail on V1.2, after which
        // the first touch/fuel-gauge read aborts and the device reboots. On a
        // power-on reset we deliberately start at 0 so the probe below sees an
        // unpowered (and therefore silent) V1.2 codec.
        const esp_reset_reason_t reset_reason = esp_reset_reason();
        gpio_set_level(CORDEC_POWER_CTRL, reset_reason != ESP_RST_POWERON ? 1 : 0);
        gpio_config_t gpio_conf = {.pin_bit_mask = (1ULL << CORDEC_POWER_CTRL),
                                   .mode = GPIO_MODE_OUTPUT,
                                   .pull_up_en = GPIO_PULLUP_DISABLE,
                                   .pull_down_en = GPIO_PULLDOWN_DISABLE,
                                   .intr_type = GPIO_INTR_DISABLE};
        ESP_ERROR_CHECK(gpio_config(&gpio_conf));

        // After any reset other than a real power cycle the codec rail on
        // V1.2 keeps residual charge, so the "GPIO48 low" probe below sees a
        // false ACK from ES8311 and the board is misdetected as V1.0. GPIO48
        // then stays low, the codec loses power and mic/speaker die while the
        // screen keeps working; the unpowered chips also clamp the shared I2C
        // bus and the first fuel-gauge/touch read aborts, causing a reboot
        // loop (issue #1202). Only probe on a power-on reset; every other
        // reset reuses the cached result, and the GPIO output latch (kept
        // across soft resets) keeps the codec powered in the meantime.
        if (reset_reason != ESP_RST_POWERON && s_pcb_version_magic == kPcbVersionMagic &&
            s_pcb_version_cached <= 1) {
            if (s_pcb_version_cached == 1) {
                // V1.2: the codec rail is powered from GPIO48; make sure it stays
                // on and wait for the touch controller to answer, since reads
                // against a still-powering-up chip abort the whole system.
                ESP_ERROR_CHECK(gpio_set_level(CORDEC_POWER_CTRL, 1));
                for (int i = 0; i < 10; i++) {
                    if (i2c_master_probe(i2c_bus_, 0x15, 50) == ESP_OK) {
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(200));
                }
                ApplyV12Pins();
            }
            ESP_LOGI(TAG, "PCB version %s (cached, reset reason %d)",
                     s_pcb_version_cached ? "V1.2" : "V1.0", static_cast<int>(reset_reason));
            return s_pcb_version_cached;
        }

        ESP_ERROR_CHECK(gpio_set_level(CORDEC_POWER_CTRL, 0));
        vTaskDelay(pdMS_TO_TICKS(100));

        bool codec_alive = (i2c_master_probe(i2c_bus_, 0x18, 100) == ESP_OK);
        uint8_t pcb_version = 0;
        if (codec_alive) {
            // Codec answers while GPIO48 is low: its supply is not gated by
            // GPIO48, so this is a V1.0 board.
            ESP_LOGI(TAG, "PCB version V1.0");
        } else {
            ESP_ERROR_CHECK(gpio_set_level(CORDEC_POWER_CTRL, 1));
            // V1.2: wait for the SY8088 rail and the ES8311 to come up. The
            // previous 50 ms delay was too short right after a cold boot and
            // made the probe fail, falling back to the wrong V1.0 pins.
            for (int i = 0; i < 10 && !codec_alive; i++) {
                vTaskDelay(pdMS_TO_TICKS(200));
                codec_alive = (i2c_master_probe(i2c_bus_, 0x18, 100) == ESP_OK);
            }
            if (codec_alive) {
                ESP_LOGI(TAG, "PCB version V1.2");
                pcb_version = 1;
                ApplyV12Pins();
            } else {
                // Both probes failed: leave GPIO48 high as a safe fallback. On
                // V1.0 the pin is unused; on V1.2 it keeps the codec powered so
                // an unpowered codec cannot clamp the shared I2C bus through
                // its ESD diodes and crash the system. Nothing is cached in
                // this branch, so the next boot probes again.
                ESP_LOGE(TAG, "PCB version detection error");
                return 0;
            }
        }
        s_pcb_version_magic = kPcbVersionMagic;
        s_pcb_version_cached = pcb_version;
        return pcb_version;
    }

    // ---- Slider de volume touch (faixa livre abaixo dos olhos, 360x360) ----
    // Barra alinhada com o overlay desenhado em EmoteDisplay (x 86..274,
    // y 288..316); a zona de toque é um pouco maior para facilitar o dedo.
    static bool VolumeSliderHit(int x, int y) {
        return x >= 60 && x <= 300 && y >= 266 && y <= 344;
    }

    static int VolumeStepFromTouchX(int x) {
        int v = (x - 86) * 100 / (274 - 86);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        return (v + 2) / 5 * 5;  // passos de 5% (menos gravações na NVS)
    }

    // Mantém o slider sempre visível e sincronizado com o volume real
    // (inclusive depois do AudioCodec::Start ler a NVS).
    void SyncVolumeSlider() {
        if (display_ == nullptr) {
            return;
        }
        AudioCodec* codec = GetAudioCodec();
        if (codec == nullptr) {
            return;
        }
        display_->SetVolumeSlider((codec->output_volume() + 2) / 5 * 5, true);
    }

    // Lê o touchscreen em laço enquanto o dedo está na barra (não depende de
    // interrupções de HOLD do CST816S) e aplica o volume ao soltar.
    void HandleVolumeSliderDrag(Cst816s* touchpad) {
        AudioCodec* codec = GetAudioCodec();
        if (codec == nullptr) {
            return;
        }
        // Enquanto o dedo está na barra, suspende o barge-in da ponte: mexer
        // no volume não pode ser interpretado como interrupção pelo microfone.
        Application::GetInstance().SendBargeState(false);
        WakeScreenIfSleeping(false);
        int last_step = -1;
        while (true) {
            if (!touchpad->UpdateTouchPoint()) {
                vTaskDelay(pdMS_TO_TICKS(25));
                continue;
            }
            touchpad->CheckTouchEvent();  // mantém was_touched_ coerente
            const auto& tp = touchpad->GetTouchPoint();
            if (tp.num <= 0) {
                break;  // soltou
            }
            int step = VolumeStepFromTouchX(tp.x);
            if (step != last_step) {
                last_step = step;
                codec->SetOutputVolume(step);
                if (display_ != nullptr) {
                    display_->SetVolumeSlider(step, true);
                }
                ESP_LOGI(TAG, "Volume touch: %d%%", step);
            }
            vTaskDelay(pdMS_TO_TICKS(25));
        }
        Application::GetInstance().SendBargeState(true);
        if (last_step < 0) {
            SyncVolumeSlider();
        }
    }

    static void touch_isr_callback(void* arg) {
        Cst816s* touchpad = static_cast<Cst816s*>(arg);
        if (touchpad != nullptr) {
            touchpad->NotifyTouchEvent();
        }
    }

    // ---- Menu em tela cheia (toque duplo com a tela acordada) ----
    static constexpr int kMenuHitHalf = 44;         // alvo de toque dos ícones
    static constexpr int64_t kDoubleTapWindowMs = 320;
    int menu_page_ = -1;                            // -1 escondido, 0 principal, 1 configuracoes
    bool ap_qr_active_ = false;                     // QR do modo AP + botao Voltar na tela

    void UpdateMenuOverlay() {
        if (display_ == nullptr) {
            return;
        }
        int bright = backlight_ ? backlight_->brightness() : 75;
        display_->SetMenuState(menu_page_, bright);
        display_->SetMenuLanguage(static_cast<int>(espvocat_i18n::current()));
    }

    void OpenMenu() {
        if (screen_sleeping_) {
            return;
        }
        menu_page_ = 0;
        UpdateMenuOverlay();
        ESP_LOGI(TAG, "Menu aberto (toque duplo)");
    }

    void CloseMenu() {
        if (menu_page_ < 0) {
            return;
        }
        menu_page_ = -1;
        UpdateMenuOverlay();
        ESP_LOGI(TAG, "Menu fechado");
    }

    void MenuBack() {
        if (menu_page_ == 3) {
            menu_page_ = 1;  // pagina de idiomas volta para configuracoes
            UpdateMenuOverlay();
        } else if (menu_page_ == 4 || menu_page_ == 1) {
            menu_page_ = 0;  // brilho / configuracoes voltam ao menu principal
            UpdateMenuOverlay();
        } else {
            CloseMenu();
        }
    }

    // ---- Slider de brilho (pagina 4 do menu) ----
    // Trilho desenhado em EmoteDisplay (x 70..290, y 174..202); zona de toque
    // maior para facilitar o dedo. Passos de 5% (10..100 — nunca 0, que
    // apagaria a tela e deixaria o menu invisivel).
    static bool MenuBrightnessSliderHit(int x, int y) {
        return x >= 50 && x <= 312 && y >= 148 && y <= 222;
    }

    static int BrightnessStepFromTouchX(int x) {
        int v = (x - 70) * 100 / (290 - 70);
        if (v < 10) v = 10;
        if (v > 100) v = 100;
        return (v + 2) / 5 * 5;
    }

    void PersistBrightness(int value) {
        Settings settings("display", true);
        settings.SetInt("brightness", value);
    }

    void HandleMenuBrightnessDrag(Cst816s* touchpad) {
        if (backlight_ == nullptr) {
            return;
        }
        int last_step = -1;
        while (true) {
            if (!touchpad->UpdateTouchPoint()) {
                vTaskDelay(pdMS_TO_TICKS(25));
                continue;
            }
            touchpad->CheckTouchEvent();  // mantém was_touched_ coerente
            const auto& tp = touchpad->GetTouchPoint();
            if (tp.num <= 0) {
                break;  // soltou
            }
            int step = BrightnessStepFromTouchX(tp.x);
            if (step != last_step) {
                last_step = step;
                backlight_->SetBrightness(static_cast<uint8_t>(step), false);
                if (display_ != nullptr) {
                    display_->SetMenuState(menu_page_, step);  // slider + % na hora
                }
                ESP_LOGI(TAG, "Brilho touch: %d%%", step);
            }
            vTaskDelay(pdMS_TO_TICKS(25));
        }
        if (last_step >= 0) {
            PersistBrightness(last_step);
            if (display_ != nullptr) {
                display_->SetMenuState(menu_page_, last_step);  // valor final exato
            }
        } else {
            UpdateMenuOverlay();
        }
    }

    void CycleBrightness() {
        if (backlight_ == nullptr) {
            return;
        }
        static const uint8_t levels[] = {20, 40, 60, 80, 100};
        int cur = backlight_->brightness();
        int next = levels[0];
        for (int i = 0; i < 5; ++i) {
            if (levels[i] > cur + 4) {
                next = levels[i];
                break;
            }
        }
        backlight_->SetBrightness(static_cast<uint8_t>(next), true);
        UpdateMenuOverlay();
        ESP_LOGI(TAG, "Brilho: %d%%", next);
    }

    void ShowStatusInfo() {
        if (display_ == nullptr) {
            return;
        }
        int level = -1;
        bool charging = false, discharging = false;
        bool has = GetBatteryLevel(level, charging, discharging);
        int vol = 0;
        if (AudioCodec* codec = GetAudioCodec()) {
            vol = codec->output_volume();
        }
        char buf[112];
        if (has) {
            const char* st = charging
                ? (level >= 100 ? espvocat_i18n::str(espvocat_i18n::Str::STATUS_FULL)
                                : espvocat_i18n::str(espvocat_i18n::Str::STATUS_CHARGING))
                : espvocat_i18n::str(espvocat_i18n::Str::STATUS_BATTERY);
            snprintf(buf, sizeof(buf), espvocat_i18n::str(espvocat_i18n::Str::STATUS_FMT),
                     level, st, vol);
        } else {
            snprintf(buf, sizeof(buf),
                     espvocat_i18n::str(espvocat_i18n::Str::STATUS_NO_READING), vol);
        }
        display_->ShowNotification(buf, 5000);
        ESP_LOGI(TAG, "Status: %s", buf);
    }

    // Botão de bateria do menu: força o gauge a refazer a medição de OCV
    // (Control() 0x000C) — o SoC passa a refletir a carga real da célula —
    // e mostra o status. Não bloqueia a task de toque: o worker da bateria
    // relê o gauge (≤2 s) e o anel se atualiza sozinho.
    void ResyncBatteryAndShowStatus() {
        if (charge_ != nullptr) {
            charge_->RequestOcv();
        }
        ShowStatusInfo();
    }

    void ShowVersionInfo() {
        if (display_ == nullptr) {
            return;
        }
        const esp_app_desc_t* desc = esp_app_get_description();
        char buf[112];
        snprintf(buf, sizeof(buf), "Firmware %s | IDF %s",
                 desc ? desc->version : "?", esp_get_idf_version());
        display_->ShowNotification(buf, 5000);
        ESP_LOGI(TAG, "Versao: %s", buf);
    }

    void ShowNetworkInfo() {
        if (display_ == nullptr) {
            return;
        }
        char ssid[33];
        snprintf(ssid, sizeof(ssid), "%s", espvocat_i18n::str(espvocat_i18n::Str::NET_NONE));
        int rssi = 0;
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            memcpy(ssid, ap.ssid, 32);
            ssid[32] = '\0';
            rssi = ap.rssi;
        }
        char ip[16];
        snprintf(ip, sizeof(ip), "%s", espvocat_i18n::str(espvocat_i18n::Str::NET_NO_IP));
        esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        esp_netif_ip_info_t info;
        if (netif != nullptr && esp_netif_get_ip_info(netif, &info) == ESP_OK &&
            info.ip.addr != 0) {
            esp_ip4addr_ntoa(&info.ip, ip, sizeof(ip));
        }
        char buf[128];
        snprintf(buf, sizeof(buf), espvocat_i18n::str(espvocat_i18n::Str::NET_FMT),
                 ssid, ip, rssi);
        display_->ShowNotification(buf, 6000);
        ESP_LOGI(TAG, "Rede: %s", buf);
    }

    static void wifi_qr_task(void* arg) {
        auto* board = static_cast<EspVocat*>(arg);
        auto& wm = WifiManager::GetInstance();
        std::string ssid;
        for (int i = 0; i < 100 && ssid.empty(); ++i) {
            vTaskDelay(pdMS_TO_TICKS(100));
            ssid = wm.GetApSsid();
        }
        if (!ssid.empty()) {
            vTaskDelay(pdMS_TO_TICKS(600));  // deixa o Alert do WifiBoard terminar
            std::string payload = "WIFI:T:nopass;S:" + ssid + ";;";
            std::string url = wm.GetApWebUrl();
            std::string msg = "Wi-Fi " + ssid + " | " + url;
            if (board->display_ != nullptr) {
                board->display_->ShowWifiQr(payload, msg);
                board->ap_qr_active_ = true;
                int br = board->backlight_ ? board->backlight_->brightness() : 75;
                board->display_->SetMenuState(2, br);  // botao Voltar sobre o QR
            }
            ESP_LOGI(TAG, "QR Wi-Fi exibido: %s (%s)", payload.c_str(), msg.c_str());
            // espera sair do modo AP (configurado ou cancelado no portal)
            for (int i = 0; i < 1200 && wm.IsConfigMode(); ++i) {
                vTaskDelay(pdMS_TO_TICKS(500));
            }
        }
        board->ap_qr_active_ = false;
        if (board->display_ != nullptr) {
            int br = board->backlight_ ? board->backlight_->brightness() : 75;
            board->display_->SetMenuState(-1, br);
            board->display_->HideWifiQr();
        }
        ESP_LOGI(TAG, "QR Wi-Fi encerrado");
        vTaskDelete(nullptr);
    }

    void ExitWifiProvisioning() {
        if (WifiManager::GetInstance().IsConfigMode()) {
            ESP_LOGI(TAG, "Saindo do modo AP Wi-Fi (voltar)");
            if (display_ != nullptr) {
                display_->ShowNotification(espvocat_i18n::str(espvocat_i18n::Str::LEAVING_WIFI), 2000);
            }
            WifiManager::GetInstance().StopConfigAp();
        }
    }

    void SelectLanguage(EspVocatLang lang) {
        bool changed = lang != espvocat_i18n::current();
        espvocat_i18n::store(lang);
        CloseMenu();
        ESP_LOGI(TAG, "Idioma: %s (trocou=%d)", espvocat_i18n::code(), changed);
        if (display_ != nullptr) {
            char buf[64];
            snprintf(buf, sizeof(buf),
                     espvocat_i18n::str(espvocat_i18n::Str::LANG_CHANGED_FMT),
                     espvocat_i18n::display_name());
            display_->ShowNotification(buf, 2500);
        }
        if (changed) {
            Application::GetInstance().SendLanguage(espvocat_i18n::code());
        }
    }

    void StartWifiProvisioning() {
        ESP_LOGI(TAG, "Menu: modo AP Wi-Fi + QR");
        EnterWifiConfigMode();
        xTaskCreate(wifi_qr_task, "wifi_qr", 4096, this, 3, nullptr);
    }

    void HandleMenuTap(int x, int y) {
        auto hit = [x, y](int cx, int cy) {
            return abs(x - cx) <= kMenuHitHalf && abs(y - cy) <= kMenuHitHalf;
        };
        static constexpr int kCx[3] = {98, 180, 262};
        static constexpr int kCy[3] = {98, 180, 262};
        if (menu_page_ == 0) {
            if (hit(kCx[0], kCy[0])) {
                MenuBack();  // voltar -> carinha
            } else if (hit(kCx[1], kCy[0])) {
                menu_page_ = 1;
                UpdateMenuOverlay();  // engrenagem -> configuracoes
            } else if (hit(kCx[2], kCy[0])) {
                menu_page_ = 4;  // brilho: pagina com slider + %
                UpdateMenuOverlay();
            } else if (hit(kCx[0], kCy[1])) {
                CloseMenu();
                ResyncBatteryAndShowStatus();  // bateria: ressincroniza o gauge + status
            } else if (hit(kCx[1], kCy[1])) {
                CloseMenu();
                ShowNetworkInfo();
            } else if (hit(kCx[2], kCy[1])) {
                CloseMenu();
                ShowVersionInfo();
            }
        } else if (menu_page_ == 1) {
            if (hit(kCx[0], kCy[0])) {
                MenuBack();  // volta ao menu principal
            } else if (hit(kCx[1], kCy[0])) {
                CloseMenu();
                StartWifiProvisioning();
            } else if (hit(kCx[2], kCy[0])) {
                menu_page_ = 3;  // abre a pagina de idiomas (bandeiras)
                UpdateMenuOverlay();
            }
        } else if (menu_page_ == 3) {
            if (hit(kCx[0], kCy[0])) {
                MenuBack();  // volta para configuracoes
            } else if (hit(kCx[1], kCy[0])) {
                SelectLanguage(EspVocatLang::PT);
            } else if (hit(kCx[2], kCy[0])) {
                SelectLanguage(EspVocatLang::EN);
            } else if (hit(kCx[0], kCy[1])) {
                SelectLanguage(EspVocatLang::ES);
            } else if (hit(kCx[1], kCy[1])) {
                SelectLanguage(EspVocatLang::ZH);
            }
        } else if (menu_page_ == 4) {
            if (hit(kCx[0], kCy[0])) {
                MenuBack();  // botao voltar -> menu principal
            }
        }
    }

    void HandleDoubleTap() {
        if (screen_sleeping_) {
            WakeScreenIfSleeping();
            return;
        }
        if (ap_qr_active_) {
            ExitWifiProvisioning();  // dois toques no QR = sair do modo AP
            return;
        }
        if (menu_page_ >= 0) {
            MenuBack();  // dois toques dentro do menu = voltar
        } else {
            OpenMenu();
        }
    }

    void HandleSingleTap(int x, int y) {
        if (ap_qr_active_) {
            // botao Voltar (canto superior esquerdo) sobre o QR do modo AP
            if (abs(x - 98) <= kMenuHitHalf && abs(y - 98) <= kMenuHitHalf) {
                ExitWifiProvisioning();
            }
            return;
        }
        auto& app = Application::GetInstance();
        if (menu_page_ >= 0) {
            HandleMenuTap(x, y);
            return;
        }
        WakeScreenIfSleeping();
        if (app.GetDeviceState() == kDeviceStateStarting) {
            EnterWifiConfigMode();
        } else {
            app.ToggleChatState();
        }
    }

    static void touch_event_task(void* arg) {
        Cst816s* touchpad = static_cast<Cst816s*>(arg);
        if (touchpad == nullptr) {
            ESP_LOGE(TAG, "Invalid touchpad pointer in touch_event_task");
            vTaskDelete(NULL);
            return;
        }
        auto& board = (EspVocat&)Board::GetInstance();

        bool pending_tap = false;
        int64_t pending_deadline = 0;
        int pending_x = 0, pending_y = 0;
        bool possible_double = false;
        bool press_consumed = false;
        bool pressed = false;
        int read_fail = 0;
        int64_t press_ms = 0;
        int press_x = 0, press_y = 0;

        auto handle_release = [&](int64_t now_u) {
            pressed = false;
            if (press_consumed) {
                return;
            }
            const int64_t dur = now_u - press_ms;
            if (dur < 20 || dur > 600) {
                possible_double = false;
                return;
            }
            if (possible_double) {
                possible_double = false;
                board.HandleDoubleTap();
                return;
            }
            pending_tap = true;
            pending_deadline = now_u + kDoubleTapWindowMs;
            pending_x = press_x;
            pending_y = press_y;
        };

        while (true) {
            TickType_t wait = portMAX_DELAY;
            if (pending_tap) {
                int64_t left = pending_deadline - esp_timer_get_time() / 1000;
                wait = left > 0 ? pdMS_TO_TICKS(left) : 0;
            } else if (pressed) {
                // Polling de segurança: se a borda de release se perder (ou a
                // leitura I2C falhar naquele instante) o toque não fica preso.
                wait = pdMS_TO_TICKS(60);
            }
            bool got = touchpad->WaitForTouchEvent(wait);
            const int64_t now_ms = esp_timer_get_time() / 1000;
            if (!got) {
                if (pending_tap && now_ms >= pending_deadline) {
                    pending_tap = false;
                    board.HandleSingleTap(pending_x, pending_y);
                    continue;
                }
                if (pressed) {
                    if (touchpad->UpdateTouchPoint()) {
                        read_fail = 0;
                        if (touchpad->CheckTouchEvent() == Cst816s::TOUCH_RELEASE) {
                            handle_release(now_ms);
                        }
                    } else if (++read_fail >= 3) {
                        // sem leitura confiável: solta o toque para não travar
                        read_fail = 0;
                        pressed = false;
                        pending_tap = false;
                        possible_double = false;
                        touchpad->ForceRelease();
                        ESP_LOGW(TAG, "Touch: leitura falhou, toque liberado");
                    }
                }
                continue;
            }
            read_fail = 0;
            ESP_LOGD(TAG, "Touch event, TP_PIN_NUM_INT: %d", gpio_get_level(TP_PIN_NUM_INT));
            bool read_ok = false;
            for (int attempt = 0; attempt < 3 && !(read_ok = touchpad->UpdateTouchPoint());
                 ++attempt) {
                vTaskDelay(pdMS_TO_TICKS(4));
            }
            if (!read_ok) {
                if (pressed) {
                    pressed = false;
                    pending_tap = false;
                    possible_double = false;
                    touchpad->ForceRelease();
                    ESP_LOGW(TAG, "Touch: leitura falhou no evento, toque liberado");
                }
                continue;
            }
            auto touch_event = touchpad->CheckTouchEvent();
            const auto& tp = touchpad->GetTouchPoint();

            if (touch_event == Cst816s::TOUCH_PRESS) {
                press_ms = now_ms;
                press_x = tp.x;
                press_y = tp.y;
                press_consumed = false;
                // Arrastar o slider de brilho (pagina de brilho do menu)
                if (board.menu_page_ == 4 && MenuBrightnessSliderHit(tp.x, tp.y)) {
                    press_consumed = true;
                    pending_tap = false;
                    possible_double = false;
                    board.HandleMenuBrightnessDrag(touchpad);
                    continue;
                }
                // Arrastar o slider de volume (fora do menu): consome o gesto
                if (board.menu_page_ < 0 && !board.ap_qr_active_ && VolumeSliderHit(tp.x, tp.y)) {
                    press_consumed = true;
                    pending_tap = false;
                    possible_double = false;
                    board.HandleVolumeSliderDrag(touchpad);
                    continue;
                }
                pressed = true;
                // segundo toque dentro da janela de duplo toque
                if (pending_tap && now_ms <= pending_deadline) {
                    pending_tap = false;
                    possible_double = true;
                }
            } else if (touch_event == Cst816s::TOUCH_RELEASE) {
                handle_release(now_ms);
            }
        }
    }

    void InitializeCharge() {
        charge_ = new Charge(i2c_bus_, 0x55);
        xTaskCreatePinnedToCore(battery_task, "batteryTask", 3 * 1024, this, 6,
                                &charge_task_handle_, 0);
    }

    void InitializeCst816sTouchPad() {
        cst816s_ = new Cst816s(i2c_bus_, 0x15);

        xTaskCreatePinnedToCore(touch_event_task, "touch_task", 4 * 1024, cst816s_, 5,
                                &touch_task_handle_, 1);

        const gpio_config_t int_gpio_config = {.pin_bit_mask = (1ULL << TP_PIN_NUM_INT),
                                               .mode = GPIO_MODE_INPUT,
                                               // .intr_type = GPIO_INTR_NEGEDGE
                                               .intr_type = GPIO_INTR_ANYEDGE};
        gpio_config(&int_gpio_config);
        gpio_install_isr_service(0);
        gpio_intr_enable(TP_PIN_NUM_INT);
        gpio_isr_handler_add(TP_PIN_NUM_INT, EspVocat::touch_isr_callback, cst816s_);
    }

    void InitializeBmi270() {
        esp_err_t imu_ret = Bmi270Motion::Initialize(shared_i2c_bus_handle_);
        if (imu_ret == ESP_OK) {
            bmi270_ready_ = true;
            xTaskCreatePinnedToCore(imu_event_task, "imu_task", 4 * 1024, this, 4,
                                    &imu_task_handle_, 1);
        } else {
            ESP_LOGW(TAG, "BMI270 unavailable, shake emotion disabled");
        }
    }

#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
    static uint32_t TouchChannelFromPadGpio(gpio_num_t gpio) {
        if (gpio == GPIO_NUM_NC) {
            return 0;
        }
        if (gpio >= GPIO_NUM_1 && gpio <= GPIO_NUM_14) {
            return static_cast<uint32_t>(gpio);
        }
        return 0;
    }

    static void touch_slider_event_callback(touch_slider_handle_t handle,
                                            touch_slider_event_t event, int32_t data,
                                            void* cb_arg) {
        (void)handle;
        auto* self = static_cast<EspVocat*>(cb_arg);
        if (self == nullptr || self->display_ == nullptr) {
            return;
        }
        if (event != TOUCH_SLIDER_EVENT_POSITION) {
            ESP_LOGI(TAG, "Touch slider evt=%d data=%" PRId32, static_cast<int>(event), data);
        }

        bool gesture = false;
        if (event == TOUCH_SLIDER_EVENT_LEFT_SWIPE || event == TOUCH_SLIDER_EVENT_RIGHT_SWIPE) {
            gesture = true;
        } else if (event == TOUCH_SLIDER_EVENT_RELEASE) {
            gesture = true;
        }

        if (!gesture) {
            return;
        }

        self->ShowHappyTouchFeedback();
    }

    static void touch_button_event_callback(touch_button_handle_t handle, uint32_t channel,
                                            touch_state_t state, void* cb_arg) {
        (void)handle;
        auto* self = static_cast<EspVocat*>(cb_arg);
        if (self == nullptr || self->display_ == nullptr) {
            return;
        }
        if (state == TOUCH_STATE_ACTIVE) {
            ESP_LOGI(TAG, "Touch button ACTIVE ch=%" PRIu32, channel);
            self->ShowHappyTouchFeedback();
        }
    }

    static void touch_cap_poll_task(void* arg) {
        auto* self = static_cast<EspVocat*>(arg);
        while (true) {
            if (self != nullptr) {
                if (self->touch_slider_handle_ != nullptr) {
                    touch_slider_sensor_handle_events(self->touch_slider_handle_);
                } else if (self->touch_button_handle_ != nullptr) {
                    touch_button_sensor_handle_events(self->touch_button_handle_);
                }
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    void InitializeCapacitiveTouchPads() {
        if (TOUCH_PAD1 == GPIO_NUM_NC) {
            ESP_LOGW(TAG, "Capacitive touch disabled: TOUCH_PAD1 NC");
            return;
        }

        const uint32_t ch1 = TouchChannelFromPadGpio(TOUCH_PAD1);
        if (ch1 == 0) {
            ESP_LOGW(TAG, "TOUCH_PAD1 GPIO %d is not a touch channel (expect GPIO1..GPIO14)",
                     (int)TOUCH_PAD1);
            return;
        }

        if (TOUCH_PAD2 != GPIO_NUM_NC) {
            const uint32_t ch2 = TouchChannelFromPadGpio(TOUCH_PAD2);
            if (ch2 == 0) {
                ESP_LOGW(TAG, "TOUCH_PAD2 GPIO %d is not a touch channel", (int)TOUCH_PAD2);
                return;
            }

            static uint32_t slider_ch[2];
            static float slider_thr[2];
            slider_ch[0] = ch1;
            slider_ch[1] = ch2;
            slider_thr[0] = 0.004f;
            slider_thr[1] = 0.006f;

            touch_slider_config_t sld_cfg = {
                .channel_num = 2,
                .channel_list = slider_ch,
                .channel_threshold = slider_thr,
                .channel_gold_value = nullptr,
                .debounce_times = 1,
                .filter_reset_times = 5,
                .position_range = 10000,
                .calculate_window = 2,
                .swipe_threshold = 28.f,
                .swipe_hysterisis = 22.f,
                .swipe_alpha = 0.9f,
                .skip_lowlevel_init = false,
            };
            esp_err_t err = touch_slider_sensor_create(&sld_cfg, &touch_slider_handle_,
                                                       touch_slider_event_callback, this);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "touch_slider_sensor_create failed: %s", esp_err_to_name(err));
                touch_slider_handle_ = nullptr;
                return;
            }
            xTaskCreatePinnedToCore(touch_cap_poll_task, "touch_cap", 3072, this, 3,
                                    &touch_slider_task_handle_, 1);
            ESP_LOGI(TAG, "Touch slider (PCB v1.2+): PAD1 GPIO%d ch%u, PAD2 GPIO%d ch%u",
                     (int)TOUCH_PAD1, (unsigned)slider_ch[0], (int)TOUCH_PAD2,
                     (unsigned)slider_ch[1]);
            return;
        }

        static uint32_t btn_ch[1];
        static float btn_thr[1];
        btn_ch[0] = ch1;
        btn_thr[0] = 0.004f;

        touch_button_config_t btn_cfg = {
            .channel_num = 1,
            .channel_list = btn_ch,
            .channel_threshold = btn_thr,
            .channel_gold_value = nullptr,
            .debounce_times = 2,
            .skip_lowlevel_init = false,
        };
        esp_err_t err = touch_button_sensor_create(&btn_cfg, &touch_button_handle_,
                                                   touch_button_event_callback, this);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "touch_button_sensor_create failed: %s", esp_err_to_name(err));
            touch_button_handle_ = nullptr;
            return;
        }
        xTaskCreatePinnedToCore(touch_cap_poll_task, "touch_cap", 3072, this, 3,
                                &touch_slider_task_handle_, 1);
        ESP_LOGI(TAG, "Touch button (PCB v1.0): TOUCH_PAD1 GPIO%d ch%u", (int)TOUCH_PAD1,
                 (unsigned)btn_ch[0]);
    }
#endif

    void InitializeSpi() {
        const spi_bus_config_t bus_config = TAIJIPI_ST77916_PANEL_BUS_QSPI_CONFIG(
            QSPI_PIN_NUM_LCD_PCLK, QSPI_PIN_NUM_LCD_DATA0, QSPI_PIN_NUM_LCD_DATA1,
            QSPI_PIN_NUM_LCD_DATA2, QSPI_PIN_NUM_LCD_DATA3, QSPI_LCD_H_RES * 80 * sizeof(uint16_t));
        ESP_ERROR_CHECK(spi_bus_initialize(QSPI_LCD_HOST, &bus_config, SPI_DMA_CH_AUTO));
    }

    void InitializeSt77916Display(uint8_t pcb_version) {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;

        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = QSPI_PIN_NUM_LCD_CS;
        io_config.dc_gpio_num = GPIO_NUM_NC;
        io_config.spi_mode = 0;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 32;
        io_config.lcd_param_bits = 8;
        io_config.flags.quad_mode = true;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)QSPI_LCD_HOST,
                                                 &io_config, &panel_io));
        st77916_vendor_config_t vendor_config = {
            .init_cmds = vendor_specific_init_yysj,
            .init_cmds_size = sizeof(vendor_specific_init_yysj) / sizeof(st77916_lcd_init_cmd_t),
            .flags =
                {
                    .use_qspi_interface = 1,
                },
        };
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = QSPI_PIN_NUM_LCD_RST;
        panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
        panel_config.bits_per_pixel = QSPI_LCD_BIT_PER_PIXEL;
        panel_config.flags.reset_active_high = pcb_version;
        panel_config.vendor_config = &vendor_config;
        ESP_ERROR_CHECK(esp_lcd_new_panel_st77916(panel_io, &panel_config, &panel));

        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_disp_on_off(panel, true);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);

#if CONFIG_USE_EMOTE_MESSAGE_STYLE
        display_ = new emote::EmoteDisplay(panel, panel_io, DISPLAY_WIDTH, DISPLAY_HEIGHT);
#else
        display_ = new SpiLcdDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                     DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X,
                                     DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
#endif
        backlight_ = new PwmBacklight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        backlight_->RestoreBrightness();
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            WakeScreenIfSleeping();
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                ESP_LOGI(TAG, "Boot button pressed, enter WiFi configuration mode");
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        gpio_config_t power_gpio_config = {
            .pin_bit_mask = (BIT64(POWER_CTRL)),
            .mode = GPIO_MODE_OUTPUT,

        };
        ESP_ERROR_CHECK(gpio_config(&power_gpio_config));

        gpio_set_level(POWER_CTRL, 0);
    }

#ifdef CONFIG_ESP_VIDEO_ENABLE_USB_UVC_VIDEO_DEVICE
    void InitializeCamera() {
        esp_video_init_usb_uvc_config_t usb_uvc_config = {
            .uvc =
                {
                    .uvc_dev_num = 1,
                    .task_stack = 4096,
                    .task_priority = 5,
                    .task_affinity = -1,
                },
            .usb =
                {
                    .init_usb_host_lib = true,
                    .task_stack = 4096,
                    .task_priority = 5,
                    .task_affinity = -1,
                },
        };

        esp_video_init_config_t video_config = {
            .usb_uvc = &usb_uvc_config,
        };

        camera_ = new EspVideo(video_config);
    }
#endif  // CONFIG_ESP_VIDEO_ENABLE_USB_UVC_VIDEO_DEVICE

public:
    ~EspVocat() {
        // Stop tasks
        if (charge_task_handle_ != nullptr) {
            vTaskDelete(charge_task_handle_);
        }
        if (touch_task_handle_ != nullptr) {
            vTaskDelete(touch_task_handle_);
        }
        if (imu_task_handle_ != nullptr) {
            vTaskDelete(imu_task_handle_);
        }
#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
        if (touch_slider_task_handle_ != nullptr) {
            vTaskDelete(touch_slider_task_handle_);
            touch_slider_task_handle_ = nullptr;
        }
        if (touch_slider_handle_ != nullptr) {
            touch_slider_sensor_delete(touch_slider_handle_);
            touch_slider_handle_ = nullptr;
        }
        if (touch_button_handle_ != nullptr) {
            touch_button_sensor_delete(touch_button_handle_);
            touch_button_handle_ = nullptr;
        }
#endif

        // Delete objects
        delete charge_;
        delete cst816s_;
        delete display_;
        // Note: backlight_ (PwmBacklight) and camera_ (EspVideo) are not deleted here
        // because their base classes (Backlight, Camera) don't have virtual destructors.
        // Since EspVocat is a singleton that lives for the device lifetime, this is acceptable.

        // Remove GPIO ISR handler
        gpio_isr_handler_remove(TP_PIN_NUM_INT);
        if (emotion_reset_timer_ != nullptr) {
            esp_timer_stop(emotion_reset_timer_);
            esp_timer_delete(emotion_reset_timer_);
            emotion_reset_timer_ = nullptr;
        }
        if (idle_ui_timer_ != nullptr) {
            esp_timer_stop(idle_ui_timer_);
            esp_timer_delete(idle_ui_timer_);
            idle_ui_timer_ = nullptr;
        }

        // Disable temperature sensor
        if (temp_sensor != NULL) {
            temperature_sensor_disable(temp_sensor);
            temperature_sensor_uninstall(temp_sensor);
            temp_sensor = NULL;
        }
    }

    EspVocat() : boot_button_(BOOT_BUTTON_GPIO) {
        espvocat_i18n::load();
        const esp_timer_create_args_t emotion_timer_args = {
            .callback = &EspVocat::emotion_reset_timer_callback,
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "emotion_rst",
            .skip_unhandled_events = true,
        };
        ESP_ERROR_CHECK(esp_timer_create(&emotion_timer_args, &emotion_reset_timer_));

        InitializeI2c();
        uint8_t pcb_version = DetectPcbVersion();
        InitializeCharge();
        InitializeCst816sTouchPad();
        InitializeBmi270();

        InitializeSpi();
        InitializeSt77916Display(pcb_version);
        InitializeButtons();
        const esp_timer_create_args_t idle_ui_timer_args = {
            .callback = &EspVocat::idle_ui_timer_callback,
            .arg = this,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "idle_ui",
            .skip_unhandled_events = true,
        };
        ESP_ERROR_CHECK(esp_timer_create(&idle_ui_timer_args, &idle_ui_timer_));
        ESP_ERROR_CHECK(esp_timer_start_periodic(idle_ui_timer_, 1000000));
#if ESP_VOCAT_ENABLE_CAP_TOUCH_SENSOR
        InitializeCapacitiveTouchPads();
#endif
#ifdef CONFIG_ESP_VIDEO_ENABLE_USB_UVC_VIDEO_DEVICE
        InitializeCamera();
#endif  // CONFIG_ESP_VIDEO_ENABLE_USB_UVC_VIDEO_DEVICE
    }

    virtual AudioCodec* GetAudioCodec() override {
        static BoxAudioCodec audio_codec(
            i2c_bus_, AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE, AUDIO_I2S_GPIO_MCLK,
            AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN,
            AUDIO_CODEC_PA_PIN, AUDIO_CODEC_ES8311_ADDR, AUDIO_CODEC_ES7210_ADDR,
            AUDIO_INPUT_REFERENCE);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override { return display_; }

    Cst816s* GetTouchpad() { return cst816s_; }

    virtual Backlight* GetBacklight() override { return backlight_; }

    virtual Camera* GetCamera() override { return camera_; }

    virtual bool GetBatteryLevel(int& level, bool& charging, bool& discharging) override {
        if (charge_ == nullptr) {
            return false;
        }
        return charge_->GetSnapshot(level, charging, discharging);
    }

    // Acrescenta ao /device/status os números do gauge (tensão, corrente,
    // capacidades) — usados para diagnóstico e para medir o consumo real.
    virtual std::string GetDeviceStatusJson() override {
        std::string base = WifiBoard::GetDeviceStatusJson();
        Charge::Diag d;
        if (charge_ == nullptr || !charge_->GetDiagnostics(d)) {
            return base;
        }
        cJSON* root = cJSON_Parse(base.c_str());
        if (root == nullptr) {
            return base;
        }
        cJSON* battery = cJSON_GetObjectItem(root, "battery");
        if (!cJSON_IsObject(battery)) {
            battery = cJSON_AddObjectToObject(root, "battery");
        }
        if (battery != nullptr) {
            cJSON_AddNumberToObject(battery, "soc", d.soc);
            cJSON_AddNumberToObject(battery, "voltage_mv", d.voltage_mv);
            cJSON_AddNumberToObject(battery, "current_ma", d.current_ma);
            cJSON_AddNumberToObject(battery, "avg_current_ma", d.average_current_ma);
            cJSON_AddNumberToObject(battery, "remaining_mah", d.remaining_mah);
            cJSON_AddNumberToObject(battery, "full_charge_mah", d.full_charge_mah);
            cJSON_AddNumberToObject(battery, "design_mah", d.design_mah);
            cJSON_AddNumberToObject(battery, "cycles", d.cycles);
            cJSON_AddNumberToObject(battery, "soh", d.soh);
            cJSON_AddNumberToObject(battery, "status_flags", d.status);
            cJSON_AddNumberToObject(battery, "op_status", d.op_status);
        }
        // Diagnóstico do WiFi: o rótulo "weak" é só uma faixa; aqui vai o
        // dBm real, canal e BSSID (para saber se pegou um nó distante da mesh).
        cJSON* network = cJSON_GetObjectItem(root, "network");
        if (cJSON_IsObject(network)) {
            wifi_ap_record_t ap = {};
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                cJSON_AddNumberToObject(network, "rssi", ap.rssi);
                cJSON_AddNumberToObject(network, "channel", ap.primary);
                char bssid[18];
                snprintf(bssid, sizeof(bssid), "%02x:%02x:%02x:%02x:%02x:%02x",
                         ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4],
                         ap.bssid[5]);
                cJSON_AddStringToObject(network, "bssid", bssid);
            }
            auto& wifi = WifiManager::GetInstance();
            cJSON_AddStringToObject(network, "ip", wifi.GetIpAddress().c_str());
        }
        char* out = cJSON_PrintUnformatted(root);
        std::string result = out != nullptr ? std::string(out) : base;
        if (out != nullptr) {
            cJSON_free(out);
        }
        cJSON_Delete(root);
        return result;
    }
};

DECLARE_BOARD(EspVocat);
