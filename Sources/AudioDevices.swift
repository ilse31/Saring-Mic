import AudioToolbox
import CoreAudio
import Foundation

struct AudioDevice: Identifiable {
    let id: AudioDeviceID
    let uid: String?
    let name: String
    let hasVirtualOutput: Bool
    let isVirtualCable: Bool
    let hasInput: Bool

    static func list() -> [AudioDevice] {
        let system = AudioObjectID(kAudioObjectSystemObject)
        var address = property(kAudioHardwarePropertyDevices)
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(system, &address, 0, nil, &size) == noErr else { return [] }
        var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.stride)
        guard !ids.isEmpty else { return [] }
        let result = ids.withUnsafeMutableBytes {
            AudioObjectGetPropertyData(system, &address, 0, nil, &size, $0.baseAddress!)
        }
        guard result == noErr else { return [] }
        return ids.prefix(Int(size) / MemoryLayout<AudioDeviceID>.stride).compactMap { id in
            guard let name = string(id, kAudioObjectPropertyName) else { return nil }
            let uid = string(id, kAudioDevicePropertyDeviceUID)
            let isCable = uid == "BlackHole2ch_UID" || name == "BlackHole 2ch"
            return AudioDevice(
                id: id,
                uid: uid,
                name: name,
                hasVirtualOutput: isCable && hasStreams(id, kAudioDevicePropertyScopeOutput),
                isVirtualCable: isCable,
                hasInput: hasStreams(id, kAudioDevicePropertyScopeInput)
            )
        }
        .sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
    }

    static var defaultInput: AudioDeviceID {
        var address = property(kAudioHardwarePropertyDefaultInputDevice)
        var id: AudioDeviceID = 0
        var size = UInt32(MemoryLayout<AudioDeviceID>.size)
        let result = AudioObjectGetPropertyData(
            AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &id
        )
        return result == noErr ? id : 0
    }

    private static func property(
        _ selector: AudioObjectPropertySelector,
        _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal
    ) -> AudioObjectPropertyAddress {
        AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
    }

    private static func string(_ id: AudioDeviceID, _ selector: AudioObjectPropertySelector) -> String? {
        var address = property(selector)
        var value: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout.size(ofValue: value))
        let result = withUnsafeMutablePointer(to: &value) {
            AudioObjectGetPropertyData(id, &address, 0, nil, &size, UnsafeMutableRawPointer($0))
        }
        guard result == noErr, let value else { return nil }
        return value.takeRetainedValue() as String
    }

    private static func hasStreams(_ id: AudioDeviceID, _ scope: AudioObjectPropertyScope) -> Bool {
        var address = property(kAudioDevicePropertyStreams, scope)
        var size: UInt32 = 0
        return AudioObjectGetPropertyDataSize(id, &address, 0, nil, &size) == noErr && size > 0
    }
}
