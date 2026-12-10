
#include "Precomp.h"
#ifdef __NetBSD__
#include "NetBSDAudioPlayer.h"
#include "../AudioSource.h"
#include <sys/types.h>
#include <sys/audioio.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <algorithm>
#include <stdexcept>

NetBSDAudioPlayer::NetBSDAudioPlayer(std::unique_ptr<AudioSource> audiosource) : source(std::move(audiosource))
{
	audio_fd = open("/dev/audio", O_WRONLY);
	if (audio_fd < 0)
		throw std::runtime_error("Could not open /dev/audio");

	auto configure_rate = [this](int rate) -> bool
	{
		audio_info_t info;
		AUDIO_INITINFO(&info);
		info.play.sample_rate = static_cast<unsigned int>(rate);
		info.play.channels = 2;
		info.play.precision = 16;
		info.play.encoding = AUDIO_ENCODING_SLINEAR_LE;
		info.blocksize = static_cast<unsigned int>(fragment_frames * 2 * sizeof(int16_t));
		if (ioctl(audio_fd, AUDIO_SETINFO, &info) < 0)
			return false;
		if (ioctl(audio_fd, AUDIO_GETINFO, &info) == 0 && info.play.sample_rate > 0)
			mixing_frequency = static_cast<int>(info.play.sample_rate);
		else
			mixing_frequency = rate;
		return true;
	};

	int requested = source ? source->GetFrequency() : 22050;
	if (!configure_rate(requested))
	{
		if (!configure_rate(22050) && !configure_rate(44100))
		{
			close(audio_fd);
			audio_fd = -1;
			throw std::runtime_error("Could not configure /dev/audio for 16-bit stereo PCM");
		}
	}

	if (source->GetFrequency() != mixing_frequency)
	{
		source = AudioSource::CreateResampler(mixing_frequency, std::move(source));
	}

	mix_buffer.resize(static_cast<size_t>(fragment_frames) * 2);
	pcm_buffer.resize(static_cast<size_t>(fragment_frames) * 2);
	start_mixer_thread();
}

NetBSDAudioPlayer::~NetBSDAudioPlayer()
{
	stop_mixer_thread();
	if (audio_fd >= 0)
	{
		close(audio_fd);
		audio_fd = -1;
	}
}

void NetBSDAudioPlayer::mix_fragment()
{
	size_t count = static_cast<size_t>(fragment_frames) * 2;
	float* output = mix_buffer.data();

	if (source)
	{
		int channels = source->GetChannels();
		if (channels == 2)
		{
			size_t samplesread = source->ReadSamples(output, count);
			output += samplesread;
			count -= samplesread;
		}
		else if (channels == 1)
		{
			size_t samplesread = source->ReadSamples(output, count / 2);
			for (size_t i = 0; i < samplesread; i++)
			{
				size_t src = samplesread - 1 - i;
				size_t dst = src * 2;
				output[dst] = output[dst + 1] = output[src];
			}
			output += samplesread * 2;
			count -= samplesread * 2;
		}
	}

	while (count > 0)
	{
		*(output++) = 0.0f;
		count--;
	}

	const size_t total = mix_buffer.size();
	for (size_t i = 0; i < total; i++)
	{
		float s = std::clamp(mix_buffer[i], -1.0f, 1.0f);
		pcm_buffer[i] = static_cast<int16_t>(s * 32767.0f);
	}
}

void NetBSDAudioPlayer::write_fragment()
{
	const uint8_t* ptr = reinterpret_cast<const uint8_t*>(pcm_buffer.data());
	size_t remaining = pcm_buffer.size() * sizeof(int16_t);
	while (remaining > 0 && !mixer_stop_flag.load(std::memory_order_relaxed))
	{
		ssize_t written = write(audio_fd, ptr, remaining);
		if (written < 0)
		{
			if (errno == EINTR)
				continue;
			mixer_stop_flag.store(true, std::memory_order_relaxed);
			break;
		}
		if (written == 0)
			break;
		ptr += written;
		remaining -= static_cast<size_t>(written);
	}
}

void NetBSDAudioPlayer::mixer_thread_main()
{
	while (!mixer_stop_flag.load(std::memory_order_relaxed))
	{
		mix_fragment();
		write_fragment();
	}
}

void NetBSDAudioPlayer::start_mixer_thread()
{
	mixer_stop_flag.store(false, std::memory_order_relaxed);
	mixer_thread = std::thread([this]() { mixer_thread_main(); });
}

void NetBSDAudioPlayer::stop_mixer_thread()
{
	mixer_stop_flag.store(true, std::memory_order_relaxed);
	if (mixer_thread.joinable())
		mixer_thread.join();
}
#endif
