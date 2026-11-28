#include "debug_keys.h"

#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"

static bool enabled;

esp_err_t debug_keys_init(void)
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    const esp_err_t result = usb_serial_jtag_driver_install(&config);
    enabled = result == ESP_OK;
    return result;
}

static void respond(const char *message)
{
    printf("JC02 %s\n", message);
    fflush(stdout);
}

static void handle_command(const char *line, QueueHandle_t events, const Ui *ui)
{
    static const struct { const char *name; UiKey key; } keys[] = {
        {"confirm", UI_CONFIRM}, {"previous", UI_PREVIOUS},
        {"next", UI_NEXT}, {"confirm_hold", UI_CONFIRM_HOLD},
    };

    if (strcmp(line, "JC02 PING") == 0) {
        respond("OK PONG");
    } else if (strcmp(line, "JC02 STATUS") == 0) {
        char status[144];
        snprintf(status, sizeof(status),
                 "OK STATUS screen=%u focus=%u dialogue=%u radio=%u signal=%u volume=%u overlay=%u",
                 (unsigned)ui->screen, ui->focus, (unsigned)ui->dialogue, (unsigned)ui->radio,
                 (unsigned)ui->signal, ui_volume(ui), (unsigned)ui->volume_overlay);
        respond(status);
    } else if (strncmp(line, "JC02 KEY ", sizeof("JC02 KEY ") - 1) == 0) {
        const char *name = line + sizeof("JC02 KEY ") - 1;
        for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
            if (strcmp(name, keys[i].name) == 0) {
                respond(xQueueSend(events, &keys[i].key, 0) == pdTRUE ? "OK KEY" : "ERR BUSY");
                return;
            }
        }
        respond("ERR KEY");
    } else if (strncmp(line, "JC02 ", sizeof("JC02 ") - 1) == 0) {
        respond("ERR COMMAND");
    }
}

void debug_keys_poll(QueueHandle_t events, const Ui *ui)
{
    static char line[48];
    static size_t length;
    static bool discard;
    if (!enabled) return;

    char input[64];
    const int count = usb_serial_jtag_read_bytes(input, sizeof(input), 0);
    for (int i = 0; i < count; ++i) {
        const char byte = input[i];
        if (byte == '\r' || byte == '\n') {
            if (!discard) {
                line[length] = '\0';
                handle_command(line, events, ui);
            }
            length = 0;
            discard = false;
        } else if (!discard) {
            if (length == sizeof(line) - 1 || byte < ' ' || byte > '~') discard = true;
            else line[length++] = byte;
        }
    }
}
