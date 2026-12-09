#pragma once

#include "AudioPlayer.h"
#include <atomic>
#include <thread>
#include <vector>

class NetBSDAudioPlayer : public AudioPlayer
{
public:
	NetBSDAudioPlayer(std::unique_ptr<AudioSource> audiosource);
	~NetBSDAudioPlayer();

	int GetMixingFrequency() const override { return mixing_frequency; }

private:
	void mix_fragment();
	void write_fragment();
	void mixer_thread_main();
	void start_mixer_thread();
	void stop_mixer_thread();

	std::unique_ptr<AudioSource> source;

	int audio_fd = -1;
	int mixing_frequency = 44100;
	int fragment_frames = 1024;

	std::thread mixer_thread;
	std::atomic<bool> mixer_stop_flag{ false };

	std::vector<float> mix_buffer;
	std::vector<int16_t> pcm_buffer;
};
