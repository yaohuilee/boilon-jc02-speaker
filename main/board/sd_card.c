#include "sd_card.h"

#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdmmc_cmd.h"

static SemaphoreHandle_t lock;
static sdmmc_card_t *card;
static unsigned users;

esp_err_t sd_card_init(void)
{
    lock = xSemaphoreCreateMutex();
    return lock ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t sd_card_acquire(void)
{
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    esp_err_t result = ESP_OK;
    if (!users) {
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        host.max_freq_khz = 10000;
        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        slot.width = 1;
        slot.clk = GPIO_NUM_47;
        slot.cmd = GPIO_NUM_48;
        slot.d0 = GPIO_NUM_21;
        slot.d1 = GPIO_NUM_NC;
        slot.d3 = GPIO_NUM_NC;
        slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
        const esp_vfs_fat_mount_config_t config = {.max_files = 16};
        result = esp_vfs_fat_sdmmc_mount(SD_CARD_PATH, &host, &slot, &config, &card);
    }
    if (result == ESP_OK) ++users;
    xSemaphoreGive(lock);
    return result;
}

void sd_card_release(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    if (--users == 0) {
        esp_vfs_fat_sdcard_unmount(SD_CARD_PATH, card);
        card = NULL;
    }
    xSemaphoreGive(lock);
}
