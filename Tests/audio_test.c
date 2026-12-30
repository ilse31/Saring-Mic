#include "AudioPipeline.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void require(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "%s\n", message);
        exit(1);
    }
}

static void check_bypass(void) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize RNNoise");
    audio_pipeline_set_suppression(pipe, 0);

    float input[2048];
    float left[256], right[256];
    audio_pipeline_render(pipe, left, right, 256);
    require(left[0] == 0 && right[255] == 0, "Empty output should be silent");
    for (size_t i = 0; i < 2048; i++) input[i] = (float)i / 4096;
    audio_pipeline_capture(pipe, input, 137);
    audio_pipeline_capture(pipe, input + 137, 1911);
    for (int i = 0; i < 5; i++) audio_pipeline_render(pipe, left, right, 256);
    require(left[100] > 0.039f && left[100] < 0.042f, "Bypass should preserve input");
    for (size_t i = 0; i < 256; i++)
        require(left[i] == right[i], "Virtual output should be dual mono");

    for (int i = 0; i < 12; i++) audio_pipeline_render(pipe, left, right, 256);
    require(left[255] == 0 && right[255] == 0, "Underrun should recover to silence");
    audio_pipeline_capture(pipe, input, 2048);
    audio_pipeline_render(pipe, left, right, 256);
    require(left[100] > 0.1f, "Audio should resume after an underrun");
    audio_pipeline_destroy(pipe);
}

static void check_noise_suppression(void) {
    AudioPipeline *pipe = audio_pipeline_create();
    AudioPipeline *half = audio_pipeline_create();
    require(pipe && half, "Could not initialize RNNoise");
    audio_pipeline_set_suppression(half, 50);

    unsigned generator = 42;
    float input[480], output[480], halfOutput[480], right[480];
    double rawEnergy = 0, outputEnergy = 0, halfEnergy = 0;
    for (int frame = 0; frame < 240; frame++) {
        for (size_t i = 0; i < 480; i++) {
            generator = 1664525u * generator + 1013904223u;
            input[i] = ((float)(generator >> 16) / 32768 - 1) * 0.04f;
        }
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, output, right, 480);
        audio_pipeline_capture(half, input, 480);
        audio_pipeline_render(half, halfOutput, right, 480);
        if (frame < 100) continue;
        for (size_t i = 0; i < 480; i++) {
            require(isfinite(output[i]), "RNNoise output must be finite");
            rawEnergy += input[i] * input[i];
            outputEnergy += output[i] * output[i];
            halfEnergy += halfOutput[i] * halfOutput[i];
        }
    }
    require(outputEnergy > 0, "RNNoise should output an audio signal");
    double reduction = 10 * log10(rawEnergy / outputEnergy);
    printf("Synthetic steady-noise reduction: %.1f dB\n", reduction);
    require(reduction >= 10, "Expected at least 10 dB attenuation for synthetic steady noise");
    require(halfEnergy > rawEnergy / 8 && halfEnergy < rawEnergy / 2,
            "Live suppression at 50% should retain some of the original noise");
    audio_pipeline_destroy(half);
    audio_pipeline_destroy(pipe);
}

static void check_voice_preview(void) {
    enum { count = 480 * 140 + 73 };
    float *input = calloc(count, sizeof(*input));
    float *output = calloc(count + 1, sizeof(*output));
    require(input && output, "Could not allocate test samples");
    unsigned generator = 42;
    for (size_t i = 0; i < count; i++) {
        generator = 1664525u * generator + 1013904223u;
        input[i] = ((float)(generator >> 16) / 32768 - 1) * 0.04f;
    }
    output[count - 1] = NAN;
    output[count] = 123;
    require(audio_preview_render(input, output, count, 100, AudioToneClean, 0, 0), "Preview filtering failed");
    require(isfinite(output[count - 1]) && output[count] == 123, "Preview should preserve the exact sample count");
    double rawEnergy = 0, filteredEnergy = 0;
    for (size_t i = 48000; i < count; i++) {
        rawEnergy += input[i] * input[i];
        filteredEnergy += output[i] * output[i];
    }
    require(filteredEnergy > 0 && filteredEnergy < rawEnergy / 10, "Preview should reduce steady noise");
    float *half = calloc(count, sizeof(*half));
    require(half && audio_preview_render(input, half, count, 50, AudioToneClean, 0, 0),
            "Partial noise suppression preview failed");
    for (size_t i = 0; i < count; i++)
        require(fabsf(half[i] - (input[i] + output[i]) * 0.5f) < 0.000001f,
                "Partial noise suppression must blend time-aligned dry and filtered samples");
    free(half);
    free(input);
    free(output);
}

static void check_recording_effects(void) {
    float impulse[] = {0.5f};
    size_t count = audio_preview_output_count(1, 100, 0);
    require(count == 5281, "Echo preview should keep an extra 110 ms of audio");
    float *output = calloc(count + 1, sizeof(*output));
    require(output != NULL, "Could not allocate echo test samples");
    output[count] = 123;
    require(audio_preview_render(impulse, output, 1, 0, AudioToneClean, 100, 0), "Echo preview failed");
    require(output[0] == impulse[0], "Echo should preserve the direct signal");
    require(output[1] == 0 && output[5279] == 0 && output[5280] > 0.05f &&
            output[count] == 123, "Echo should add one quiet, delayed repeat");
    float fullEcho = output[5280];
    require(audio_preview_render(impulse, output, 1, 0, AudioToneClean, 50, 0), "Partial echo preview failed");
    require(output[0] == impulse[0] && output[5280] == fullEcho * 0.5f,
            "Echo level must scale the repeat without changing the direct signal");
    free(output);

    enum { sampleCount = 9600 };
    float input[sampleCount], studio[sampleCount];
    double originalEnergy = 0, studioEnergy = 0;
    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.8f * sinf((float)i * 0.13089969f);
    require(audio_preview_render(input, studio, sampleCount, 0, AudioToneStudio, 0, 0), "Studio preview failed");
    for (size_t i = sampleCount / 2; i < sampleCount; i++) {
        originalEnergy += input[i] * input[i];
        studioEnergy += studio[i] * studio[i];
        require(isfinite(studio[i]) && fabsf(studio[i]) < 1, "Studio should keep signal within headroom");
    }
    require(studioEnergy < originalEnergy * 0.8 && studioEnergy > originalEnergy * 0.15,
            "Studio should compress loud input while retaining the signal");

    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.025f * sinf((float)i * 0.39269908f);
    require(audio_preview_render(input, studio, sampleCount, 0, AudioToneStudio, 0, 0), "Studio EQ preview failed");
    require(fabsf(studio[5204]) > 1.75f * fabsf(input[5204]),
            "Studio should make quiet speech presence audibly stronger");

    originalEnergy = studioEnergy = 0;
    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.025f * sinf((float)i * 0.044505896f);
    require(audio_preview_render(input, studio, sampleCount, 0, AudioToneStudio, 0, 0), "Studio low-mid EQ failed");
    for (size_t i = sampleCount / 2; i < sampleCount; i++) {
        originalEnergy += input[i] * input[i];
        studioEnergy += studio[i] * studio[i];
    }
    require(studioEnergy < originalEnergy * 0.9, "Studio should cut low-mid buildup after makeup gain");
}

static void check_concert_tone(void) {
    enum { count = 9600 };
    const float frequencies[] = {45, 280, 2800, 2800};
    const float amplitudes[] = {0.025f, 0.025f, 0.025f, 0.8f};
    const double minRatios[] = {0.1, 0.45, 1.5, 0.2};
    const double maxRatios[] = {0.4, 0.8, 2.5, 0.8};
    float input[count], output[count];

    for (size_t band = 0; band < sizeof(frequencies) / sizeof(frequencies[0]); band++) {
        for (size_t i = 0; i < count; i++)
            input[i] = amplitudes[band] * sinf(6.283185307f * frequencies[band] * i / 48000);
        require(audio_preview_render(input, output, count, 0, AudioToneConcert, 0, 0),
                "Concert tone preview failed");

        double dry = 0, processed = 0;
        for (size_t i = count / 2; i < count; i++) {
            require(isfinite(output[i]) && fabsf(output[i]) < 1, "Concert tone should keep headroom");
            dry += input[i] * input[i];
            processed += output[i] * output[i];
        }
        double ratio = processed / dry;
        require(ratio >= minRatios[band] && ratio <= maxRatios[band],
                "Concert tone should reduce rumble and low mids, lift presence and compress loud notes");
    }
}

static void check_live_concert_tone(void) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize live concert tone");
    audio_pipeline_set_suppression(pipe, 0);

    double energy[3] = {0};
    for (size_t frame = 0; frame < 60; frame++) {
        float input[480], left[480], right[480];
        if (frame == 20) audio_pipeline_set_effects(pipe, AudioToneConcert, 0, 0);
        if (frame == 40) audio_pipeline_set_effects(pipe, AudioToneClean, 0, 0);
        for (size_t i = 0; i < 480; i++)
            input[i] = 0.025f * sinf(6.283185307f * 2800 * i / 48000);
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, left, right, 480);
        if (frame % 20 >= 10) {
            for (size_t i = 0; i < 480; i++) {
                require(left[i] == right[i], "Live concert tone should preserve dual mono");
                energy[frame / 20] += left[i] * left[i];
            }
        }
    }
    require(energy[0] > 0 && energy[1] > 1.5 * energy[0] &&
            fabs(energy[2] - energy[0]) < 0.05 * energy[0],
            "Live concert tone should boost presence and return to clean when switched off");
    audio_pipeline_destroy(pipe);
}

// Power of the processed tone relative to the input, measured after the filters settle.
static double tone_power_ratio(AudioTone tone, float frequency, float amplitude) {
    enum { count = 9600 };
    float input[count], output[count];
    for (size_t i = 0; i < count; i++)
        input[i] = amplitude * sinf(6.283185307f * frequency * i / 48000);
    require(audio_preview_render(input, output, count, 0, tone, 0, 0), "Tone preview failed");
    double dry = 0, processed = 0;
    for (size_t i = count / 2; i < count; i++) {
        require(isfinite(output[i]) && fabsf(output[i]) < 1, "Voice tones should keep headroom");
        dry += input[i] * input[i];
        processed += output[i] * output[i];
    }
    return processed / dry;
}

static void check_deep_tone(void) {
    require(tone_power_ratio(AudioToneDeep, 150, 0.025f) > 1.8, "Deep tone should thicken the low voice");
    require(tone_power_ratio(AudioToneDeep, 4000, 0.025f) < 0.4, "Deep tone should darken the highs");
    tone_power_ratio(AudioToneDeep, 150, 0.8f);
}

// Share of a low note that turns into fizz: breath and rasp show up as fast sample-to-sample changes.
static double tone_roughness(AudioTone tone) {
    enum { count = 48000 };
    static float input[count], output[count];
    for (size_t i = 0; i < count; i++)
        input[i] = 0.2f * sinf(6.283185307f * 200 * i / 48000);
    require(audio_preview_render(input, output, count, 0, tone, 0, 0), "Tone preview failed");
    double fast = 0, total = 0;
    for (size_t i = count / 2; i < count; i++) {
        float change = output[i] - 2 * output[i - 1] + output[i - 2];
        fast += change * change;
        total += output[i] * output[i];
    }
    return fast / total;
}

static void check_husky_tone(void) {
    require(tone_roughness(AudioToneHusky) > 20 * tone_roughness(AudioToneClean),
            "Husky tone should add breath and rasp");
    tone_power_ratio(AudioToneHusky, 200, 0.8f);
    float silence[4800] = {0}, output[4800];
    require(audio_preview_render(silence, output, 4800, 0, AudioToneHusky, 0, 0), "Husky preview failed");
    for (size_t i = 0; i < 4800; i++)
        require(output[i] == 0, "Husky tone must not hiss during silence");
}

// Loud content above 6 kHz on a low voice is heard as crinkling plastic.
static void check_husky_does_not_crackle(void) {
    enum { count = 96000 };
    static float input[count], output[count];
    for (size_t i = 0; i < count; i++)
        for (int harmonic = 1; harmonic <= 12; harmonic++)
            input[i] += 0.12f * sinf(6.283185307f * 130 * harmonic * i / 48000) / harmonic;
    require(audio_preview_render(input, output, count, 0, AudioToneHusky, 0, 0), "Husky preview failed");

    // Fourth-order 6 kHz high-pass.
    float state[4] = {0};
    double high = 0, total = 0;
    for (size_t i = 0; i < count; i++) {
        float sample = output[i];
        for (int stage = 0; stage < 2; stage++) {
            float *z = &state[2 * stage];
            float filtered = 0.569035594f * sample + z[0];
            z[0] = -1.138071187f * sample + 0.942809042f * filtered + z[1];
            z[1] = 0.569035594f * sample - 0.333333333f * filtered;
            sample = filtered;
        }
        if (i < count / 2) continue;
        high += sample * sample;
        total += output[i] * output[i];
    }
    require(high < 0.001 * total, "Husky tone must not crackle above 6 kHz");
}

static void check_live_new_tone(AudioTone tone) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize live tone");
    audio_pipeline_set_suppression(pipe, 0);
    double energy[3] = {0};
    for (size_t frame = 0; frame < 60; frame++) {
        float input[480], left[480], right[480];
        if (frame == 20) audio_pipeline_set_effects(pipe, tone, 0, 0);
        if (frame == 40) audio_pipeline_set_effects(pipe, AudioToneClean, 0, 0);
        for (size_t i = 0; i < 480; i++)
            input[i] = 0.025f * sinf(6.283185307f * 200 * i / 48000);
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, left, right, 480);
        if (frame % 20 >= 10)
            for (size_t i = 0; i < 480; i++) energy[frame / 20] += left[i] * left[i];
    }
    require(energy[0] > 0 && energy[1] > 1.2 * energy[0] &&
            fabs(energy[2] - energy[0]) < 0.05 * energy[0],
            "Live voice tone should be audible and return to clean when switched off");
    audio_pipeline_destroy(pipe);
}

static void check_live_echo(unsigned percent) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize live effects");
    audio_pipeline_set_suppression(pipe, 0);

    size_t directAt = 0, echoAt = 0;
    float directPeak = 0, echoPeak = 0, bypassPeak = 0;
    for (size_t frame = 0; frame < 63; frame++) {
        float input[480] = {0};
        float left[480], right[480];
        if (frame == 12) audio_pipeline_set_effects(pipe, AudioToneClean, percent, 0);
        if (frame == 35) audio_pipeline_set_effects(pipe, AudioToneClean, 0, 0);
        if (frame == 20 || frame == 40) input[240] = 0.5f;
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, left, right, 480);
        for (size_t i = 0; i < 480; i++) {
            if (frame >= 20 && frame < 30 && left[i] > directPeak) {
                directPeak = left[i];
                directAt = frame * 480 + i;
            }
            if (frame >= 30 && frame < 40 && left[i] > echoPeak) {
                echoPeak = left[i];
                echoAt = frame * 480 + i;
            }
            if (frame >= 50) bypassPeak = fmaxf(bypassPeak, fabsf(left[i]));
        }
    }
    float mix = (float)percent / 100;
    require(directPeak > 0.24f && echoPeak > 0.035f * mix && echoPeak < 0.09f * mix,
            "Live echo should preserve the voice and add a quiet repeat");
    require(echoAt >= directAt + 5268 && echoAt <= directAt + 5292,
            "Live echo timing should match the preview");
    require(bypassPeak == 0, "Turning echo off should remove the delayed repeat");
    audio_pipeline_destroy(pipe);
}

static void check_reverb_preview(void) {
    enum { count = 48000 };
    float impulse[] = {0.5f};
    float output[count + 2];
    require(audio_preview_output_count(0, 100, 100) == 0, "Empty preview should have no tail");
    require(audio_preview_output_count(1, 100, 100) == count + 1,
            "Reverb preview should have room for a decaying tail");
    output[count + 1] = 123;
    require(audio_preview_render(impulse, output, 1, 0, AudioToneClean, 0, 100), "Reverb preview failed");
    require(output[0] == impulse[0] && output[count + 1] == 123,
            "Reverb should preserve the direct impulse and respect output length");
    double early = 0, late = 0;
    for (size_t i = 1; i <= count; i++) {
        require(isfinite(output[i]) && fabsf(output[i]) <= 1, "Reverb output must stay within range");
        if (i < 4800) early += output[i] * output[i];
        if (i >= 4800 && i < 9600) late += output[i] * output[i];
    }
    require(early > 0.00001 && late > 0.00000001 && late < early,
            "Reverb should add a decaying tail across successive time windows");
    require(fabsf(output[count]) < 0.0001, "Reverb should be quiet by the end of preview");
    float half[count + 1];
    require(audio_preview_render(impulse, half, 1, 0, AudioToneClean, 0, 50), "Partial reverb preview failed");
    require(half[0] == impulse[0], "Partial reverb must preserve the direct signal");
    for (size_t i = 1; i <= count; i++)
        require(fabsf(half[i] - output[i] * 0.5f) < 0.000001f,
                "Reverb level must scale the reflected signal");
}

static float check_live_reverb(unsigned percent) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize live reverb");
    audio_pipeline_set_suppression(pipe, 0);

    float wetPeak = 0, bypassPeak = 0;
    for (size_t frame = 0; frame < 85; frame++) {
        float input[480] = {0}, left[480], right[480];
        if (frame == 12) audio_pipeline_set_effects(pipe, AudioToneClean, 0, percent);
        if (frame == 45) audio_pipeline_set_effects(pipe, AudioToneClean, 0, 0);
        if (frame == 20 || frame == 60) input[240] = 0.5f;
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, left, right, 480);
        for (size_t i = 0; i < 480; i++) {
            if (frame >= 29 && frame < 45) {
                require(left[i] == right[i], "Live reverb should preserve dual mono");
                wetPeak = fmaxf(wetPeak, fabsf(left[i]));
            }
            if (frame >= 69) bypassPeak = fmaxf(bypassPeak, fabsf(left[i]));
        }
    }
    require(wetPeak > 0.005f && wetPeak < 0.2f, "Live reverb should add a quiet tail");
    require(bypassPeak == 0, "Turning reverb off should remove its tail");
    audio_pipeline_destroy(pipe);
    return wetPeak;
}

// macOS hands over microphone audio in 100 ms bursts; playback must not run dry between them.
static void check_bursty_capture(size_t burst, size_t piece) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize bursty capture");
    audio_pipeline_set_suppression(pipe, 0);

    float input[4800], left[512], right[512];
    for (size_t i = 0; i < 4800; i++) input[i] = 0.25f;
    size_t captured = 0, rendered = 0, silent = 0;
    while (rendered < 48000 * 30) {
        while (captured <= rendered) {
            for (size_t i = 0; i < burst; i += piece)
                audio_pipeline_capture(pipe, input, piece);
            captured += burst;
        }
        audio_pipeline_render(pipe, left, right, 512);
        rendered += 512;
        if (rendered <= 48000) continue;
        for (size_t i = 0; i < 512; i++)
            if (left[i] == 0) silent++;
    }
    require(silent == 0, "Bursty microphone input must play without dropouts");
    audio_pipeline_destroy(pipe);
}

// Same situation as the Windows smoke test: one large delivery must be heard without waiting for another.
static void check_single_burst_plays(void) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize single burst");
    audio_pipeline_set_suppression(pipe, 0);
    float input[480 * 7], left[480], right[480], peak = 0;
    for (size_t i = 0; i < 480 * 7; i++) input[i] = 0.25f;
    audio_pipeline_capture(pipe, input, 480 * 7);
    for (int block = 0; block < 6; block++) {
        audio_pipeline_render(pipe, left, right, 480);
        for (size_t i = 0; i < 480; i++) peak = fmaxf(peak, left[i]);
    }
    require(peak > 0.2f, "A single large delivery must reach the output");
    audio_pipeline_destroy(pipe);
}

int main(void) {
    check_bypass();
    check_single_burst_plays();
    check_bursty_capture(480, 480);
    check_bursty_capture(4800, 4800);
    check_bursty_capture(4800, 960);
    check_noise_suppression();
    check_voice_preview();
    check_recording_effects();
    check_concert_tone();
    check_live_concert_tone();
    check_deep_tone();
    check_husky_tone();
    check_husky_does_not_crackle();
    check_live_new_tone(AudioToneHusky);
    check_live_new_tone(AudioToneDeep);
    check_live_echo(100);
    check_live_echo(50);
    check_reverb_preview();
    float fullReverb = check_live_reverb(100);
    float halfReverb = check_live_reverb(50);
    require(fabsf(halfReverb - fullReverb * 0.5f) < 0.000001f, "Live reverb level must scale the reflected signal");
    puts("Audio pipeline checks passed.");
}
