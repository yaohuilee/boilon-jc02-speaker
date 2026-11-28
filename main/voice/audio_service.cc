#include "audio_service.h"
#include "transport.h"
#include "audio.h"

#include "esp_opus_dec.h"
#include "esp_opus_enc.h"
#include "esp_timer.h"

namespace {
constexpr int uplink_hz = 16000;

esp_ae_rate_cvt_cfg_t RateConfig(unsigned from, unsigned to)
{
    return {.src_rate = from, .dest_rate = to, .channel = 1, .bits_per_sample = 16,
            .complexity = 2, .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED};
}

bool Resample(esp_ae_rate_cvt_handle_t converter, std::vector<int16_t>& input,
              std::vector<int16_t>& output)
{
    uint32_t samples = 0;
    if (esp_ae_rate_cvt_get_max_out_sample_num(converter, input.size(), &samples) != ESP_AE_ERR_OK) {
        return false;
    }
    output.resize(samples);
    if (esp_ae_rate_cvt_process(converter, input.data(), input.size(), output.data(), &samples) != ESP_AE_ERR_OK) {
        return false;
    }
    output.resize(samples);
    return true;
}

esp_opus_dec_frame_duration_t FrameDuration(int ms)
{
    switch (ms) {
    case 5: return ESP_OPUS_DEC_FRAME_DURATION_5_MS;
    case 10: return ESP_OPUS_DEC_FRAME_DURATION_10_MS;
    case 20: return ESP_OPUS_DEC_FRAME_DURATION_20_MS;
    case 40: return ESP_OPUS_DEC_FRAME_DURATION_40_MS;
    case 60: return ESP_OPUS_DEC_FRAME_DURATION_60_MS;
    case 80: return ESP_OPUS_DEC_FRAME_DURATION_80_MS;
    case 100: return ESP_OPUS_DEC_FRAME_DURATION_100_MS;
    case 120: return ESP_OPUS_DEC_FRAME_DURATION_120_MS;
    default: return ESP_OPUS_DEC_FRAME_DURATION_INVALID;
    }
}
}

AudioService::~AudioService()
{
    Stop();
    if (encoder_) esp_opus_enc_close(encoder_);
    if (decoder_) esp_opus_dec_close(decoder_);
    if (input_resampler_) esp_ae_rate_cvt_close(input_resampler_);
    if (output_resampler_) esp_ae_rate_cvt_close(output_resampler_);
}

template <AudioService::Task run>
bool AudioService::StartTask(const char* name, uint32_t stack, unsigned priority)
{
    const std::lock_guard lock(mutex_);
    const auto created = xTaskCreate([](void* context) {
        auto& service = *static_cast<AudioService*>(context);
        (service.*run)();
        {
            const std::lock_guard lock(service.mutex_);
            --service.running_tasks_;
            service.ready_.notify_all();
        }
        vTaskDelete(nullptr);
    }, name, stack, this, priority, nullptr);
    if (created == pdPASS) ++running_tasks_;
    return created == pdPASS;
}

bool AudioService::Start(AudioServiceCallbacks callbacks)
{
    callbacks_ = std::move(callbacks);
    esp_opus_enc_config_t encoder{
        .sample_rate = uplink_hz, .channel = 1, .bits_per_sample = 16,
        .bitrate = ESP_OPUS_BITRATE_AUTO, .frame_duration = ESP_OPUS_ENC_FRAME_DURATION_60_MS,
        .application_mode = ESP_OPUS_ENC_APPLICATION_AUDIO, .complexity = 0,
        .enable_fec = false, .enable_dtx = true, .enable_vbr = true,
    };
    auto resampler = RateConfig(BOARD_AUDIO_VOICE_HZ, uplink_hz);
    if (esp_opus_enc_open(&encoder, sizeof(encoder), &encoder_) != ESP_AUDIO_ERR_OK ||
        esp_opus_enc_get_frame_size(encoder_, &encoder_bytes_, &encoded_capacity_) != ESP_AUDIO_ERR_OK ||
        encoder_bytes_ <= 0 || encoder_bytes_ % sizeof(int16_t) || encoded_capacity_ <= 0 ||
        esp_ae_rate_cvt_open(&resampler, &input_resampler_) != ESP_AE_ERR_OK) return false;

    stopped_ = false;
    return StartTask<&AudioService::AudioInputTask>("audio_input", 4096, 8) &&
           StartTask<&AudioService::AudioOutputTask>("audio_output", 4096, 4) &&
           StartTask<&AudioService::OpusCodecTask>("opus_codec", 24 * 1024, 2);
}

void AudioService::Stop()
{
    std::unique_lock lock(mutex_);
    stopped_ = true;
    ready_.notify_all();
    // All tasks must finish before the ES8311 claim or callbacks are destroyed.
    ready_.wait(lock, [this] { return running_tasks_ == 0; });
}

void AudioService::EnableVoiceProcessing(bool enable)
{
    const std::lock_guard lock(mutex_);
    if (listening_ == enable) return;
    listening_ = enable;
    ++input_generation_;
    encode_queue_.clear();
    send_queue_.clear();
    if (enable) reset_decoder_ = true;
    ready_.notify_all();
}

bool AudioService::ReadAudioData(std::vector<int16_t>& input, std::vector<int16_t>& resampled)
{
    return board_audio_read_voice(input.data(), input.size()) == ESP_OK &&
           Resample(input_resampler_, input, resampled);
}

void AudioService::AudioInputTask()
{
    std::vector<int16_t> input(BOARD_AUDIO_VOICE_HZ * OPUS_FRAME_DURATION_MS / 1000);
    std::vector<int16_t> resampled, pending;
    uint32_t last_generation = 0;
    const size_t frame_samples = encoder_bytes_ / sizeof(int16_t);
    for (;;) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return stopped_ || listening_; });
        if (stopped_) return;
        const auto generation = input_generation_;
        lock.unlock();
        if (last_generation != generation) {
            pending.clear();
            if (esp_ae_rate_cvt_reset(input_resampler_) != ESP_AE_ERR_OK) break;
            last_generation = generation;
        }
        if (!ReadAudioData(input, resampled)) break;
        pending.insert(pending.end(), resampled.begin(), resampled.end());
        lock.lock();
        if (stopped_) return;
        if (generation != input_generation_) continue;
        while (pending.size() >= frame_samples) {
            CaptureFrame frame{{pending.begin(), pending.begin() + frame_samples}, generation};
            pending.erase(pending.begin(), pending.begin() + frame_samples);
            // Match upstream behavior under congestion: drop the oldest mic frame.
            if (encode_queue_.full()) encode_queue_.pop_front();
            encode_queue_.push_back(std::move(frame));
            ready_.notify_all();
        }
    }
    callbacks_.on_error();
}

void AudioService::AudioOutputTask()
{
    for (;;) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return stopped_ || !playback_queue_.empty(); });
        if (stopped_) return;
        auto pcm = std::move(playback_queue_.front());
        playback_queue_.pop_front();
        output_in_flight_ = true;
        ready_.notify_all();
        lock.unlock();

        if (board_audio_write(BOARD_AUDIO_VOICE, pcm.data(), pcm.size() * sizeof(int16_t),
                              callbacks_.output_volume()) != ESP_OK) {
            callbacks_.on_error();
            return;
        }
        callbacks_.on_playback();

        lock.lock();
        output_in_flight_ = false;
        const bool drained = MarkPlaybackDrainedLocked();
        ready_.notify_all();
        lock.unlock();
        if (drained) callbacks_.on_playback_drained();
    }
}

void AudioService::OpusCodecTask()
{
    uint32_t encoder_generation = 0;
    for (;;) {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] {
            return stopped_ || !encode_queue_.empty() || (!decode_queue_.empty() && !playback_queue_.full());
        });
        if (stopped_) return;
        if (!decode_queue_.empty() && !playback_queue_.full()) {
            auto packet = std::move(decode_queue_.front());
            decode_queue_.pop_front();
            decode_in_flight_ = true;
            const bool reset = std::exchange(reset_decoder_, false);
            lock.unlock();
            std::vector<int16_t> pcm;
            const bool decoded = Decode(*packet, reset, pcm);
            lock.lock();
            if (decoded && !pcm.empty() && !stopped_) playback_queue_.push_back(std::move(pcm));
            decode_in_flight_ = false;
            const bool drained = MarkPlaybackDrainedLocked();
            ready_.notify_all();
            lock.unlock();
            if (!decoded) {
                callbacks_.on_error();
                return;
            }
            if (drained) callbacks_.on_playback_drained();
            lock.lock();
        }
        if (stopped_) return;
        if (!encode_queue_.empty()) {
            auto frame = std::move(encode_queue_.front());
            encode_queue_.pop_front();
            lock.unlock();
            if (encoder_generation != frame.generation) {
                if (esp_opus_enc_reset(encoder_) != ESP_AUDIO_ERR_OK) break;
                encoder_generation = frame.generation;
            }
            auto packet = Encode(frame);
            if (!packet) break;
            lock.lock();
            if (!stopped_ && frame.generation == input_generation_ && !packet->payload.empty()) {
                if (send_queue_.full()) send_queue_.pop_front();
                send_queue_.push_back(std::move(packet));
                lock.unlock();
                callbacks_.on_send_queue_available();
            }
        }
    }
    callbacks_.on_error();
}

std::unique_ptr<AudioStreamPacket> AudioService::Encode(CaptureFrame& frame)
{
    auto packet = std::make_unique<AudioStreamPacket>();
    packet->frame_duration = OPUS_FRAME_DURATION_MS;
    packet->sample_rate = uplink_hz;
    packet->timestamp = esp_timer_get_time() / 1000;
    packet->payload.resize(encoded_capacity_);
    esp_audio_enc_in_frame_t input{};
    input.buffer = reinterpret_cast<uint8_t*>(frame.pcm.data());
    input.len = encoder_bytes_;
    esp_audio_enc_out_frame_t output{};
    output.buffer = packet->payload.data();
    output.len = packet->payload.size();
    if (esp_opus_enc_process(encoder_, &input, &output) != ESP_AUDIO_ERR_OK) return {};
    packet->payload.resize(output.encoded_bytes);
    return packet;
}

bool AudioService::SetDecodeSampleRate(int rate, int duration)
{
    if (decoder_ && rate == decoder_hz_ && duration == decoder_ms_) return true;
    if (rate != 8000 && rate != 12000 && rate != 16000 && rate != 24000 && rate != 48000) return false;
    const auto frame_duration = FrameDuration(duration);
    if (frame_duration == ESP_OPUS_DEC_FRAME_DURATION_INVALID) return false;
    if (decoder_) esp_opus_dec_close(decoder_);
    if (output_resampler_) esp_ae_rate_cvt_close(output_resampler_);
    decoder_ = nullptr;
    output_resampler_ = nullptr;
    esp_opus_dec_cfg_t config{.sample_rate = static_cast<uint32_t>(rate), .channel = 1,
                             .frame_duration = frame_duration, .self_delimited = false};
    if (esp_opus_dec_open(&config, sizeof(config), &decoder_) != ESP_AUDIO_ERR_OK) return false;
    if (rate != BOARD_AUDIO_VOICE_HZ) {
        auto resampler = RateConfig(rate, BOARD_AUDIO_VOICE_HZ);
        if (esp_ae_rate_cvt_open(&resampler, &output_resampler_) != ESP_AE_ERR_OK) return false;
    }
    decoder_hz_ = rate;
    decoder_ms_ = duration;
    return true;
}

bool AudioService::Decode(AudioStreamPacket& packet, bool reset, std::vector<int16_t>& pcm)
{
    if (!SetDecodeSampleRate(packet.sample_rate, packet.frame_duration)) return false;
    if (reset && (esp_opus_dec_reset(decoder_) != ESP_AUDIO_ERR_OK ||
                  (output_resampler_ && esp_ae_rate_cvt_reset(output_resampler_) != ESP_AE_ERR_OK))) return false;
    pcm.resize(decoder_hz_ * 120 / 1000);
    esp_audio_dec_in_raw_t input{};
    input.buffer = packet.payload.data();
    input.len = packet.payload.size();
    esp_audio_dec_out_frame_t output{};
    output.buffer = reinterpret_cast<uint8_t*>(pcm.data());
    output.len = pcm.size() * sizeof(int16_t);
    esp_audio_dec_info_t info{};
    if (esp_opus_dec_decode(decoder_, &input, &output, &info) != ESP_AUDIO_ERR_OK) return false;
    pcm.resize(output.decoded_size / sizeof(int16_t));
    if (output_resampler_ && !pcm.empty()) {
        std::vector<int16_t> resampled;
        if (!Resample(output_resampler_, pcm, resampled)) return false;
        pcm.swap(resampled);
    }
    return true;
}

bool AudioService::PushPacketToDecodeQueue(std::unique_ptr<AudioStreamPacket>& packet)
{
    const std::lock_guard lock(mutex_);
    if (stopped_ || decode_queue_.full()) return false;
    playback_drained_notified_ = false;
    decode_queue_.push_back(std::move(packet));
    ready_.notify_all();
    return true;
}

std::unique_ptr<AudioStreamPacket> AudioService::PopPacketFromSendQueue()
{
    const std::lock_guard lock(mutex_);
    if (send_queue_.empty()) return {};
    auto packet = std::move(send_queue_.front());
    send_queue_.pop_front();
    return packet;
}

bool AudioService::IsPlaybackIdle()
{
    const std::lock_guard lock(mutex_);
    return IsPlaybackDrainedLocked();
}

bool AudioService::IsPlaybackDrainedLocked() const
{
    return decode_queue_.empty() && playback_queue_.empty() && !decode_in_flight_ && !output_in_flight_;
}

bool AudioService::MarkPlaybackDrainedLocked()
{
    if (!IsPlaybackDrainedLocked() || playback_drained_notified_) return false;
    playback_drained_notified_ = true;
    return true;
}
