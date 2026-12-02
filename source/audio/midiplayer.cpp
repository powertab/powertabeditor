/*
 * Copyright (C) 2011 Cameron White
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "midiplayer.h"

#include <app/settingsmanager.h>
#include <audio/midioutputdevice.h>
#include <audio/settings.h>
#include <boost/rational.hpp>
#include <cassert>
#include <chrono>
#include <midi/midifile.h>
#include <score/generalmidi.h>
#include <score/score.h>
#include <thread>
#include <util/scopeexit.h>

#ifdef _WIN32
#include <objbase.h>
#endif

static const int METRONOME_CHANNEL = 9;

using DurationType = std::chrono::duration<int, std::micro>;

PlaybackRequest::PlaybackRequest(const ConstScoreLocation &start_location)
    : myStartLocation(start_location), myState(State::Pending)
{
}

bool
PlaybackRequest::claim()
{
    State expected = State::Pending;
    return myState.compare_exchange_strong(expected, State::Claimed);
}

bool
PlaybackRequest::cancelIfPending()
{
    State expected = State::Pending;
    return myState.compare_exchange_strong(expected, State::Canceled);
}

void
PlaybackRequest::requestCancellation()
{
    myCancellationRequested = true;
}

bool
PlaybackRequest::isCancellationRequested() const
{
    return myCancellationRequested;
}

void
PlaybackRequest::acknowledgeCompletion()
{
    myCompletionAcknowledged = true;
}

bool
PlaybackRequest::isCompletionAcknowledged() const
{
    return myCompletionAcknowledged;
}

MidiPlayer::MidiPlayer(SettingsManager &settings_manager)
    : mySettingsManager(settings_manager)
{
    mySettingsListener = settings_manager.subscribeToChanges(
        [&]()
        {
            // Always immediately perform any live settings updates if e.g.
            // playback is already running.
            QMetaObject::invokeMethod(this, &MidiPlayer::updateLiveSettings,
                                      Qt::DirectConnection);

            // Add a queued event to check whether the MIDI API/port changed
            // and, if so, tear down and recreate the output device. This is
            // a full RtMidi device teardown/recreate, not a lightweight
            // update - updateDeviceSettings() guards it with a comparison
            // against the last-attempted settings so an unrelated change
            // (e.g. toggling the metronome) doesn't trigger it.
            QMetaObject::invokeMethod(this, &MidiPlayer::updateDeviceSettings);
        });
}

MidiPlayer::~MidiPlayer()
{
    // Matches the CoInitializeEx() call in init().
#ifdef _WIN32
    CoUninitialize();
#endif
}

void
MidiPlayer::init()
{
	// Workaround to fix errors with the Microsoft GS Wavetable Synth on
	// Windows 10 - see http://stackoverflow.com/a/32553208/586978
#ifdef _WIN32
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif

    updateLiveSettings();
    updateDeviceSettings();
}

bool
MidiPlayer::midiDeviceSettingsChanged(
    const std::optional<std::pair<std::string, std::string>> &last_attempted,
    const std::string &new_api, const std::string &new_port)
{
    if (!last_attempted)
        return true;

    return last_attempted->first != new_api ||
           last_attempted->second != new_port;
}

void
MidiPlayer::updateDeviceSettings()
{
    // Load MIDI settings.
    std::string api;
    std::string port;
    {
        auto settings = mySettingsManager.getReadHandle();
        api = settings->get(Settings::MidiApiName);
        port = settings->get(Settings::MidiPortName);
    }

    if (!midiDeviceSettingsChanged(myLastAttemptedMidiDevice, api, port))
        return;

    myLastAttemptedMidiDevice = std::make_pair(api, port);

    // Initialize RtMidi and set the port.
    myDevice = std::make_unique<MidiOutputDevice>();
    if (!myDevice->initialize(api, port))
    {
        myDevice.reset();
        QString msg = tr("Error initializing MIDI output device.");

        msg += "\n\n";
        msg += tr("MIDI interface: '%1'").arg(QString::fromStdString(api));
        msg += "\n";
        msg += tr("MIDI port: '%1'").arg(QString::fromStdString(port));

        // The snap package doesn't have ALSA / JACK access by default, so
        // suggest how to grant access.
#ifdef PTE_BUILDING_FOR_SNAP
        msg += "\n\n";
        msg += tr("The MIDI device may not be accessible. The following "
                  "commands can be run to allow access:");
        msg += "\nsudo snap connect powertabeditor:alsa";
        msg += "\nsudo snap connect powertabeditor:jack1";
#endif

        emit error(msg);
        return;
    }
}

void
MidiPlayer::updateLiveSettings()
{
    auto settings = mySettingsManager.getReadHandle();
    myMetronomeEnabled = settings->get(Settings::MetronomeEnabled);
}

void
MidiPlayer::liveChangePlaybackSpeed(int speed)
{
    myPlaybackSpeed = speed;
}

void
MidiPlayer::liveChangePlayerSettings(int player, uint8_t max_volume,
                                     uint8_t pan)
{
    const int channel = Midi::getPlayerChannel(player);
    myChannelMaxVolumes[channel] = max_volume;
    myChannelPans[channel] = pan;
}

static void
loadMidiSettings(const SettingsManager &settings_manager,
                 MidiFile::LoadOptions &options)
{
    auto settings = settings_manager.getReadHandle();

    options.myMetronomePreset = settings->get(Settings::MetronomePreset) +
                                Midi::MIDI_PERCUSSION_PRESET_OFFSET;
    options.myStrongAccentVel = settings->get(Settings::MetronomeStrongAccent);
    options.myWeakAccentVel = settings->get(Settings::MetronomeWeakAccent);
    options.myVibratoStrength = settings->get(Settings::MidiVibratoLevel);
    options.myWideVibratoStrength =
        settings->get(Settings::MidiWideVibratoLevel);
}

static MidiEventList
mergeMidiEvents(MidiFile &file)
{
    // Merge the MIDI evvents for each track.
    MidiEventList events;
    for (MidiEventList &track : file.getTracks())
    {
        track.convertToAbsoluteTicks();
        events.concat(track);
    }

    // TODO - since each track is already sorted, an n-way merge should be
    // faster.
    std::stable_sort(events.begin(), events.end());
    events.convertToDeltaTicks();

    return events;
}

MidiPlayer::PlaybackResult
MidiPlayer::playEvents(const MidiEventList &events, int ticks_per_beat,
                       const SystemLocation &start_location,
                       const MidiPlaybackSettings &initial_settings,
                       bool allow_count_in, const Score *score)
{
    setPlaybackSettings(initial_settings);

    bool started = false;
    Midi::Tempo beat_duration = Midi::BEAT_DURATION_120_BPM;
    SystemLocation current_location = start_location;
    DurationType clock_drift(0);

    std::array<uint16_t, Midi::NUM_MIDI_CHANNELS_PER_PORT> initial_pitch_wheel;
    initial_pitch_wheel.fill(Midi::DEFAULT_BEND);

    for (const MidiEvent &event : events)
    {
        if (!myIsPlaying)
            return PlaybackResult::Stopped;

        // A seek was requested, so restart the loop from the new location.
        if (mySeekRequested)
            return PlaybackResult::Seek;

        if (event.isTempoChange())
            beat_duration = event.getTempo();

        // Skip note on / off events before the start location, but send events
        // such as instrument changes, pitch wheels, etc.
        // Tempo changes are tracked above and shouldn't be sent out since
        // CoreMidi on OSX complains about them.
        if (!started)
        {
            if (event.getLocation() < start_location)
            {
                if (event.isVolumeChange())
                {
                    // Use MidiOutputDevice::setVolume() so that the volume is
                    // updated when the channel's max volume changes (see
                    // below).
                    if (myDevice)
                        myDevice->setVolume(event.getChannel(), event.getVolume());
                }
                else if (event.isPitchWheel())
                {
                    // On Windows (GS wavetable synth) pitch wheel events seem
                    // to get lost if they're sent too rapidly (bug 395). Just
                    // record the latest pitch bend value and set the final
                    // value before starting playback.
                    initial_pitch_wheel[event.getChannel()] = event.getPitchWheelValue();
                }
                else if (!event.isNoteOnOff() && !event.isTempoChange())
                {
                    if (myDevice)
                        myDevice->sendMessage(event.getData());
                }

                continue;
            }
            else
            {
                if (myDevice)
                {
                    for (int i = 0, n = int(initial_pitch_wheel.size()); i < n;
                         ++i)
                        myDevice->setPitchBend(i, initial_pitch_wheel[i]);
                }

                if (allow_count_in)
                    performCountIn(*score, event.getLocation(), beat_duration);

                started = true;
            }
        }

        auto start_timestamp = std::chrono::high_resolution_clock::now();

        const int delta = event.getTicks();
        assert(delta >= 0);

		// Compute the time in microseconds that we should sleep for, and then
        // adjust for accumulated timing errors (since sleep_for() is not
        // perfectly precise).
        auto sleep_duration = DurationType(static_cast<int64_t>(
            boost::rational_cast<int64_t>(
                boost::rational<int64_t>(delta, ticks_per_beat) *
                beat_duration.count()) *
            (100.0 / myPlaybackSpeed)));

        auto error_correction = std::min(sleep_duration, clock_drift);
        clock_drift -= error_correction;
        sleep_duration -= error_correction;

        if (sleep_duration.count() != 0)
            std::this_thread::sleep_for(sleep_duration);

        // Don't play metronome events if the metronome is disabled.
        // Tempo change events also don't need to be sent since they are
        // handled in this loop. CoreMidi on OSX also complains about them.
        // Similarly, ALSA complains about the meta "track end" events.
        if (!(event.isNoteOnOff() &&
              event.getChannel() == METRONOME_CHANNEL &&
              !myMetronomeEnabled) &&
            !event.isTempoChange() &&
            !event.isTrackEnd() &&
            !event.isVolumeChange())
        {
            if (myDevice)
                myDevice->sendMessage(event.getData());
        }

        if (!event.isMetaMessage() && myDevice)
        {
            const int channel = event.getChannel();
            myDevice->setChannelMaxVolume(channel, myChannelMaxVolumes[channel]);
            myDevice->setPan(channel, myChannelPans[channel]);

            // handle volume change events
            // using device.setVolume() ensures that the maximum volume
            // threshold is taken into consideration
            if (event.isVolumeChange())
                myDevice->setVolume(channel, event.getVolume());
        }

        // Notify listeners of the current playback position.
        if (event.getLocation() != current_location)
        {
            const SystemLocation &new_location = event.getLocation();

            // Don't move backwards unless a repeat occurred.
            if (new_location >= current_location || event.isPositionChange())
            {
                if (new_location.getSystem() != current_location.getSystem())
                    emit playbackSystemChanged(new_location.getSystem());

                emit playbackPositionChanged(new_location.getPosition());

                current_location = new_location;
            }
        }

        // Accumulate any difference between the desired delta time and what
        // actually happened.
        auto end_timestamp = std::chrono::high_resolution_clock::now();
        auto actual_duration = std::chrono::duration_cast<DurationType>(
            end_timestamp - start_timestamp);
        clock_drift += actual_duration - sleep_duration;
    }

    return PlaybackResult::Finished;
}

void
MidiPlayer::playScore(const ConstScoreLocation &start_score_location,
                      const MidiPlaybackSettings &initial_settings,
                      const std::shared_ptr<PlaybackRequest> &request)
{
    // Stop can cancel this request before the worker ever reaches this
    // call (it was already claimed, but the worker hadn't started running
    // it yet) - requestCancellation() is the only signal visible across
    // that gap, since myIsPlaying doesn't exist for this request until it's
    // set below. Exit without touching the score or device if so.
    if (request && request->isCancellationRequested())
    {
        request->acknowledgeCompletion();
        return;
    }

    // Keep myIsPlaying set for the whole session, starting before score
    // setup (loading the MIDI file, merging events) rather than after it,
    // so a Stop that arrives while that setup is still running is reliably
    // seen by stopPlayback()'s wait instead of racing it.
    mySeekRequested = false;
    myIsPlaying = true;
    Util::ScopeExit on_exit([&]()
    {
        myIsPlaying = false;

        // Device cleanup runs here, on the MIDI thread, rather than being
        // left to the UI thread after a blocking wait - that's what let
        // stopPlayback() race updateDeviceSettings()'s unsynchronized
        // myDevice reassignment.
        if (myDevice)
            myDevice->stopAllNotes();

        if (request)
            request->acknowledgeCompletion();
    });

    myStartLocation.emplace(start_score_location);
    const Score &score = start_score_location.getScore();

    MidiFile::LoadOptions options;
    options.myEnableMetronome = true;
    options.myRecordPositionChanges = true;
    loadMidiSettings(mySettingsManager, options);

    MidiFile file;
    file.load(score, options);

    // The events can only be merged once, since doing so converts the file's
    // tracks to absolute ticks.
    const MidiEventList events = mergeMidiEvents(file);
    const int ticks_per_beat = file.getTicksPerBeat();

    SystemLocation start_location(myStartLocation->getSystemIndex(),
                                  myStartLocation->getPositionIndex());

    // Restart the event loop whenever a seek is requested.
    bool allow_count_in = true;
    while (true)
    {
        const PlaybackResult result =
            playEvents(events, ticks_per_beat, start_location,
                       initial_settings, allow_count_in, &score);

        if (result != PlaybackResult::Seek)
        {
            if (result == PlaybackResult::Finished)
                emit playbackFinished();
            break;
        }

        {
            std::lock_guard<std::mutex> lock(mySeekMutex);
            start_location = mySeekLocation;
            mySeekRequested = false;
        }

        // Silence anything that was sounding at the old location, and don't
        // repeat the count-in when jumping around mid-playback.
        if (myDevice)
            myDevice->stopAllNotes();
        allow_count_in = false;
    }
}

void
MidiPlayer::seekToLocation(const SystemLocation &location)
{
    if (!myIsPlaying)
        return;

    // Set both under the lock so that a request can't be lost if it races with
    // the playback thread consuming the previous one.
    std::lock_guard<std::mutex> lock(mySeekMutex);
    mySeekLocation = location;
    mySeekRequested = true;
}

MidiFile
MidiPlayer::generateSingleNote(const ConstScoreLocation &location,
                               const SettingsManager &settings)
{
    const Score &score = location.getScore();

    MidiFile::LoadOptions options;
    options.myEnableMetronome = false;
    options.myRecordPositionChanges = false;
    loadMidiSettings(settings, options);

    MidiFile file;
    file.loadSingleNote(score, location, options);
    return file;
}

void
MidiPlayer::playSingleNote(MidiFile &file, const ConstScoreLocation &location,
                           const MidiPlaybackSettings &initial_settings)
{
    SystemLocation start_location(location.getSystemIndex(),
                                  location.getPositionIndex());

    const MidiEventList events = mergeMidiEvents(file);

    myIsPlaying = true;
    Util::ScopeExit on_exit([&]() { myIsPlaying = false; });

    playEvents(events, file.getTicksPerBeat(), start_location,
               initial_settings, /* allow_count_in */ false, nullptr);
    if (myDevice)
        myDevice->stopAllNotes();
}

void
MidiPlayer::performCountIn(const Score &score, const SystemLocation &location,
                           Midi::Tempo beat_duration)
{
    // Load preferences.
    uint8_t velocity;
    uint8_t preset;
    {
        auto settings = mySettingsManager.getReadHandle();

        if (!settings->get(Settings::CountInEnabled))
            return;

        velocity = settings->get(Settings::CountInVolume);
        preset = settings->get(Settings::CountInPreset) +
                 Midi::MIDI_PERCUSSION_PRESET_OFFSET;
    }

    // Figure out the time signature where playback is starting.
    const System &system = score.getSystems()[location.getSystem()];
    const Barline *barline = system.getPreviousBarline(location.getPosition());
    if (!barline)
        barline = &system.getBarlines().front();

    const TimeSignature &time_sig = barline->getTimeSignature();

    const auto tick_duration = DurationType(static_cast<int64_t>(
        boost::rational_cast<int64_t>(
            boost::rational<int64_t>(4, time_sig.getBeatValue()) *
            boost::rational<int64_t>(time_sig.getBeatsPerMeasure(),
                                     time_sig.getNumPulses()) *
            beat_duration.count()) *
        100.0 / myPlaybackSpeed));

    // Play the count-in.
    if (myDevice)
    {
        myDevice->setChannelMaxVolume(METRONOME_CHANNEL,
                                      Midi::MAX_MIDI_CHANNEL_VOLUME);
    }

    for (int i = 0; i < time_sig.getNumPulses(); ++i)
    {
        if (!myIsPlaying)
            return;

        if (myDevice)
            myDevice->playNote(METRONOME_CHANNEL, preset, velocity);
        std::this_thread::sleep_for(tick_duration);
        if (myDevice)
            myDevice->stopNote(METRONOME_CHANNEL, preset);
    }
}

void MidiPlayer::stopPlayback(const std::shared_ptr<PlaybackRequest> &request)
{
    // Discard any pending seek so it can't restart the loop.
    mySeekRequested = false;

    // Make cancellation visible to the worker directly, in case it's
    // currently occupied in score setup or the count-in, before playEvents()
    // ever gets to check myIsPlaying.
    if (request)
        request->requestCancellation();

    if (myIsPlaying)
    {
        myIsPlaying = false;
        // Wait for playback to actually finish - this also guarantees any
        // already-queued updateDeviceSettings() calls, and this request's
        // own device cleanup (playScore()'s exit path), have completed
        // before this call returns, since Qt processes queued calls on
        // this thread strictly in order.
        QMetaObject::invokeMethod(
            this, []() { /* Do nothing */ }, Qt::BlockingQueuedConnection);
    }
}

void
MidiPlayer::setPlaybackSettings(const MidiPlaybackSettings &settings)
{
    myPlaybackSpeed = settings.myPlaybackSpeed;

    std::fill(myChannelMaxVolumes.begin(), myChannelMaxVolumes.end(),
              Midi::MAX_MIDI_CHANNEL_VOLUME);
    std::fill(myChannelPans.begin(), myChannelPans.end(), Midi::DEFAULT_PAN);

    // Set the initial volume and pan values.
    for (size_t i = 0, n = settings.myPlayerMaxVolumes.size(); i < n; ++i)
    {
        const int channel = Midi::getPlayerChannel(i);
        myChannelMaxVolumes[channel] = settings.myPlayerMaxVolumes[i];
        myChannelPans[channel] = settings.myPlayerPans[i];
    }
}

MidiPlaybackSettings::MidiPlaybackSettings(int speed, const Score &score)
    : myPlaybackSpeed(speed)
{
    for (const Player &player : score.getPlayers())
    {
        myPlayerMaxVolumes.push_back(player.getMaxVolume());
        myPlayerPans.push_back(player.getPan());
    }
}
