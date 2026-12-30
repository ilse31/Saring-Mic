#ifndef AUDIO_PIPELINE_H
#define AUDIO_PIPELINE_H

#include <stdbool.h>
#include <stddef.h>

typedef struct AudioPipeline AudioPipeline;

typedef enum {
    AudioToneClean,
    AudioToneStudio,
    AudioToneConcert,
    AudioToneHusky,
    AudioToneDeep,
} AudioTone;

AudioPipeline *audio_pipeline_create(void);
void audio_pipeline_destroy(AudioPipeline *pipeline);
void audio_pipeline_set_suppression(AudioPipeline *pipeline, unsigned percent);
void audio_pipeline_set_effects(AudioPipeline *pipeline, AudioTone tone, unsigned echo, unsigned reverb);
void audio_pipeline_capture(AudioPipeline *pipeline, const float *samples, size_t count);
void audio_pipeline_render(AudioPipeline *pipeline, float *left, float *right, size_t count);
size_t audio_preview_output_count(size_t input_count, unsigned echo, unsigned reverb);
bool audio_preview_render(const float *input, float *output, size_t count, unsigned suppression,
                          AudioTone tone, unsigned echo, unsigned reverb);

#endif
