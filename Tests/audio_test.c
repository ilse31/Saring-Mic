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
    audio_pipeline_set_suppression(pipe, false);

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
    require(pipe != NULL, "Could not initialize RNNoise");

    unsigned generator = 42;
    float input[480], output[480], right[480];
    double rawEnergy = 0, outputEnergy = 0;
    for (int frame = 0; frame < 240; frame++) {
        for (size_t i = 0; i < 480; i++) {
            generator = 1664525u * generator + 1013904223u;
            input[i] = ((float)(generator >> 16) / 32768 - 1) * 0.04f;
        }
        audio_pipeline_capture(pipe, input, 480);
        audio_pipeline_render(pipe, output, right, 480);
        if (frame < 100) continue;
        for (size_t i = 0; i < 480; i++) {
            require(isfinite(output[i]), "RNNoise output must be finite");
            rawEnergy += input[i] * input[i];
            outputEnergy += output[i] * output[i];
        }
    }
    require(outputEnergy > 0, "RNNoise should output an audio signal");
    double reduction = 10 * log10(rawEnergy / outputEnergy);
    printf("Synthetic steady-noise reduction: %.1f dB\n", reduction);
    require(reduction >= 10, "Expected at least 10 dB attenuation for synthetic steady noise");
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
    require(audio_preview_render(input, output, count, true, false, false), "Preview filtering failed");
    require(isfinite(output[count - 1]) && output[count] == 123, "Preview should preserve the exact sample count");
    double rawEnergy = 0, filteredEnergy = 0;
    for (size_t i = 48000; i < count; i++) {
        rawEnergy += input[i] * input[i];
        filteredEnergy += output[i] * output[i];
    }
    require(filteredEnergy > 0 && filteredEnergy < rawEnergy / 10, "Preview should reduce steady noise");
    free(input);
    free(output);
}

static void check_recording_effects(void) {
    float impulse[] = {0.5f};
    size_t count = audio_preview_output_count(1, true);
    require(count == 5281, "Echo preview should keep an extra 110 ms of audio");
    float *output = calloc(count + 1, sizeof(*output));
    require(output != NULL, "Could not allocate echo test samples");
    output[count] = 123;
    require(audio_preview_render(impulse, output, 1, false, false, true), "Echo preview failed");
    require(output[0] == impulse[0], "Echo should preserve the direct signal");
    require(output[1] == 0 && output[5279] == 0 && output[5280] > 0.05f &&
            output[count] == 123, "Echo should add one quiet, delayed repeat");
    free(output);

    enum { sampleCount = 9600 };
    float input[sampleCount], studio[sampleCount];
    double originalEnergy = 0, studioEnergy = 0;
    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.8f * sinf((float)i * 0.13089969f);
    require(audio_preview_render(input, studio, sampleCount, false, true, false), "Studio preview failed");
    for (size_t i = sampleCount / 2; i < sampleCount; i++) {
        originalEnergy += input[i] * input[i];
        studioEnergy += studio[i] * studio[i];
        require(isfinite(studio[i]) && fabsf(studio[i]) < 1, "Studio should keep signal within headroom");
    }
    require(studioEnergy < originalEnergy * 0.8 && studioEnergy > originalEnergy * 0.15,
            "Studio should compress loud input while retaining the signal");

    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.025f * sinf((float)i * 0.39269908f);
    require(audio_preview_render(input, studio, sampleCount, false, true, false), "Studio EQ preview failed");
    require(fabsf(studio[5204]) > 1.75f * fabsf(input[5204]),
            "Studio should make quiet speech presence audibly stronger");

    originalEnergy = studioEnergy = 0;
    for (size_t i = 0; i < sampleCount; i++)
        input[i] = 0.025f * sinf((float)i * 0.044505896f);
    require(audio_preview_render(input, studio, sampleCount, false, true, false), "Studio low-mid EQ failed");
    for (size_t i = sampleCount / 2; i < sampleCount; i++) {
        originalEnergy += input[i] * input[i];
        studioEnergy += studio[i] * studio[i];
    }
    require(studioEnergy < originalEnergy * 0.9, "Studio should cut low-mid buildup after makeup gain");
}

static void check_live_echo(void) {
    AudioPipeline *pipe = audio_pipeline_create();
    require(pipe != NULL, "Could not initialize live effects");
    audio_pipeline_set_suppression(pipe, false);

    size_t directAt = 0, echoAt = 0;
    float directPeak = 0, echoPeak = 0, bypassPeak = 0;
    for (size_t frame = 0; frame < 63; frame++) {
        float input[480] = {0};
        float left[480], right[480];
        if (frame == 12) audio_pipeline_set_effects(pipe, false, true);
        if (frame == 35) audio_pipeline_set_effects(pipe, false, false);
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
    require(directPeak > 0.24f && echoPeak > 0.035f && echoPeak < 0.09f,
            "Live echo should preserve the voice and add a quiet repeat");
    require(echoAt >= directAt + 5268 && echoAt <= directAt + 5292,
            "Live echo timing should match the preview");
    require(bypassPeak == 0, "Turning echo off should remove the delayed repeat");
    audio_pipeline_destroy(pipe);
}

int main(void) {
    check_bypass();
    check_noise_suppression();
    check_voice_preview();
    check_recording_effects();
    check_live_echo();
    puts("Audio pipeline checks passed.");
}
