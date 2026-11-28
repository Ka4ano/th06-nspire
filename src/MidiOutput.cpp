/* Nspire port: MIDI output is absent (audio removed). All methods are no-ops. */
#include "MidiOutput.hpp"
#include "inttypes.hpp"
#include <cstring>

MidiOutput::MidiOutput()
{
    std::memset(midiFileData, 0, sizeof(midiFileData));
    numTracks = 0;
    format = 0;
    divisions = 0;
    tempo = 0;
    elapsedMS = 0;
    tickBase = 0;
    tracks = nullptr;
    lastTimerTicks = 0;
    fadeOutVolumeMultiplier = 1.0f;
    fadeOutLastSetVolume = 0;
    fadeOutFlag = false;
    fadeOutInterval = 0;
    fadeOutElapsedMS = 0;
    loopPointTempo = 0;
    loopPointMSCount = 0;
    loopPointBaseTicks = 0;
}

MidiOutput::~MidiOutput()
{
}

ZunResult MidiOutput::StopPlayback() { return ZUN_SUCCESS; }
void MidiOutput::LoadTracks() {}
void MidiOutput::ClearTracks() {}
ZunResult MidiOutput::ReadFileData(u32 idx, const char *path) { return ZUN_SUCCESS; }
void MidiOutput::ReleaseFileData(u32 idx) {}
void MidiOutput::ProcessMsg(MidiTrack *track) {}
ZunResult MidiOutput::ParseFile(i32 idx) { return ZUN_SUCCESS; }
ZunResult MidiOutput::LoadFile(const char *midiPath) { return ZUN_SUCCESS; }
ZunResult MidiOutput::Play() { return ZUN_SUCCESS; }
u32 MidiOutput::SetFadeOut(u32 ms) { return ms; }
void MidiOutput::FadeOutSetVolume(i32 volume) {}
u32 MidiOutput::ReadVariableLength(u8 **curTrackDataCursor) { return 0; }
