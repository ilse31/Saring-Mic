#include "AudioPipeline.h"
#include <math.h>
#include <rnnoise.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    frameSize = 480,
    delayFrames = 2,
    sampleScale = 32768,
    ringSize = 16384,
    targetBuffer = 1440,
    maxBuffer = 5760,
    echoDelay = 5280,
    studioEnabled = 1,
    echoEnabled = 2,
};

typedef struct {
    float z1;
    float z2;
} Biquad;

typedef struct {
    float bass;
    Biquad lowMid;
    Biquad presence;
    float envelope;
    float studioMix;
    float echoMix;
    float delay[echoDelay];
    size_t delayIndex;
} VoiceEffects;

struct AudioPipeline {
    DenoiseState *denoiser;
    _Atomic bool suppression;
    _Atomic unsigned effects;
    VoiceEffects voice;
    float input[frameSize];
    float delay[delayFrames][frameSize];
    float filtered[frameSize];
    size_t inputCount;
    size_t delayIndex;
    bool lastSuppression;
    float ring[ringSize];
    _Atomic uint64_t readHead;
    _Atomic uint64_t writeHead;
    double fraction;
    bool playing;
};

AudioPipeline *audio_pipeline_create(void) {
    if (rnnoise_get_frame_size() != frameSize) return NULL;
    AudioPipeline *pipeline = calloc(1, sizeof(*pipeline));
    if (!pipeline) return NULL;
    pipeline->denoiser = rnnoise_create(NULL);
    if (!pipeline->denoiser) {
        free(pipeline);
        return NULL;
    }
    atomic_init(&pipeline->readHead, 0);
    atomic_init(&pipeline->writeHead, 0);
    atomic_init(&pipeline->suppression, true);
    atomic_init(&pipeline->effects, 0);
    pipeline->lastSuppression = true;
    return pipeline;
}

void audio_pipeline_destroy(AudioPipeline *pipeline) {
    rnnoise_destroy(pipeline->denoiser);
    free(pipeline);
}

void audio_pipeline_set_suppression(AudioPipeline *pipeline, bool enabled) {
    atomic_store_explicit(&pipeline->suppression, enabled, memory_order_relaxed);
}

static float clip_sample(float sample) {
    return isfinite(sample) ? fminf(1, fmaxf(-1, sample)) : 0;
}

void audio_pipeline_set_effects(AudioPipeline *pipeline, bool studio, bool echo) {
    unsigned effects = (studio ? studioEnabled : 0) | (echo ? echoEnabled : 0);
    atomic_store_explicit(&pipeline->effects, effects, memory_order_relaxed);
}

static float peaking_eq(Biquad *state, float input, float b0, float b1, float b2, float a2) {
    float output = b0 * input + state->z1;
    state->z1 = b1 * (input - output) + state->z2;
    state->z2 = b2 * input - a2 * output;
    return output;
}

static float process_voice(VoiceEffects *voice, float sample, bool studio, bool echo) {
    const float fade = 1.0f / (2 * frameSize);
    voice->studioMix += fmaxf(-fade, fminf(fade, (studio ? 1.0f : 0.0f) - voice->studioMix));
    voice->echoMix += fmaxf(-fade, fminf(fade, (echo ? 1.0f : 0.0f) - voice->echoMix));

    // At 48 kHz: 85 Hz high-pass, -4.5 dB at 340 Hz, +5.5 dB at 3 kHz.
    // Peaking coefficients: https://www.w3.org/TR/audio-eq-cookbook/
    voice->bass += 0.0111f * (sample - voice->bass);
    float cleaned = peaking_eq(&voice->lowMid, sample - voice->bass,
                               0.986738673f, -1.932489227f, 0.947666048f, 0.934404720f);
    float equalized = peaking_eq(&voice->presence, cleaned,
                                 1.131139035f, -1.573540097f, 0.572048493f, 0.703187528f);
    float level = fabsf(equalized);
    float speed = level > voice->envelope ? 0.007f : 0.00018f;
    voice->envelope += speed * (level - voice->envelope);
    float gain = voice->envelope > 0.10f ? 0.34f + 0.066f / voice->envelope : 1.0f;
    float polished = 1.5f * gain * equalized;
    float excess = fabsf(polished) - 0.80f;
    if (excess > 0)
        polished = copysignf(0.80f + excess / (1 + excess / 0.18f), polished);
    float direct = sample + voice->studioMix * (polished - sample);

    float delayed = voice->delay[voice->delayIndex];
    voice->delay[voice->delayIndex] = direct;
    voice->delayIndex = (voice->delayIndex + 1) % echoDelay;
    return clip_sample(direct + 0.16f * voice->echoMix * delayed);
}

size_t audio_preview_output_count(size_t input_count, bool echo) {
    return input_count + (echo && input_count > 0 ? echoDelay : 0);
}

bool audio_preview_render(const float *input, float *output, size_t count, bool suppression, bool studio, bool echo) {
    if (count == 0) return true;
    VoiceEffects voice = {.studioMix = studio ? 1.0f : 0.0f, .echoMix = echo ? 1.0f : 0.0f};
    size_t outputCount = audio_preview_output_count(count, echo);
    if (!suppression) {
        for (size_t i = 0; i < outputCount; i++) {
            float sample = i < count ? clip_sample(input[i]) : 0;
            output[i] = process_voice(&voice, sample, studio, echo);
        }
        return true;
    }
    if (rnnoise_get_frame_size() != frameSize) return false;
    DenoiseState *denoiser = rnnoise_create(NULL);
    if (!denoiser) return false;

    const size_t frames = (outputCount + frameSize - 1) / frameSize;
    for (size_t frame = 0; frame < frames + delayFrames; frame++) {
        float scaled[frameSize] = {0};
        float filtered[frameSize];
        size_t source = frame * frameSize;
        for (size_t i = 0; i < frameSize && source + i < count; i++)
            scaled[i] = clip_sample(input[source + i]) * sampleScale;
        rnnoise_process_frame(denoiser, filtered, scaled);
        if (frame < delayFrames) continue;
        size_t destination = (frame - delayFrames) * frameSize;
        for (size_t i = 0; i < frameSize && destination + i < outputCount; i++)
            output[destination + i] = process_voice(&voice, clip_sample(filtered[i] / sampleScale), studio, echo);
    }

    rnnoise_destroy(denoiser);
    return true;
}

static void publish_frame(AudioPipeline *pipeline) {
    rnnoise_process_frame(pipeline->denoiser, pipeline->filtered, pipeline->input);
    bool enabled = atomic_load_explicit(&pipeline->suppression, memory_order_relaxed);
    unsigned effects = atomic_load_explicit(&pipeline->effects, memory_order_relaxed);
    uint64_t readHead = atomic_load_explicit(&pipeline->readHead, memory_order_acquire);
    uint64_t writeHead = atomic_load_explicit(&pipeline->writeHead, memory_order_relaxed);
    // RNNoise 0.2 has two frames of lookahead and overlap delay.
    float *dryFrame = pipeline->delay[pipeline->delayIndex];
    bool spaceAvailable = ringSize - (writeHead - readHead) >= frameSize;

    for (size_t i = 0; i < frameSize; i++) {
        float dry = dryFrame[i];
        float wet = clip_sample(pipeline->filtered[i] / sampleScale);
        float mix = enabled ? 1 : 0;
        if (enabled != pipeline->lastSuppression) {
            float progress = (float)(i + 1) / frameSize;
            mix = enabled ? progress : 1 - progress;
        }
        float sample = process_voice(&pipeline->voice, dry + mix * (wet - dry),
                                     effects & studioEnabled, effects & echoEnabled);
        if (spaceAvailable)
            pipeline->ring[(writeHead + i) % ringSize] = sample;
        dryFrame[i] = pipeline->input[i] / sampleScale;
    }
    if (spaceAvailable)
        atomic_store_explicit(&pipeline->writeHead, writeHead + frameSize, memory_order_release);
    pipeline->delayIndex = (pipeline->delayIndex + 1) % delayFrames;
    pipeline->lastSuppression = enabled;
}

void audio_pipeline_capture(AudioPipeline *pipeline, const float *samples, size_t count) {
    for (size_t i = 0; i < count; i++) {
        float sample = clip_sample(samples[i]);
        pipeline->input[pipeline->inputCount++] = sample * sampleScale;
        if (pipeline->inputCount == frameSize) {
            publish_frame(pipeline);
            pipeline->inputCount = 0;
        }
    }
}

void audio_pipeline_render(AudioPipeline *pipeline, float *left, float *right, size_t count) {
    uint64_t writeHead = atomic_load_explicit(&pipeline->writeHead, memory_order_acquire);
    uint64_t readHead = atomic_load_explicit(&pipeline->readHead, memory_order_relaxed);
    uint64_t available = writeHead - readHead;
    if (available > maxBuffer + count) {
        readHead = writeHead - targetBuffer - count;
        atomic_store_explicit(&pipeline->readHead, readHead, memory_order_release);
        available = targetBuffer + count;
        pipeline->fraction = 0;
    }

    // A small rate correction keeps two independent hardware clocks in sync.
    double correction = ((double)available - targetBuffer) / 240000.0;
    double step = 1 + fmin(0.005, fmax(-0.005, correction));
    double end = pipeline->fraction + count * step;
    size_t required = (size_t)end + 2;
    if (available < required || (!pipeline->playing && available < targetBuffer)) {
        pipeline->playing = false;
        memset(left, 0, count * sizeof(*left));
        memset(right, 0, count * sizeof(*right));
        return;
    }

    double position = pipeline->fraction;
    for (size_t i = 0; i < count; i++, position += step) {
        size_t index = (size_t)position;
        float a = pipeline->ring[(readHead + index) % ringSize];
        float b = pipeline->ring[(readHead + index + 1) % ringSize];
        left[i] = right[i] = a + (float)(position - index) * (b - a);
    }
    size_t consumed = (size_t)position;
    pipeline->fraction = position - consumed;
    pipeline->playing = true;
    atomic_store_explicit(&pipeline->readHead, readHead + consumed, memory_order_release);
}
