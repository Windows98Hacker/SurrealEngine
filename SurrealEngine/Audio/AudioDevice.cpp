
#include "Precomp.h"
#include "AudioDevice.h"
#ifdef HAVE_OPENAL
#include "OpenAL/OpenALAudioDevice.h"
#endif
#include "AudioPlayer/AudioPlayerDevice.h"
#include "NullAudio/NullAudioDevice.h"
#include "LauncherSettings.h"

std::unique_ptr<AudioDevice> AudioDevice::Create(int frequency, int numVoices, int musicBufferCount, int musicBufferSize)
{
	const auto devName = LauncherSettings::Get().AudioDevice.Type;

#ifdef HAVE_OPENAL
	if (devName == AudioDeviceType::OpenAL)
		return std::make_unique<OpenALAudioDevice>(frequency, numVoices, musicBufferCount, musicBufferSize);
	else
#else
	if (devName == AudioDeviceType::OpenAL)
		return std::make_unique<AudioPlayerDevice>();
	else
#endif
	if (devName == AudioDeviceType::AudioPlayer)
		return std::make_unique<AudioPlayerDevice>();
	else
		return std::make_unique<NullAudioDevice>();
}
