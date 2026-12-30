using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using NAudio.CoreAudioApi;
using NAudio.Wave;

namespace SaringMic;

internal enum Tone { Clean, Studio, Concert, Husky, Deep }

internal readonly record struct AudioSettings(uint Suppression, Tone Tone, uint Echo, uint Reverb);

internal sealed unsafe class AudioPipeline : SafeHandleZeroOrMinusOneIsInvalid, IWaveProvider
{
    internal const int SampleRate = 48000;
    internal static readonly WaveFormat CaptureFormat = WaveFormat.CreateIeeeFloatWaveFormat(SampleRate, 1);
    internal volatile SystemAudioMixer? SystemAudio;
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
        Span<float> music = stackalloc float[frameSize];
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
            SystemAudio?.Mix(stereo.Slice(offset, frames * 2), music[..frames]);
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
        internal static extern void SetSuppression(AudioPipeline pipeline, uint percent);

        [DllImport(Library, EntryPoint = "audio_pipeline_set_effects", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void SetEffects(AudioPipeline pipeline, Tone tone, uint echo, uint reverb);

        [DllImport(Library, EntryPoint = "audio_pipeline_capture", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void Capture(AudioPipeline pipeline, float* input, nuint count);

        [DllImport(Library, EntryPoint = "audio_pipeline_render", CallingConvention = CallingConvention.Cdecl)]
        internal static extern void Render(AudioPipeline pipeline, float* left, float* right, nuint count);

        [DllImport(Library, EntryPoint = "audio_preview_output_count", CallingConvention = CallingConvention.Cdecl)]
        internal static extern nuint PreviewLength(nuint count, uint echo, uint reverb);

        [DllImport(Library, EntryPoint = "audio_preview_render", CallingConvention = CallingConvention.Cdecl)]
        [return: MarshalAs(UnmanagedType.I1)]
        internal static extern bool Preview(float* input, float* output, nuint count, uint suppression,
            Tone tone, uint echo, uint reverb);
    }
}

internal sealed class SystemAudioMixer(int volume)
{
    private readonly BufferedWaveProvider buffer = new(AudioPipeline.CaptureFormat, TimeSpan.FromMilliseconds(150))
    {
        ReadFully = false,
        DiscardOnBufferOverflow = true,
    };

    internal volatile int Volume = volume;

    internal void Capture(ReadOnlySpan<byte> bytes) => buffer.AddSamples(bytes);

    internal void Mix(Span<float> stereo, Span<float> scratch)
    {
        int available = buffer.Read(MemoryMarshal.AsBytes(scratch)) / sizeof(float);
        float gain = Volume / 100f;
        if (gain == 0)
            return;

        for (int frame = 0; frame < available; frame++)
        {
            float sample = scratch[frame] * gain;
            int left = frame * 2;
            stereo[left] = Math.Clamp(stereo[left] + sample, -1f, 1f);
            stereo[left + 1] = Math.Clamp(stereo[left + 1] + sample, -1f, 1f);
        }
    }
}

internal sealed class AudioSession : IDisposable
{
    private readonly AudioPipeline pipeline = new();
    private WasapiRecorder? recorder;
    private WasapiPlayer? player;
    private MMDevice? inputDevice;
    private MMDevice? outputDevice;
    private WasapiRecorder? systemRecorder;
    private MMDevice? systemDevice;

    internal void Apply(AudioSettings settings) => pipeline.Apply(settings);

    internal static bool IsCable(MMDevice device) =>
        device.DeviceFriendlyName.Equals("VB-Audio Virtual Cable", StringComparison.OrdinalIgnoreCase) ||
        device.FriendlyName.Contains("(VB-Audio Virtual Cable)", StringComparison.OrdinalIgnoreCase);

    internal void StartSystemAudio(int volume, Action<Exception?> stopped)
    {
        using var devices = new MMDeviceEnumerator();
        systemDevice = devices.GetDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia);
        if (systemDevice.ID == outputDevice?.ID || IsCable(systemDevice))
            throw new InvalidOperationException("Pilih speaker atau headphone sebagai output default Windows.");

        var mixer = new SystemAudioMixer(volume);
        var capture = new WasapiRecorderBuilder()
            .WithDevice(systemDevice)
            .WithLoopbackCapture()
            .WithFormat(AudioPipeline.CaptureFormat)
            .WithBufferLength(20)
            .WithMmcssThreadPriority()
            .Build();
        systemRecorder = capture;
        capture.DataAvailable += (bytes, _, _, _) => mixer.Capture(bytes);
        capture.RecordingStopped += (_, args) =>
        {
            if (systemRecorder == capture)
                stopped(args.Exception);
        };
        capture.StartRecording();
        pipeline.SystemAudio = mixer;
    }

    internal void SetSystemAudioVolume(int volume)
    {
        if (pipeline.SystemAudio is { } mixer)
            mixer.Volume = volume;
    }

    internal void StopSystemAudio()
    {
        pipeline.SystemAudio = null;
        var capture = systemRecorder;
        systemRecorder = null;
        try
        {
            capture?.Dispose();
        }
        finally
        {
            systemDevice?.Dispose();
            systemDevice = null;
        }
    }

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
            StopSystemAudio();
        }
        finally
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
