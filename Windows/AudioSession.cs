using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using NAudio.CoreAudioApi;
using NAudio.Wave;

namespace SaringMic;

internal enum Tone { Clean, Studio, Concert }

internal readonly record struct AudioSettings(bool Suppression, Tone Tone, bool Echo, bool Reverb);

internal sealed unsafe class AudioPipeline : SafeHandleZeroOrMinusOneIsInvalid, IWaveProvider
{
    internal const int SampleRate = 48000;
    internal static readonly WaveFormat CaptureFormat = WaveFormat.CreateIeeeFloatWaveFormat(SampleRate, 1);
    public WaveFormat WaveFormat { get; } = WaveFormat.CreateIeeeFloatWaveFormat(SampleRate, 2);

    internal AudioPipeline() : base(ownsHandle: true)
    {
        SetHandle(Native.Create());
        if (IsInvalid)
            throw new InvalidOperationException("RNNoise gagal dimulai.");
    }

    protected override bool ReleaseHandle()
    {
        Native.Destroy(handle);
        return true;
    }

    internal void Apply(AudioSettings settings)
    {
        Native.SetSuppression(this, settings.Suppression);
        Native.SetEffects(this, settings.Tone, settings.Echo, settings.Reverb);
    }

    internal void Capture(ReadOnlySpan<byte> bytes)
    {
        var samples = MemoryMarshal.Cast<byte, float>(bytes);
        fixed (float* input = samples)
            Native.Capture(this, input, (nuint)samples.Length);
    }

    public int Read(Span<byte> buffer)
    {
        var stereo = MemoryMarshal.Cast<byte, float>(buffer);
        const int frameSize = 480;
        float* left = stackalloc float[frameSize];
        float* right = stackalloc float[frameSize];
        for (int offset = 0; offset < stereo.Length; offset += frameSize * 2)
        {
            int frames = Math.Min(frameSize, (stereo.Length - offset) / 2);
            if (frames == 0)
                break;
            Native.Render(this, left, right, (nuint)frames);
            for (int i = 0; i < frames; i++)
            {
                stereo[offset + i * 2] = left[i];
                stereo[offset + i * 2 + 1] = right[i];
            }
        }
        return buffer.Length;
    }

    internal static float[] Preview(float[] original, AudioSettings settings)
    {
        nuint count = (nuint)original.Length;
        var processed = new float[checked((int)Native.PreviewLength(count, settings.Echo, settings.Reverb))];
        fixed (float* input = original, output = processed)
        {
            if (!Native.Preview(input, output, count, settings.Suppression, settings.Tone,
                    settings.Echo, settings.Reverb))
                throw new InvalidOperationException("Gagal memproses rekaman.");
        }
        return processed;
    }

    private static class Native
    {
        private const string Library = "SaringMicAudio";

        [DllImport(Library, EntryPoint = "audio_pipeline_create", CallingConvention = CallingConvention.Cdecl)]
        internal static extern IntPtr Create();

        [DllImport(Library, EntryPoint = "audio_pipeline_destroy", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void Destroy(IntPtr pipeline);

        [DllImport(Library, EntryPoint = "audio_pipeline_set_suppression", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void SetSuppression(AudioPipeline pipeline, [MarshalAs(UnmanagedType.I1)] bool enabled);

        [DllImport(Library, EntryPoint = "audio_pipeline_set_effects", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void SetEffects(AudioPipeline pipeline, Tone tone,
            [MarshalAs(UnmanagedType.I1)] bool echo, [MarshalAs(UnmanagedType.I1)] bool reverb);

        [DllImport(Library, EntryPoint = "audio_pipeline_capture", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void Capture(AudioPipeline pipeline, float* input, nuint count);

        [DllImport(Library, EntryPoint = "audio_pipeline_render", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void Render(AudioPipeline pipeline, float* left, float* right, nuint count);

        [DllImport(Library, EntryPoint = "audio_preview_output_count", CallingConvention = CallingConvention.Cdecl)]
        internal static extern nuint PreviewLength(nuint count, [MarshalAs(UnmanagedType.I1)] bool echo,
            [MarshalAs(UnmanagedType.I1)] bool reverb);

        [DllImport(Library, EntryPoint = "audio_preview_render", CallingConvention = CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal static extern bool Preview(float* input, float* output, nuint count,
            [MarshalAs(UnmanagedType.I1)] bool suppression, Tone tone,
            [MarshalAs(UnmanagedType.I1)] bool echo, [MarshalAs(UnmanagedType.I1)] bool reverb);
    }
}

internal sealed class AudioSession : IDisposable
{
    private readonly AudioPipeline pipeline = new();
    private WasapiRecorder? recorder;
    private WasapiPlayer? player;
    private MMDevice? inputDevice;
    private MMDevice? outputDevice;

    internal void Apply(AudioSettings settings) => pipeline.Apply(settings);

    internal void Start(string inputId, string outputId, AudioSettings settings, Action<Exception?> stopped)
    {
        Apply(settings);
        using var devices = new MMDeviceEnumerator();
        inputDevice = devices.GetDevice(inputId);
        outputDevice = devices.GetDevice(outputId);
        recorder = CreateRecorder(inputDevice);
        player = CreatePlayer(outputDevice);
        recorder.DataAvailable += (bytes, _, _, _) => pipeline.Capture(bytes);
        recorder.RecordingStopped += (_, args) => stopped(args.Exception);
        player.PlaybackStopped += (_, args) => stopped(args.Exception);
        player.Init(pipeline);
        recorder.StartRecording();
        player.Play();
    }

    internal static WasapiRecorder CreateRecorder(MMDevice device) => new WasapiRecorderBuilder()
        .WithDevice(device)
        .WithFormat(AudioPipeline.CaptureFormat)
        .WithBufferLength(20)
        .WithMmcssThreadPriority()
        .Build();

    internal static WasapiPlayer CreatePlayer(MMDevice device) => new WasapiPlayerBuilder()
        .WithDevice(device)
        .WithLatency(20)
        .WithMmcssThreadPriority()
        .Build();

    public void Dispose()
    {
        try
        {
            player?.Dispose();
        }
        finally
        {
            try
            {
                recorder?.Dispose();
            }
            finally
            {
                pipeline.Dispose();
                inputDevice?.Dispose();
                outputDevice?.Dispose();
            }
        }
    }
}

internal sealed class VoiceRecording : IWaveProvider
{
    private readonly float[] samples;
    private int position;

    internal VoiceRecording(float[] samples) => this.samples = samples;

    public WaveFormat WaveFormat => AudioPipeline.CaptureFormat;

    public int Read(Span<byte> buffer)
    {
        var destination = MemoryMarshal.Cast<byte, float>(buffer);
        int count = Math.Min(destination.Length, samples.Length - position);
        samples.AsSpan(position, count).CopyTo(destination);
        position += count;
        return count * sizeof(float);
    }
}
