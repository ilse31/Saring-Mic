using System.Runtime.InteropServices;
using SaringMic;

static void Check(bool condition, string description)
{
    if (!condition)
        throw new InvalidOperationException(description);
}

var dry = new AudioSettings(0, Tone.Clean, 0, 0);
var original = new float[480];
original[0] = 0.5f;
Check(AudioPipeline.Preview(original, dry).SequenceEqual(original), "Pratinjau bypass harus sama dengan aslinya.");
float[] wet = AudioPipeline.Preview(original, dry with { Reverb = 100 });
Check(wet.Length > original.Length && wet.Skip(original.Length).Any(x => x != 0),
    "Reverb harus menyertakan ekor setelah rekaman.");
float[] half = AudioPipeline.Preview(original, dry with { Reverb = 50 });
Check(half.Length == wet.Length && half[0] == original[0] &&
      half.Zip(wet).Skip(1).All(pair => Math.Abs(pair.First - pair.Second * 0.5f) < 0.000001f),
    "Nilai reverb harus sampai ke mesin audio tanpa dibulatkan menjadi hidup atau mati.");

byte[] pcm = MemoryMarshal.AsBytes(original.AsSpan()).ToArray();
var preview = new VoiceRecording(original);
var playback = new byte[pcm.Length + 4];
Check(preview.Read(playback) == pcm.Length && playback.AsSpan(0, pcm.Length).SequenceEqual(pcm),
    "Putar asli harus mengembalikan byte rekaman yang sama.");
Check(preview.Read(playback) == 0, "Pemutaran harus selesai tepat setelah sampel terakhir.");

using var pipeline = new AudioPipeline();
pipeline.Apply(dry);
var capture = new float[480 * 7];
Array.Fill(capture, 0.25f);
pipeline.Capture(MemoryMarshal.AsBytes(capture.AsSpan()));
var stereo = new float[480 * 2];
var buffer = MemoryMarshal.AsBytes(stereo.AsSpan());
bool heardSignal = false;
for (int block = 0; block < 6; block++)
{
    Check(pipeline.Read(buffer) == buffer.Length, "Output langsung harus mengisi buffer penuh.");
    for (int i = 0; i < stereo.Length; i += 2)
    {
        Check(stereo[i] == stereo[i + 1], "Kanal kiri dan kanan harus identik.");
        heardSignal |= stereo[i] > 0.2f;
    }
}
Check(heardSignal, "Sinyal mikrofon harus muncul di output langsung setelah jeda buffer.");
Console.WriteLine("DSP interop, dual mono and voice preview checks passed.");
