#pragma once

// Adapted from xiaozhi-esp32 v2.6.0 (4de00ae), main/audio/audio_service.h.
// See protocol/LICENSE for the upstream MIT notice.
#include "fixed_queue.h"
#include "protocol/protocol.h"
#include "esp_ae_rate_cvt.h"

#include <condition_variable>
#include <mutex>

struct AudioServiceCallbacks {
    std::function<void()> on_send_queue_available;
    std::function<void()> on_playback;
    std::function<void()> on_playback_drained;
    std::function<void()> on_error;
    std::function<unsigned()> output_volume;
};

class AudioService {
public:
    ~AudioService();
    bool Start(AudioServiceCallbacks callbacks);
    void EnableVoiceProcessing(bool enable);
    bool PushPacketToDecodeQueue(std::unique_ptr<AudioStreamPacket>& packet);
    std::unique_ptr<AudioStreamPacket> PopPacketFromSendQueue();
    bool IsPlaybackIdle();

private:
    struct CaptureFrame {
        std::vector<int16_t> pcm;
        uint32_t generation;
    };

    using Task = void (AudioService::*)();
    template <Task run> bool StartTask(const char* name, uint32_t stack, unsigned priority);
    void Stop();
    void AudioInputTask();
    void AudioOutputTask();
    void OpusCodecTask();
    bool ReadAudioData(std::vector<int16_t>& input, std::vector<int16_t>& resampled);
    std::unique_ptr<AudioStreamPacket> Encode(CaptureFrame& frame);
    bool Decode(AudioStreamPacket& packet, bool reset, std::vector<int16_t>& pcm);
    bool SetDecodeSampleRate(int sample_rate, int frame_duration);
    bool IsPlaybackDrainedLocked() const;
    bool MarkPlaybackDrainedLocked();

    AudioServiceCallbacks callbacks_;
    std::mutex mutex_;
    std::condition_variable ready_;
    FixedQueue<CaptureFrame, 2> encode_queue_;
    FixedQueue<std::unique_ptr<AudioStreamPacket>, 40> send_queue_;
    FixedQueue<std::unique_ptr<AudioStreamPacket>, 80> decode_queue_;
    FixedQueue<std::vector<int16_t>, 2> playback_queue_;
    unsigned running_tasks_ = 0;
    uint32_t input_generation_ = 0;
    bool stopped_ = true, listening_ = false;
    bool reset_decoder_ = false, decode_in_flight_ = false, output_in_flight_ = false;
    bool playback_drained_notified_ = true;

    void* encoder_ = nullptr;
    void* decoder_ = nullptr;
    esp_ae_rate_cvt_handle_t input_resampler_ = nullptr;
    esp_ae_rate_cvt_handle_t output_resampler_ = nullptr;
    int encoder_bytes_ = 0, encoded_capacity_ = 0;
    int decoder_hz_ = 0, decoder_ms_ = 0;
};
