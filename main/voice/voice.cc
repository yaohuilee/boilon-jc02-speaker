#include "voice.h"
#include "binding.h"
#include "audio_service.h"
#include "device_tools.h"
#include "protocol/mqtt_protocol.h"
#include "protocol/websocket_protocol.h"
#include "audio.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>

#include "esp_log.h"
#include "esp_network.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr char tag[] = "jc02-voice";
constexpr size_t max_packets = 80;
// AudioService has a separate 24 KiB Opus task.
constexpr size_t voice_stack_bytes = 16 * 1024;
struct Command {
    uint32_t session = 0;
    UiVoiceAction action = UI_VOICE_NONE;
};
struct Status {
    uint32_t session = 0;
    UiDialogue state = AI_IDLE;
    char code[UI_VOICE_CODE_SIZE]{};
    UiVoiceCaptions captions{};
};
std::mutex mailbox;
Command command;
bool page_open;
uint32_t page_generation;
Status status;
std::deque<std::function<void()>> deferred;
std::atomic<unsigned> volume{50};
TaskHandle_t worker;

TickType_t elapsed(TickType_t since)
{
    return xTaskGetTickCount() - since;
}

void wait_ms(unsigned ms)
{
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ms));
}

Command current_command()
{
    const std::lock_guard lock(mailbox);
    return command;
}

bool active(uint32_t session)
{
    const auto current = current_command();
    return current.session == session && current.action != UI_VOICE_CANCEL;
}

bool page_active(uint32_t generation)
{
    const std::lock_guard lock(mailbox);
    return page_open && page_generation == generation;
}

bool take_finish(uint32_t session)
{
    const std::lock_guard lock(mailbox);
    if (command.session != session || command.action != UI_VOICE_FINISH) return false;
    command.action = UI_VOICE_NONE;
    return true;
}

void publish(uint32_t session, UiDialogue state, const std::string& code = {})
{
    const std::lock_guard lock(mailbox);
    if (command.session != session || command.action == UI_VOICE_CANCEL) return;
    if (status.session != session || status.state != state) {
        constexpr const char* names[] = {"idle", "connecting", "binding", "listening",
                                         "thinking", "reply", "offline", "error"};
        ESP_LOGI(tag, "Session %lu: %s", static_cast<unsigned long>(session), names[state]);
    }
    if (status.session != session) status = {};
    status.session = session;
    status.state = state;
    memset(status.code, 0, sizeof(status.code));
    memcpy(status.code, code.data(), std::min(code.size(), sizeof(status.code) - 1));
}

void publish_caption(uint32_t session, const std::string& text, bool assistant)
{
    const std::lock_guard lock(mailbox);
    if (status.session != session || command.session != session || command.action == UI_VOICE_CANCEL) return;
    char* target = assistant ? status.captions.assistant : status.captions.user;
    memcpy(target, text.c_str(), text.size() + 1);
    if (!assistant) status.captions.assistant[0] = 0;
}

void run_deferred()
{
    std::deque<std::function<void()>> actions;
    {
        const std::lock_guard lock(mailbox);
        actions.swap(deferred);
    }
    for (auto& action : actions) action();
}

bool get_configuration(uint32_t session, VoiceIdentity& id, VoiceConfiguration& config)
{
    if (!voice_identity(id)) return false;
    const auto start = xTaskGetTickCount();
    // HTTPS certificate validation needs the clock set by the existing SNTP service.
    while (time(nullptr) < 1700000000 && active(session) && elapsed(start) < pdMS_TO_TICKS(15000)) wait_ms(250);
    bool waiting_for_binding = false;
    auto code_updated = xTaskGetTickCount();
    while (active(session)) {
        if (waiting_for_binding && elapsed(code_updated) > pdMS_TO_TICKS(300000)) return false;
        VoiceConfiguration fresh;
        if (!active(session) || !voice_configuration(id, fresh)) return false;
        config = std::move(fresh);
        if (config.activation_code.empty() && config.challenge.empty()) return true;
        if (!waiting_for_binding) {
            waiting_for_binding = true;
            code_updated = xTaskGetTickCount();
        }
        publish(session, AI_BINDING, config.activation_code);
        if (!active(session)) return false;
        if (!config.challenge.empty()) {
            const auto result = voice_activate(id, config.challenge);
            if (result == Activation::Bound) {
                publish(session, AI_CONNECTING);
                wait_ms(250);
                continue;
            }
        }
        wait_ms(2000);
    }
    return false;
}

enum class EventKind { Transcript, ReplyStart, Sentence, ReplyStop, Closed, Failed, Mcp };
struct Event {
    EventKind kind;
    std::string text;
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> payload{nullptr, cJSON_Delete};
};

std::string caption_text(const cJSON* json)
{
    const auto* item = cJSON_GetObjectItemCaseSensitive(json, "text");
    if (!cJSON_IsString(item)) return {};
    const auto* value = item->valuestring;
    size_t length = strnlen(value, UI_VOICE_TEXT_SIZE);
    const bool truncated = length == UI_VOICE_TEXT_SIZE;
    if (truncated) {
        length -= sizeof("…");
        while ((static_cast<unsigned char>(value[length]) & 0xc0) == 0x80) --length;
    }
    std::string text(value, length);
    for (auto& ch : text) if (static_cast<unsigned char>(ch) < 32) ch = ' ';
    if (truncated) text += "…";
    const auto start = text.find_first_not_of(' ');
    return start == std::string::npos ? std::string{} : text.substr(start, text.find_last_not_of(' ') - start + 1);
}

class Inbox {
public:
    void event(EventKind kind, std::string text = {})
    {
        const std::lock_guard lock(mutex_);
        const size_t limit = kind == EventKind::Sentence ? 12 : 16;
        if (events_.size() < limit) events_.push_back({kind, std::move(text)});
        xTaskNotifyGive(worker);
    }

    void mcp(const cJSON* payload, const cJSON* session)
    {
        const std::lock_guard lock(mutex_);
        if (events_.size() >= 16) return;
        Event request{.kind = EventKind::Mcp, .text = {}};
        if (cJSON_IsString(session)) request.text = session->valuestring;
        request.payload.reset(cJSON_Duplicate(payload, true));
        if (!request.payload) return;
        events_.push_back(std::move(request));
        xTaskNotifyGive(worker);
    }

    void audio(std::unique_ptr<AudioStreamPacket> packet)
    {
        const std::lock_guard lock(mutex_);
        if (packets_.size() < max_packets) packets_.push_back(std::move(packet));
        xTaskNotifyGive(worker);
    }

    std::deque<Event> events()
    {
        std::deque<Event> output;
        const std::lock_guard lock(mutex_);
        output.swap(events_);
        return output;
    }

    std::unique_ptr<AudioStreamPacket> packet()
    {
        const std::lock_guard lock(mutex_);
        if (packets_.empty()) return {};
        auto output = std::move(packets_.front());
        packets_.pop_front();
        return output;
    }

    bool has_audio()
    {
        const std::lock_guard lock(mutex_);
        return !packets_.empty();
    }

    void clear()
    {
        const std::lock_guard lock(mutex_);
        std::erase_if(events_, [](const Event& event) {
            return event.kind != EventKind::Mcp || !event.text.empty();
        });
        packets_.clear();
    }

private:
    std::mutex mutex_;
    std::deque<Event> events_;
    std::deque<std::unique_ptr<AudioStreamPacket>> packets_;
};

void attach(Protocol& protocol, Inbox& inbox)
{
    protocol.OnIncomingAudio([&inbox](auto packet) { inbox.audio(std::move(packet)); });
    protocol.OnIncomingJson([&inbox](const cJSON* json) {
        const auto* type = cJSON_GetObjectItemCaseSensitive(json, "type");
        if (!cJSON_IsString(type)) return;
        if (strcmp(type->valuestring, "error") == 0) {
            inbox.event(EventKind::Failed);
        } else if (strcmp(type->valuestring, "stt") == 0) {
            inbox.event(EventKind::Transcript, caption_text(json));
        } else if (strcmp(type->valuestring, "mcp") == 0) {
            const auto* payload = cJSON_GetObjectItemCaseSensitive(json, "payload");
            if (cJSON_IsObject(payload)) inbox.mcp(payload, cJSON_GetObjectItemCaseSensitive(json, "session_id"));
        } else if (strcmp(type->valuestring, "tts") == 0) {
            const auto* state = cJSON_GetObjectItemCaseSensitive(json, "state");
            if (!cJSON_IsString(state)) return;
            if (strcmp(state->valuestring, "start") == 0) inbox.event(EventKind::ReplyStart);
            else if (strcmp(state->valuestring, "stop") == 0) inbox.event(EventKind::ReplyStop);
            else if (strcmp(state->valuestring, "sentence_start") == 0) {
                auto text = caption_text(json);
                if (!text.empty()) inbox.event(EventKind::Sentence, std::move(text));
            }
        }
    });
    protocol.OnAudioChannelClosed([&inbox] { inbox.event(EventKind::Closed); });
    protocol.OnDisconnected([&inbox] { inbox.event(EventKind::Failed); });
    protocol.OnNetworkError([&inbox](const std::string&) { inbox.event(EventKind::Failed); });
}

void handle_mcp(Protocol& protocol, const Event& event, uint32_t session)
{
    if ((!event.text.empty() && (!session || event.text != protocol.session_id())) ||
        (session && !active(session))) return;
    const auto response = device_tools_handle(event.payload.get(), session);
    if (!response.empty() && (!session || active(session))) protocol.SendMcpMessage(response, event.text);
}

class AudioClaim {
public:
    ~AudioClaim() { if (held_) board_audio_stop(BOARD_AUDIO_VOICE); }
    bool start(uint32_t session)
    {
        const auto since = xTaskGetTickCount();
        while (active(session) && elapsed(since) < pdMS_TO_TICKS(2000)) {
            const auto result = board_audio_start(BOARD_AUDIO_VOICE, 0);
            if (result == ESP_OK) return held_ = true;
            if (result != ESP_ERR_TIMEOUT) return false;
            wait_ms(25);
        }
        return false;
    }

private:
    bool held_ = false;
};

bool exchange(uint32_t session, Protocol& protocol, Inbox& inbox)
{
    AudioClaim claim;
    std::atomic_bool audio_error{false}, first_output{false}, playback_drained{true};
    AudioService audio;
    if (!claim.start(session) || !audio.Start({
        .on_send_queue_available = [] { xTaskNotifyGive(worker); },
        .on_playback = [&first_output] {
            if (!first_output.exchange(true)) xTaskNotifyGive(worker);
        },
        .on_playback_drained = [&playback_drained] {
            playback_drained.store(true);
            xTaskNotifyGive(worker);
        },
        .on_error = [&audio_error] {
            audio_error.store(true);
            xTaskNotifyGive(worker);
        },
        .output_volume = [] { return volume.load(); },
    })) return false;
    if (!protocol.SendStartListening(kListeningModeAutoStop)) return false;
    audio.EnableVoiceProcessing(true);
    UiDialogue state = AI_LISTEN;
    publish(session, state);
    auto changed = xTaskGetTickCount();
    bool finished = false, closed = false, played_reply = false;
    std::string reply_sentence;
    std::unique_ptr<AudioStreamPacket> pending;
    const auto change = [&](UiDialogue next) {
        state = next;
        changed = xTaskGetTickCount();
        audio.EnableVoiceProcessing(next == AI_LISTEN);
        publish(session, next);
    };
    while (active(session)) {
        if (audio_error.load()) return false;
        run_deferred();
        protocol.ProcessPending();
        for (auto& event : inbox.events()) {
            switch (event.kind) {
            case EventKind::Transcript:
                if (state != AI_REPLY && !event.text.empty()) {
                    publish_caption(session, event.text, false);
                    if (state == AI_LISTEN) change(AI_THINK);
                }
                break;
            case EventKind::ReplyStart:
                finished = false;
                // TTS start can arrive with the transcript. Keep the display
                // on thinking until decoded speech is sent to the speaker.
                if (state == AI_LISTEN) change(AI_THINK);
                state = AI_REPLY;
                changed = xTaskGetTickCount();
                break;
            case EventKind::Sentence:
                reply_sentence = std::move(event.text);
                if (played_reply) publish_caption(session, reply_sentence, true);
                break;
            case EventKind::ReplyStop:
                finished = true;
                break;
            case EventKind::Closed:
                closed = true;
                break;
            case EventKind::Failed:
                return false;
            case EventKind::Mcp:
                if (!closed) handle_mcp(protocol, event, session);
                break;
            }
        }
        const bool finish_requested = take_finish(session);
        if (state == AI_LISTEN) {
            // Auto-stop lets the server detect the end of speech or close the session.
            if (closed) return true;
            if (!protocol.IsAudioChannelOpened()) return protocol.IsTimeout();
            while (active(session)) {
                auto packet = audio.PopPacketFromSendQueue();
                if (!packet) break;
                if (!protocol.SendAudio(std::move(packet))) return false;
            }
            if (!active(session)) break;
            if (finish_requested) {
                if (!protocol.SendStopListening()) return false;
                change(AI_THINK);
            }
        } else if (state == AI_REPLY) {
            if (!played_reply && first_output.load()) {
                played_reply = true;
                if (!reply_sentence.empty()) publish_caption(session, reply_sentence, true);
                publish(session, AI_REPLY);
                ESP_LOGI(tag, "First reply audio written to ES8311");
            }
            while (active(session)) {
                if (!pending) pending = inbox.packet();
                if (!pending) break;
                playback_drained.store(false);
                if (!audio.PushPacketToDecodeQueue(pending)) break;
                changed = xTaskGetTickCount();
            }
            if ((finished || closed) && !pending && !inbox.has_audio() &&
                playback_drained.load() && audio.IsPlaybackIdle()) {
                if (!played_reply && closed) return true;
                if (played_reply) {
                    if (!active(session)) break;
                    if (board_audio_wait_voice_drain() != ESP_OK) return false;
                    // MQTT control and UDP audio arrive on separate callbacks.
                    run_deferred();
                    if (inbox.has_audio()) continue;
                    if (!active(session)) break;
                    if (closed || !protocol.IsAudioChannelOpened()) return true;
                    take_finish(session);
                    if (!protocol.SendStartListening(kListeningModeAutoStop)) return false;
                    finished = played_reply = false;
                    reply_sentence.clear();
                    first_output.store(false);
                    change(AI_LISTEN);
                    continue;
                }
            }
            if (elapsed(changed) > pdMS_TO_TICKS(20000)) return false;
        } else {
            if (closed) return true;
            if (elapsed(changed) > pdMS_TO_TICKS(20000)) return false;
        }
        wait_ms(20);
    }
    if (state == AI_REPLY) protocol.SendAbortSpeaking(kAbortReasonNone);
    return true;
}

enum class Attempt { Unavailable, Completed, Failed };

Attempt connect_and_exchange(uint32_t session, Protocol& connection, Inbox& inbox)
{
    inbox.clear();
    if (!active(session)) return Attempt::Unavailable;
    if (!connection.OpenAudioChannel()) {
        connection.CloseAudioChannel(false);
        return Attempt::Unavailable;
    }
    const bool success = !active(session) || exchange(session, connection, inbox);
    connection.CloseAudioChannel();
    return success ? Attempt::Completed : Attempt::Failed;
}

void run_page(uint32_t generation)
{
    // Transport callbacks must finish before the page's inbox is destroyed.
    Inbox inbox;
    VoiceIdentity identity;
    VoiceConfiguration config;
    std::unique_ptr<MqttProtocol> mqtt;
    const auto prepare_mqtt = [&] {
        if (mqtt || config.mqtt.endpoint.empty() || config.mqtt.publish_topic.empty()) return;
        mqtt = std::make_unique<MqttProtocol>(config.mqtt);
        attach(*mqtt, inbox);
        if (!mqtt->Start()) mqtt.reset();
    };

    // Establish the control connection on entry without opening the microphone.
    bool configured = time(nullptr) >= 1700000000 && voice_identity(identity) &&
                      voice_configuration(identity, config) &&
                      config.activation_code.empty() && config.challenge.empty();
    if (configured && page_active(generation)) prepare_mqtt();

    uint32_t handled = 0;
    while (page_active(generation)) {
        run_deferred();
        if (mqtt) {
            for (const auto& event : inbox.events()) {
                if (event.kind == EventKind::Mcp) handle_mcp(*mqtt, event, 0);
            }
        }
        const auto next = current_command();
        if (!page_active(generation)) break;
        if (next.action != UI_VOICE_START || next.session == handled) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const uint32_t session = handled = next.session;
        Attempt result = Attempt::Unavailable;
        if (!configured) configured = get_configuration(session, identity, config);
        if (configured && active(session)) {
            publish(session, AI_CONNECTING);
            prepare_mqtt();
            if (mqtt) result = connect_and_exchange(session, *mqtt, inbox);
            if (result == Attempt::Unavailable && active(session) && !config.websocket.url.empty()) {
                Inbox websocket_inbox;
                WebsocketProtocol websocket(config.websocket, identity);
                attach(websocket, websocket_inbox);
                result = connect_and_exchange(session, websocket, websocket_inbox);
            }
        }
        run_deferred();
        ESP_LOGI(tag, "Voice task stack remaining at low water: %u bytes",
                 static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        if (active(session)) {
            if (result == Attempt::Unavailable) {
                mqtt.reset();
                configured = false;
            }
            if (result != Attempt::Completed) ESP_LOGW(tag, "Voice session did not complete");
            publish(session, result == Attempt::Completed ? AI_IDLE : AI_ERROR);
        }
    }
}

void voice_task(void*)
{
    for (;;) {
        uint32_t generation = 0;
        bool open;
        {
            const std::lock_guard lock(mailbox);
            generation = page_generation;
            open = page_open;
        }
        if (open) run_page(generation);
        else ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
}
}

NetworkInterface& voice_network()
{
    static EspNetwork network;
    return network;
}

void voice_defer(std::function<void()> action)
{
    const std::lock_guard lock(mailbox);
    if (deferred.size() < 16) deferred.push_back(std::move(action));
    xTaskNotifyGive(worker);
}

esp_err_t voice_init(void)
{
    return xTaskCreate(voice_task, "xiaozhi", voice_stack_bytes, nullptr, 5, &worker) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void voice_page(bool open)
{
    const std::lock_guard lock(mailbox);
    if (page_open == open) return;
    page_open = open;
    ++page_generation;
    command = {};
    if (worker) xTaskNotifyGive(worker);
}

void voice_command(uint32_t session, UiVoiceAction action)
{
    const std::lock_guard lock(mailbox);
    command = {.session = session, .action = action};
    if (worker) {
        xTaskNotifyGive(worker);
    } else {
        status = {.session = session, .state = AI_ERROR, .code = {}};
    }
}

void voice_volume(unsigned percent)
{
    volume.store(percent);
}

bool voice_status(uint32_t session, UiDialogue *state, char code[UI_VOICE_CODE_SIZE],
                  UiVoiceCaptions *captions)
{
    const std::lock_guard lock(mailbox);
    if (status.session != session) return false;
    *state = status.state;
    memcpy(code, status.code, sizeof(status.code));
    *captions = status.captions;
    return true;
}
