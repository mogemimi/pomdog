// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "pomdog/audio/audio_source.h"
#include "pomdog/audio/xaudio2/xaudio2_headers.h"
#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/types.h"
#include "pomdog/memory/unsafe_ptr.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#include <atomic>
#include <memory>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog {
class Error;
} // namespace pomdog

namespace pomdog::detail::xaudio2 {
class AudioClipXAudio2;
} // namespace pomdog::detail::xaudio2

namespace pomdog::detail::xaudio2 {

/// Non-streaming audio source implementation for XAudio2.
class AudioSourceXAudio2 final : public AudioSource {
private:
    /// Applies a requested loop exit to a buffer that starts after the request.
    /// XAudio2 calls these functions on its audio thread.
    class VoiceCallback final : public IXAudio2VoiceCallback {
    public:
        unsafe_ptr<IXAudio2SourceVoice> sourceVoice = nullptr;
        std::atomic<bool> isExitLoopRequested = false;

        /// True if a buffer has started since the last loop exit. Only used on the audio thread.
        bool hasBufferStarted = false;

        void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32 bytesRequired) noexcept override;
        void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override;
        void STDMETHODCALLTYPE OnStreamEnd() noexcept override;
        void STDMETHODCALLTYPE OnBufferStart(void* bufferContext) noexcept override;
        void STDMETHODCALLTYPE OnBufferEnd(void* bufferContext) noexcept override;
        void STDMETHODCALLTYPE OnLoopEnd(void* bufferContext) noexcept override;
        void STDMETHODCALLTYPE OnVoiceError(void* bufferContext, HRESULT error) noexcept override;
    };

    VoiceCallback voiceCallback_;
    std::shared_ptr<AudioClipXAudio2> audioClip_;
    unsafe_ptr<IXAudio2SourceVoice> sourceVoice_ = nullptr;
    f32 pitch_ = 0.0f;
    bool isPlaying_ = false;
    bool isLooped_ = false;

    /// True if stop() has flushed the queued buffer and play() has not submitted a new one yet.
    bool isBufferFlushed_ = false;

public:
    AudioSourceXAudio2() noexcept;

    AudioSourceXAudio2(const AudioSourceXAudio2&) = delete;
    AudioSourceXAudio2& operator=(const AudioSourceXAudio2&) = delete;

    ~AudioSourceXAudio2() noexcept override;

    /// Initializes the audio source.
    [[nodiscard]] std::unique_ptr<Error>
    initialize(
        unsafe_ptr<IXAudio2> xAudio2,
        std::shared_ptr<AudioClipXAudio2> audioClip,
        bool isLooped) noexcept;

    /// Pauses the sound.
    void
    pause() noexcept override;

    /// Plays or resumes playing the sound.
    void
    play() noexcept override;

    /// Stops playing the sound immediately.
    void
    stop() noexcept override;

    /// Returns true if the audio source is set to loop, false otherwise.
    [[nodiscard]] bool
    isLooped() const noexcept override;

    /// Stops looping the sound when it reaches the end of the sound.
    void
    exitLoop() noexcept override;

    /// Returns true if the audio source is currently playing, false otherwise.
    [[nodiscard]] bool
    isPlaying() const noexcept override;

    /// Gets the pitch of the audio source.
    [[nodiscard]] f32
    getPitch() const noexcept override;

    /// Sets the pitch of the audio source (-1.0 to 1.0).
    void
    setPitch(f32 pitch) noexcept override;

    /// Gets the volume of the audio source.
    [[nodiscard]] f32
    getVolume() const noexcept override;

    /// Sets the volume of the audio source (0.0 to 1.0).
    void
    setVolume(f32 volume) noexcept override;
};

} // namespace pomdog::detail::xaudio2
