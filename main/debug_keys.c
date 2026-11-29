#include "debug_keys.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "alarm_sound.h"
#include "driver/usb_serial_jtag.h"
#include "esp_sleep.h"
#include "music.h"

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

static void handle_command(const char *line, QueueHandle_t events, const Ui *ui, const UiDisplayData *display)
{
    static const struct { const char *name; UiKey key; } keys[] = {
        {"confirm", UI_CONFIRM}, {"previous", UI_PREVIOUS},
        {"next", UI_NEXT}, {"confirm_hold", UI_CONFIRM_HOLD},
    };

    if (strcmp(line, "JC02 PING") == 0) {
        respond("OK PONG");
    } else if (strcmp(line, "JC02 STATUS") == 0) {
        char status[640];
        snprintf(status, sizeof(status),
                 "OK STATUS screen=%u focus=%u dialogue=%u radio=%u signal=%u volume=%u overlay=%u "
                 "alarms=%u prompts=%u ringing=%u snoozed=%u next_alarm=%" PRId64 " next_prompt=%" PRId64
                 " music=%u music_epoch=%" PRIu32 " track=%u tracks=%u media=%u pcm_frames=%" PRIu32
                 " photos=%u photo=%u photo_id=%" PRIu32 " photo_frame=%u fixed_album=%" PRIu32
                 " rotate=%u standby_photo=%u fixed_sample=%u gallery_confirm=%u reminder_on=%u reminder_error=%u"
                 " standby_delay=%u wake_ext0=%u music_mode=%u"
                 " alarm_volume=%u alarm_output=%u alarm_blocks=%u play_timer=%u play_until_ms=%" PRIu64
                 " radio_station=%u radio_epoch=%" PRIu32 " stations=%u",
                 (unsigned)ui->screen, ui->focus, (unsigned)ui->dialogue, (unsigned)ui->radio,
                 (unsigned)ui->signal, ui_volume(ui), (unsigned)ui->volume_overlay,
                 (unsigned)ui->prefs.alarms, (unsigned)ui->prefs.prompts,
                 (unsigned)(ui->alarm_until != 0), (unsigned)(ui->snooze_until != 0),
                 (int64_t)ui->next_alarm.at, (int64_t)ui->next_prompt.at,
                 (unsigned)ui->music, ui->music_epoch, ui->music_track,
                 ui->music_catalog ? ui->music_catalog->count : 0,
                 ui->music_catalog ? 1u + (unsigned)ui->music_catalog->state : 0u, music_pcm_frames(),
                 ui_photo_count(ui), ui->photo, ui_photo_id(ui), display->album_frame, ui->fixed_album_id,
                 ui->prefs.album_rotate, ui->prefs.standby_photo, ui->prefs.fixed_photo, ui->gallery_confirm,
                 ui->screen == UI_REMINDER && ui_reminder_enabled(ui), ui->reminder_save_failed,
                 ui->prefs.standby_delay, esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0,
                 (unsigned)ui->music_prefs.mode, ui->alarm_volume, ui_alarm_audio_level(ui),
                 alarm_sound_debug_blocks(), ui->play_timer, ui->play_until, ui->radio_station,
                 ui->radio_epoch, ui->radio_catalog->count);
        respond(status);
    } else if (strcmp(line, "JC02 MUSIC") == 0) {
        if (ui->screen != UI_LOCAL || !ui->music_catalog || ui->focus >= ui->music_catalog->count) {
            respond("ERR MUSIC NO TRACK");
        } else {
            char status[MUSIC_TITLE_BYTES + 12];
            snprintf(status, sizeof(status), "OK MUSIC %s", ui->music_catalog->titles[ui->focus]);
            respond(status);
        }
    } else if (strcmp(line, "JC02 WEB") == 0) {
        if (ui->screen != UI_WEB || !display->web_url || !ui->web_code) respond("ERR WEB CLOSED");
        else {
            char status[72];
            snprintf(status, sizeof(status), "OK WEB %s %06u", display->web_url, ui->web_code);
            respond(status);
        }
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

void debug_keys_poll(QueueHandle_t events, const Ui *ui, const UiDisplayData *display)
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
                handle_command(line, events, ui, display);
            }
            length = 0;
            discard = false;
        } else if (!discard) {
            if (length == sizeof(line) - 1 || byte < ' ' || byte > '~') discard = true;
            else line[length++] = byte;
        }
    }
}
