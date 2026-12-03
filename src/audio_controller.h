// Copyright (c) 2009-2010, Niels Martin Hansen
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
//   * Redistributions of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//   * Neither the name of the Aegisub Group nor the names of its contributors
//     may be used to endorse or promote products derived from this software
//     without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.
//
// Aegisub Project http://www.aegisub.org/

#pragma once

#include <libaegisub/exception.h>
#include <libaegisub/signal.h>

#include <cstdint>
#include <wx/event.h>
#include <wx/power.h>
#include <wx/timer.h>

class AudioPlayer;
class AudioTimingController;
class TimeRange;
namespace agi { class AudioProvider; }
namespace agi { struct Context; }

/// @class AudioController
/// @brief Manage playback of an open audio stream
class AudioController final : public wxEvtHandler, private agi::signal::ConnectionScope {
	agi::Context *context;
	agi::signal::Connection subtitle_save_slot;

	agi::signal::Signal<int> AnnouncePlaybackPosition;
	agi::signal::Signal<> AnnouncePlaybackStop;
	agi::signal::Signal<> AnnounceTimingControllerChanged;
	agi::signal::Signal<> AnnounceAudioPlayerOpened;

	std::unique_ptr<AudioPlayer> player;
	std::unique_ptr<AudioTimingController> timing_controller;
	agi::signal::Connection timing_controller_connection;

	enum PlaybackMode {
		PM_NotPlaying,
		PM_Range,
		PM_PrimaryRange,
		PM_ToEnd
	};
	PlaybackMode playback_mode = PM_NotPlaying;
	int paused_position = -1;

	wxTimer playback_timer;
	agi::AudioProvider *provider = nullptr;
	agi::signal::Connection provider_connection;

	void OnAudioProvider(agi::AudioProvider *new_provider);
	void OnPlaybackTimer(wxTimerEvent &event);
	void OnTimingControllerUpdatedPrimaryRange();
	void OnTimingControllerUpdatedStyleRanges();
	void OnAudioPlayerChanged();

#ifdef wxHAS_POWER_EVENTS
	void OnComputerSuspending(wxPowerEvent &event);
	void OnComputerResuming(wxPowerEvent &event);
#endif

	int64_t MillisecondsFromSamples(int64_t samples) const;
	int64_t SamplesFromMilliseconds(int64_t ms) const;
	int GetDuration() const;

public:
	AudioController(agi::Context *context);
	~AudioController();

	void PlayRange(const TimeRange &range);
	void PlayPrimaryRange();
	void PlayToEndOfPrimary(int start_ms);
	void PlayToEnd(int start_ms);
	void Stop();
	void Pause();
	int GetPausedPosition() const { return paused_position; }
	void ClearPausedPosition() { paused_position = -1; }

	bool IsPlaying();
	int GetPlaybackPosition();
	TimeRange GetPrimaryPlaybackRange() const;
	void SetVolume(double volume);

	AudioTimingController *GetTimingController() const { return timing_controller.get(); }
	void SetTimingController(std::unique_ptr<AudioTimingController> new_controller);

	DEFINE_SIGNAL_ADDERS(AnnouncePlaybackPosition,        AddPlaybackPositionListener)
	DEFINE_SIGNAL_ADDERS(AnnouncePlaybackStop,            AddPlaybackStopListener)
	DEFINE_SIGNAL_ADDERS(AnnounceTimingControllerChanged, AddTimingControllerListener)
	DEFINE_SIGNAL_ADDERS(AnnounceAudioPlayerOpened,       AddAudioPlayerOpenListener)
};
