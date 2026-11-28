#include "SoundPlayer.hpp"

SoundPlayer g_SoundPlayer;

SoundPlayer::SoundPlayer()
{
    soundBuffersToPlay[0] = soundBuffersToPlay[1] = soundBuffersToPlay[2] = -1;
    isLooping = false;
}

ZunResult SoundPlayer::InitializeDSound()
{
    return ZUN_SUCCESS;
}
ZunResult SoundPlayer::InitSoundBuffers()
{
    return ZUN_SUCCESS;
}
ZunResult SoundPlayer::Release(void)
{
    return ZUN_SUCCESS;
}
ZunResult SoundPlayer::LoadSound(i32 idx, const char *path, f32 volumeMultiplier)
{
    return ZUN_SUCCESS;
}
void SoundPlayer::PlaySounds()
{
}
void SoundPlayer::PlaySoundByIdx(SoundIdx idx)
{
}
ZunResult SoundPlayer::PlayBGM(bool isLooping)
{
    return ZUN_SUCCESS;
}
void SoundPlayer::StopBGM()
{
}
void SoundPlayer::FadeOut(f32 seconds)
{
}
ZunResult SoundPlayer::LoadWav(const char *path)
{
    return ZUN_SUCCESS;
}
ZunResult SoundPlayer::LoadPos(const char *path)
{
    return ZUN_SUCCESS;
}
