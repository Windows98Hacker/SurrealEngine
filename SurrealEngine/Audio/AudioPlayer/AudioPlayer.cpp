
#include "Precomp.h"
#include "AudioPlayer.h"
#include "../AudioSource.h"

#ifdef WIN32

#include "WindowsAudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<WindowsAudioPlayer>(std::move(source));
}

#elif defined(__APPLE__)

#include <stdexcept>

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	throw std::runtime_error("Apple backend does not have AudioPlayer");
}

#elif defined(__NetBSD__)

#include "NetBSDAudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<NetBSDAudioPlayer>(std::move(source));
}

#else

#include "AlsaAudioPlayer.h"

std::unique_ptr<AudioPlayer> AudioPlayer::Create(std::unique_ptr<AudioSource> source)
{
	return std::make_unique<AlsaAudioPlayer>(std::move(source));
}

#endif
