import AVFoundation

@main
struct CaptureTest {
    static func main() throws {
        for rate in [16_000.0, 44_100.0, 48_000.0] {
            let pipeline = try Pipeline()
            audio_pipeline_set_suppression(pipeline.pointer, false)
            let format = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2)!
            let frameCount = Int(rate / 20)
            let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(frameCount))!
            buffer.frameLength = AVAudioFrameCount(frameCount)
            let capture = try MicrophoneCapture(format: format) { samples, count in
                audio_pipeline_capture(pipeline.pointer, samples, count)
            }
            let samples = buffer.floatChannelData!
            var left = [Float](repeating: 0, count: 480)
            var right = left
            var crossings = 0
            var previous: Float = 0
            var energy: Float = 0

            for block in 0..<30 {
                for frame in 0..<frameCount {
                    let time = Double(block * frameCount + frame) / rate
                    samples[0][frame] = 0.2 * Float(sin(2 * .pi * 440 * time))
                    samples[1][frame] = 0
                }
                capture.accept(buffer)
                for _ in 0..<5 {
                    audio_pipeline_render(pipeline.pointer, &left, &right, left.count)
                    if block < 10 { continue }
                    for sample in left {
                        if previous < 0 && sample >= 0 { crossings += 1 }
                        previous = sample
                        energy += sample * sample
                    }
                    precondition(left == right)
                }
            }

            precondition((435...445).contains(crossings), "Incorrect frequency at \(rate) Hz: \(crossings)")
            precondition(energy / 48_000 > 0.017, "Samples were dropped at \(rate) Hz")
            print("Stereo input at \(Int(rate)) Hz converted to 48 kHz dual mono.")
        }
    }
}
