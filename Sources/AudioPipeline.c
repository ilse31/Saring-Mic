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
    burstyInput = 2400,
    largestBurst = 4800,
    jitterMargin = 960,
    echoDelay = 5280,
    reverbTail = 48000,
    combCount = 4,
    longestComb = 2113,
    diffuserCount = 2,
    longestDiffuser = 337,
    toneCount = AudioToneDeep + 1,
    toneMask = 7,
    echoShift = 3,
    reverbShift = 10,
    levelMask = 127,
    maxPercent = 100,
};

typedef struct {
    float z1;
    float z2;
} Biquad;

typedef struct {
    float combs[combCount][longestComb];
    float damped[combCount];
    size_t combHeads[combCount];
    float diffusers[diffuserCount][longestDiffuser];
    size_t diffuserHeads[diffuserCount];
} Reverb;

typedef struct {
    float bass;
    Biquad lowMid;
    Biquad presence;
    float envelope;
    uint32_t noise;
    float breath[4];
    float breathLow;
    float rasp[2];
} ToneState;

typedef struct {
    float highPass;
    float lowMid[4];
    float presence[4];
    float threshold;
    float slope;
    float makeup;
} ToneProfile;

typedef struct {
    ToneState tones[toneCount];
    float toneMix[toneCount];
    float echoMix;
    float reverbMix;
    Reverb reverb;
    float delay[echoDelay];
    size_t delayIndex;
} VoiceEffects;

struct AudioPipeline {
    DenoiseState *denoiser;
    _Atomic unsigned suppression;
    _Atomic unsigned effects;
    VoiceEffects voice;
    float input[frameSize];
    float delay[delayFrames][frameSize];
    float filtered[frameSize];
    size_t inputCount;
    size_t delayIndex;
    float lastSuppression;
    float ring[ringSize];
    _Atomic uint64_t readHead;
    _Atomic uint64_t writeHead;
    uint64_t seenWriteHead;
    size_t burst;
    size_t held;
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
    atomic_init(&pipeline->suppression, maxPercent);
    atomic_init(&pipeline->effects, 0);
    pipeline->lastSuppression = 1;
    return pipeline;
}

void audio_pipeline_destroy(AudioPipeline *pipeline) {
    rnnoise_destroy(pipeline->denoiser);
    free(pipeline);
}

static unsigned clamp_percent(unsigned percent) {
    return percent > maxPercent ? maxPercent : percent;
}

void audio_pipeline_set_suppression(AudioPipeline *pipeline, unsigned percent) {
    atomic_store_explicit(&pipeline->suppression, clamp_percent(percent), memory_order_relaxed);
}

static float clip_sample(float sample) {
    return isfinite(sample) ? fminf(1, fmaxf(-1, sample)) : 0;
}

void audio_pipeline_set_effects(AudioPipeline *pipeline, AudioTone tone, unsigned echo, unsigned reverb) {
    unsigned effects = ((unsigned)tone & toneMask) | (clamp_percent(echo) << echoShift) |
                       (clamp_percent(reverb) << reverbShift);
    atomic_store_explicit(&pipeline->effects, effects, memory_order_relaxed);
}

static float peaking_eq(Biquad *state, float input, const float c[4]) {
    float output = c[0] * input + state->z1;
    state->z1 = c[1] * (input - output) + state->z2;
    state->z2 = c[2] * input - c[3] * output;
    return output;
}

static float process_reverb(Reverb *reverb, float sample) {
    // Uneven delays prevent the reflections from lining up at 48 kHz.
    static const size_t combLengths[combCount] = {1559, 1747, 1999, longestComb};
    static const size_t diffuserLengths[diffuserCount] = {241, longestDiffuser};
    float wet = 0;
    for (size_t i = 0; i < combCount; i++) {
        size_t head = reverb->combHeads[i];
        float delayed = reverb->combs[i][head];
        float damped = 0.7f * delayed + 0.3f * reverb->damped[i];
        reverb->damped[i] = damped;
        reverb->combs[i][head] = sample + 0.7f * damped;
        reverb->combHeads[i] = head + 1 == combLengths[i] ? 0 : head + 1;
        wet += delayed;
    }

    // All-pass stages diffuse the reflections while keeping their overall level.
    wet /= combCount;
    for (size_t i = 0; i < diffuserCount; i++) {
        size_t head = reverb->diffuserHeads[i];
        float delayed = reverb->diffusers[i][head];
        float input = wet + 0.5f * delayed;
        reverb->diffusers[i][head] = input;
        reverb->diffuserHeads[i] = head + 1 == diffuserLengths[i] ? 0 : head + 1;
        wet = delayed - 0.5f * input;
    }
    return wet;
}

static float process_tone(ToneState *state, float sample, const ToneProfile *profile) {
    state->bass += profile->highPass * (sample - state->bass);
    float cleaned = peaking_eq(&state->lowMid, sample - state->bass, profile->lowMid);
    float equalized = peaking_eq(&state->presence, cleaned, profile->presence);
    float level = fabsf(equalized);
    float speed = level > state->envelope ? 0.007f : 0.00018f;
    state->envelope += speed * (level - state->envelope);
    float gain = 1;
    if (state->envelope > profile->threshold)
        gain = profile->slope + (1 - profile->slope) * profile->threshold / state->envelope;
    float polished = profile->makeup * gain * equalized;
    float excess = fabsf(polished) - 0.80f;
    if (excess > 0)
        polished = copysignf(0.80f + excess / (1 + excess / 0.18f), polished);
    return polished;
}

static float white_noise(ToneState *state) {
    state->noise = 1664525u * state->noise + 1013904223u;
    return (float)(state->noise >> 16) / 32768 - 1;
}

// Wet, husky voice: soft overdrive, an uneven vocal-fold flutter and breath that follows the voice.
static float process_husky(ToneState *state, float sample) {
    float noise = white_noise(state);
    // Keep the breath soft, roughly 0.8-2.5 kHz. Brighter noise sounds like crinkling plastic.
    float breath = noise;
    for (int i = 0; i < 4; i++) {
        state->breath[i] += 0.28f * (breath - state->breath[i]);
        breath = state->breath[i];
    }
    state->breathLow += 0.1f * (breath - state->breathLow);
    // Two smoothing stages keep the flutter slow enough that it never clicks.
    state->rasp[0] += 0.008f * (noise - state->rasp[0]);
    state->rasp[1] += 0.008f * (state->rasp[0] - state->rasp[1]);
    float driven = tanhf(3 * sample) / 3;
    float flutter = 1 + fmaxf(-0.4f, fminf(0.4f, 7 * state->rasp[1]));
    return driven * flutter + 0.9f * state->envelope * (breath - state->breathLow);
}

static float fade_mix(float mix, float target) {
    const float step = 1.0f / (2 * frameSize);
    return mix + fmaxf(-step, fminf(step, target - mix));
}

static float process_voice(VoiceEffects *voice, float sample, AudioTone tone, float echo, float reverb) {
    // Peaking coefficients at 48 kHz: https://www.w3.org/TR/audio-eq-cookbook/
    // Studio: 85 Hz high-pass, -4.5 dB at 340 Hz, +5.5 dB at 3 kHz.
    static const ToneProfile profiles[toneCount] = {
        [AudioToneStudio] = {
            .highPass = 0.0111f,
            .lowMid = {0.986738673f, -1.932489227f, 0.947666048f, 0.934404720f},
            .presence = {1.131139035f, -1.573540097f, 0.572048493f, 0.703187528f},
            .threshold = 0.10f, .slope = 0.34f, .makeup = 1.5f,
        },
        // Concert: 90 Hz high-pass, -2.5 dB at 280 Hz, +2.5 dB at 2.8 kHz.
        [AudioToneConcert] = {
            .highPass = 0.011711849f,
            .lowMid = {0.993925698f, -1.950115550f, 0.957500442f, 0.951426140f},
            .presence = {1.046826860f, -1.605008948f, 0.672370439f, 0.719197299f},
            .threshold = 0.14f, .slope = 0.48f, .makeup = 1.05f,
        },
        // Husky: 80 Hz high-pass, +4 dB at 220 Hz, +3 dB at 2.5 kHz.
        [AudioToneHusky] = {
            .highPass = 0.010417335f,
            .lowMid = {1.007338744f, -1.974086838f, 0.967566953f, 0.974905697f},
            .presence = {1.049141599f, -1.668263046f, 0.712617790f, 0.761759388f},
            .threshold = 0.12f, .slope = 0.45f, .makeup = 1.2f,
        },
        // Deep: 45 Hz high-pass, +6 dB at 160 Hz, -9 dB at 3.8 kHz.
        [AudioToneDeep] = {
            .highPass = 0.005873171f,
            .lowMid = {1.010429449f, -1.978607772f, 0.968612360f, 0.979041809f},
            .presence = {0.741721060f, -1.054023987f, 0.457645648f, 0.199366708f},
            .threshold = 0.14f, .slope = 0.55f, .makeup = 1.1f,
        },
    };

    voice->echoMix = fade_mix(voice->echoMix, echo);
    voice->reverbMix = fade_mix(voice->reverbMix, reverb);

    // Keep every filter warm so a preset change can crossfade without resetting its state.
    float direct = sample;
    for (int i = AudioToneStudio; i < toneCount; i++) {
        float toned = process_tone(&voice->tones[i], sample, &profiles[i]);
        if (i == AudioToneHusky) toned = process_husky(&voice->tones[i], toned);
        voice->toneMix[i] = fade_mix(voice->toneMix[i], (int)tone == i);
        direct += voice->toneMix[i] * (toned - sample);
    }
    float delayed = voice->delay[voice->delayIndex];
    voice->delay[voice->delayIndex] = direct;
    voice->delayIndex = (voice->delayIndex + 1) % echoDelay;
    float reflected = process_reverb(&voice->reverb, direct);
    return clip_sample(direct + 0.16f * voice->echoMix * delayed + 0.32f * voice->reverbMix * reflected);
}

size_t audio_preview_output_count(size_t input_count, unsigned echo, unsigned reverb) {
    if (input_count == 0) return 0;
    return input_count + (reverb ? reverbTail : (echo ? echoDelay : 0));
}

bool audio_preview_render(const float *input, float *output, size_t count, unsigned suppression,
                          AudioTone tone, unsigned echo, unsigned reverb) {
    if (count == 0) return true;
    float noiseMix = (float)clamp_percent(suppression) / maxPercent;
    float echoMix = (float)clamp_percent(echo) / maxPercent;
    float reverbMix = (float)clamp_percent(reverb) / maxPercent;
    VoiceEffects voice = {
        .echoMix = echoMix,
        .reverbMix = reverbMix,
    };
    if ((int)tone < toneCount) voice.toneMix[tone] = 1;
    size_t outputCount = audio_preview_output_count(count, echo, reverb);
    if (!suppression) {
        for (size_t i = 0; i < outputCount; i++) {
            float sample = i < count ? clip_sample(input[i]) : 0;
            output[i] = process_voice(&voice, sample, tone, echoMix, reverbMix);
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
        for (size_t i = 0; i < frameSize && destination + i < outputCount; i++) {
            size_t index = destination + i;
            float dry = index < count ? clip_sample(input[index]) : 0;
            float wet = clip_sample(filtered[i] / sampleScale);
            float sample = wet + (1 - noiseMix) * (dry - wet);
            output[index] = process_voice(&voice, sample, tone, echoMix, reverbMix);
        }
    }

    rnnoise_destroy(denoiser);
    return true;
}

static void publish_frame(AudioPipeline *pipeline) {
    rnnoise_process_frame(pipeline->denoiser, pipeline->filtered, pipeline->input);
    float noiseMix = (float)atomic_load_explicit(&pipeline->suppression, memory_order_relaxed) / maxPercent;
    unsigned effects = atomic_load_explicit(&pipeline->effects, memory_order_relaxed);
    AudioTone tone = (AudioTone)(effects & toneMask);
    float echoMix = (float)((effects >> echoShift) & levelMask) / maxPercent;
    float reverbMix = (float)(effects >> reverbShift) / maxPercent;
    uint64_t readHead = atomic_load_explicit(&pipeline->readHead, memory_order_acquire);
    uint64_t writeHead = atomic_load_explicit(&pipeline->writeHead, memory_order_relaxed);
    // RNNoise 0.2 has two frames of lookahead and overlap delay.
    float *dryFrame = pipeline->delay[pipeline->delayIndex];
    bool spaceAvailable = ringSize - (writeHead - readHead) >= frameSize;

    for (size_t i = 0; i < frameSize; i++) {
        float dry = dryFrame[i];
        float wet = clip_sample(pipeline->filtered[i] / sampleScale);
        float mix = noiseMix;
        if (noiseMix != pipeline->lastSuppression) {
            float progress = (float)(i + 1) / frameSize;
            mix = pipeline->lastSuppression + progress * (noiseMix - pipeline->lastSuppression);
        }
        float sample = process_voice(&pipeline->voice, dry + mix * (wet - dry), tone, echoMix, reverbMix);
        if (spaceAvailable)
            pipeline->ring[(writeHead + i) % ringSize] = sample;
        dryFrame[i] = pipeline->input[i] / sampleScale;
    }
    if (spaceAvailable)
        atomic_store_explicit(&pipeline->writeHead, writeHead + frameSize, memory_order_release);
    pipeline->delayIndex = (pipeline->delayIndex + 1) % delayFrames;
    pipeline->lastSuppression = noiseMix;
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

    // Some microphones deliver 100 ms at a time, so the buffer has to cover the wait for the next delivery.
    size_t arrived = (size_t)(writeHead - pipeline->seenWriteHead);
    pipeline->seenWriteHead = writeHead;
    if (arrived > pipeline->burst)
        pipeline->burst = arrived < largestBurst ? arrived : largestBurst;
    bool bursty = pipeline->burst > burstyInput;
    size_t target = bursty ? pipeline->burst / 2 + jitterMargin : targetBuffer; // average level
    size_t start = bursty ? pipeline->burst : targetBuffer;                     // level needed to begin
    size_t limit = bursty ? 2 * pipeline->burst + jitterMargin : maxBuffer;

    if (available > limit + count || (bursty && !pipeline->playing && available > start + count)) {
        readHead = writeHead - start - count;
        atomic_store_explicit(&pipeline->readHead, readHead, memory_order_release);
        available = start + count;
        pipeline->fraction = 0;
    }

    // A small rate correction keeps two independent hardware clocks in sync.
    double correction = ((double)available - (double)target) / 240000.0;
    double step = 1 + fmin(0.005, fmax(-0.005, correction));
    double end = pipeline->fraction + count * step;
    size_t required = (size_t)end + 2;
    if (available < required || (!pipeline->playing && available < start)) {
        pipeline->playing = false;
        pipeline->held = 0;
        memset(left, 0, count * sizeof(*left));
        memset(right, 0, count * sizeof(*right));
        return;
    }

    // Starting a little after a large delivery leaves slack for the next one to arrive late.
    if (bursty && !pipeline->playing && pipeline->held < jitterMargin) {
        pipeline->held += count;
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
