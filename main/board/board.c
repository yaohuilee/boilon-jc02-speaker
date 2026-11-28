#include "board.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/rtc_io.h"
#include "driver/spi_master.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_gc9301.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "render.h"

enum { STRIP = 16 };
static const char *const TAG = "jc02-board";
static const gpio_num_t power_hold = GPIO_NUM_5;
static const gpio_num_t keys[BOARD_KEYS] = {GPIO_NUM_3, GPIO_NUM_6, GPIO_NUM_7};
static esp_lcd_panel_handle_t panel;
static SemaphoreHandle_t transferred;
static uint16_t *strip;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t calibration;

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *context)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)context, &woken);
    return woken == pdTRUE;
}

static esp_err_t init_lcd(void)
{
    const ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                                      .timer_num = LEDC_TIMER_0, .freq_hz = 2000, .clk_cfg = LEDC_AUTO_CLK};
    const ledc_channel_config_t channel = {.gpio_num = GPIO_NUM_46, .speed_mode = LEDC_LOW_SPEED_MODE,
                                          .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0};
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "backlight channel");
    transferred = xSemaphoreCreateBinary();
    strip = heap_caps_malloc(LCD_WIDTH * STRIP * sizeof(*strip), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(transferred && strip, ESP_ERR_NO_MEM, TAG, "display buffer");

    const spi_bus_config_t bus = {.mosi_io_num = GPIO_NUM_40, .sclk_io_num = GPIO_NUM_41, .miso_io_num = -1,
                                  .quadwp_io_num = -1, .quadhd_io_num = -1,
                                  .data4_io_num = -1, .data5_io_num = -1, .data6_io_num = -1, .data7_io_num = -1,
                                  .max_transfer_sz = LCD_WIDTH * STRIP * sizeof(*strip)};
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "LCD SPI");
    const esp_lcd_panel_io_spi_config_t spi = {.cs_gpio_num = GPIO_NUM_9, .dc_gpio_num = GPIO_NUM_39,
                                              .spi_mode = 3, .pclk_hz = 20000000, .trans_queue_depth = 1,
                                              .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    esp_lcd_panel_io_handle_t io;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI3_HOST, &spi, &io), TAG, "panel IO");
    const esp_lcd_panel_io_callbacks_t callbacks = {.on_color_trans_done = on_color_done};
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, transferred), TAG, "panel callback");
    const esp_lcd_panel_dev_config_t config = {.reset_gpio_num = -1, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
                                               .bits_per_pixel = 16};
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_gc9309na(io, &config, &panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_invert_color(panel, false), TAG, "panel color");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, true, false), TAG, "panel orientation");
    return esp_lcd_panel_disp_on_off(panel, true);
}

static esp_err_t init_keys(void)
{
    ESP_RETURN_ON_ERROR(rtc_gpio_deinit(keys[0]), TAG, "wake pin");
    const gpio_config_t top = {.pin_bit_mask = 1ULL << keys[0], .mode = GPIO_MODE_INPUT,
                               .pull_down_en = GPIO_PULLDOWN_ENABLE};
    const gpio_config_t arrows = {.pin_bit_mask = (1ULL << keys[1]) | (1ULL << keys[2]), .mode = GPIO_MODE_INPUT,
                                  .pull_up_en = GPIO_PULLUP_ENABLE};
    ESP_RETURN_ON_ERROR(gpio_config(&top), TAG, "top key");
    return gpio_config(&arrows);
}

static void init_battery(void)
{
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    const adc_cali_curve_fitting_config_t config = {.unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_3,
                                                   .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    if (adc_oneshot_new_unit(&unit, &adc) != ESP_OK) return;
    if (adc_oneshot_config_channel(adc, ADC_CHANNEL_3, &channel) != ESP_OK ||
        adc_cali_create_scheme_curve_fitting(&config, &calibration) != ESP_OK) {
        adc_oneshot_del_unit(adc);
        adc = NULL;
    }
}

esp_err_t board_init(void)
{
    ESP_RETURN_ON_ERROR(rtc_gpio_init(power_hold), TAG, "power hold init");
    ESP_RETURN_ON_ERROR(rtc_gpio_set_level(power_hold, 1), TAG, "power on");
    ESP_RETURN_ON_ERROR(rtc_gpio_set_direction(power_hold, RTC_GPIO_MODE_OUTPUT_ONLY), TAG, "power hold direction");
    ESP_RETURN_ON_ERROR(rtc_gpio_hold_dis(power_hold), TAG, "power hold release latch");
    ESP_RETURN_ON_ERROR(init_keys(), TAG, "buttons");
    ESP_RETURN_ON_ERROR(init_lcd(), TAG, "LCD");
    init_battery();
    return ESP_OK;
}

bool board_key(unsigned key)
{
    return key < BOARD_KEYS && gpio_get_level(keys[key]) == (key == 0);
}

esp_err_t board_backlight(unsigned percent)
{
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, percent * 1023 / 100), TAG, "backlight");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

esp_err_t board_present_rows(const uint16_t *frame, int top, int bottom)
{
    for (int y = top; y < bottom; y += STRIP) {
        const int rows = bottom - y < STRIP ? bottom - y : STRIP;
        for (int i = 0; i < LCD_WIDTH * rows; ++i) strip[i] = __builtin_bswap16(frame[y * LCD_WIDTH + i]);
        ESP_RETURN_ON_ERROR(esp_lcd_panel_draw_bitmap(panel, 0, y, LCD_WIDTH, y + rows, strip), TAG, "panel write");
        ESP_RETURN_ON_FALSE(xSemaphoreTake(transferred, pdMS_TO_TICKS(200)) == pdTRUE, ESP_ERR_TIMEOUT, TAG, "panel DMA");
    }
    return ESP_OK;
}

esp_err_t board_present(const uint16_t *frame)
{
    return board_present_rows(frame, 0, LCD_HEIGHT);
}

int board_battery(void)
{
    if (!adc) return -1;
    int sum = 0;
    for (int i = 0; i < 16; ++i) {
        int value;
        if (adc_oneshot_read(adc, ADC_CHANNEL_3, &value) != ESP_OK) return -1;
        sum += value;
    }
    int mv;
    if (adc_cali_raw_to_voltage(calibration, sum / 16, &mv) != ESP_OK) return -1;
    int estimate = (mv * 3 - 3300) * 100 / 900;
    if (estimate < 0) return 0;
    return estimate > 100 ? 100 : estimate;
}

void board_sleep(void)
{
    ESP_ERROR_CHECK(board_backlight(0));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, false));
    ESP_ERROR_CHECK(rtc_gpio_hold_en(power_hold));
    ESP_ERROR_CHECK(rtc_gpio_pullup_dis(keys[0]));
    ESP_ERROR_CHECK(rtc_gpio_pulldown_en(keys[0]));
    ESP_ERROR_CHECK(esp_sleep_enable_ext0_wakeup(keys[0], 1));
    esp_deep_sleep_start();
}
