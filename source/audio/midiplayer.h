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
  
#ifndef AUDIO_MIDIPLAYER_H
#define AUDIO_MIDIPLAYER_H

#include <array>
#include <atomic>
#include <boost/signals2/connection.hpp>
#include <memory>
#include <midi/midievent.h>
#include <midi/midifile.h>
#include <mutex>
#include <optional>
#include <QObject>
#include <score/generalmidi.h>
#include <score/scorelocation.h>
#include <score/systemlocation.h>
#include <string>
#include <utility>
#include <vector>

class MidiEventList;
class MidiFile;
class MidiOutputDevice;
class Score;
class SettingsManager;

/// Initial values for playback settings which can be updated live from the
/// mixer, see liveChangePlayerSettings() and liveChangePlaybackSpeed().
struct MidiPlaybackSettings
{
    MidiPlaybackSettings(int speed, const Score &score);

    /// The current playback speed (percent).
    int myPlaybackSpeed = 100;

    /// Max volume for each player.
    std::vector<uint8_t> myPlayerMaxVolumes;

    /// Pan for each player.
    std::vector<uint8_t> myPlayerPans;
};

/// Tracks one Play request from the moment the UI thread registers it
/// through to the MIDI worker claiming (or not) it. playEvents() never
/// processes the Qt event loop while it runs, so Stop can't rely on a
/// queued call to cancel a request the worker hasn't started yet - it
/// has to win or lose an atomic race with the worker's claim() instead.
class PlaybackRequest
{
public:
    explicit PlaybackRequest(const ConstScoreLocation &start_location);

    /// Called by the MIDI worker, once, before it touches the score or
    /// device for this request. Returns true if the claim succeeded
    /// (atomically Pending -> Claimed); false if Stop already canceled it,
    /// in which case the worker must not touch the score or device.
    bool claim();

    /// Called by the UI thread (Stop). Returns true if this request was
    /// still Pending and is now canceled (atomically Pending -> Canceled,
    /// so the worker's eventual claim() will fail); false if the worker
    /// already claimed it, meaning the caller must fall back to an
    /// active-cancellation path instead.
    bool cancelIfPending();

    /// Called by Stop/Pause/Rewind once this request has been claimed.
    /// Makes cancellation visible to the MIDI worker directly, without
    /// going through the Qt event loop - playEvents() doesn't process it
    /// while running.
    void requestCancellation();
    bool isCancellationRequested() const;

    /// Called by the worker on every claimed exit path (canceled, finished
    /// naturally, or a failed device initialization), once its last use of
    /// the score and device cleanup are complete.
    void acknowledgeCompletion();
    bool isCompletionAcknowledged() const;
    void waitForCompletion() const;

    /// The location captured by the UI thread when this request was
    /// registered. Used to restore the caret on Stop without reading back
    /// MidiPlayer's own start location, which may be unset or stale if
    /// read before the worker has claimed this request.
    const ConstScoreLocation &getStartLocation() const
    {
        return myStartLocation;
    }

private:
    enum class State
    {
        Pending,
        Claimed,
        Canceled
    };

    ConstScoreLocation myStartLocation;
    std::atomic<State> myState;
    std::atomic<bool> myCancellationRequested{false};
    std::atomic<bool> myCompletionAcknowledged{false};
};

class MidiPlayer : public QObject
{
    Q_OBJECT

public:
    MidiPlayer(SettingsManager &settings_manager);
    ~MidiPlayer();

    /// Location where playback began. Only valid after calling playScore().
    const ConstScoreLocation &getStartLocation() const
    {
        return *myStartLocation;
    }

    /// Stops playback from outside the MIDI thread. A supplied request must
    /// already have been claimed by the worker. Waits until that request has
    /// released the score and finished device cleanup. The caller cancels
    /// pending requests separately via PlaybackRequest::cancelIfPending().
    void stopPlayback(const std::shared_ptr<PlaybackRequest> &request = nullptr);

    /// Jumps playback to the given location without interrupting the playback
    /// session. Has no effect if playback isn't running.
    /// Thread-safe, and must be called directly rather than through the event
    /// loop since the MIDI thread is busy while playback is running.
    void seekToLocation(const SystemLocation &location);

    static MidiFile generateSingleNote(const ConstScoreLocation &location,
                                       const SettingsManager &settings);

    /// Returns whether a MIDI output device (re)initialization attempt is
    /// needed, given the API/port pair from the last attempt (unset if no
    /// attempt has been made yet) and the newly-read API/port. True if
    /// there is no prior attempt, or if either setting differs from it.
    /// Pure, and independent of whether a device currently exists - a
    /// pair that previously failed to initialize is not retried again
    /// until it changes.
    static bool midiDeviceSettingsChanged(
        const std::optional<std::pair<std::string, std::string>> &last_attempted,
        const std::string &new_api, const std::string &new_port);

public slots:
    void init();
    /// `request` has already been claimed by the caller; its completion is
    /// acknowledged, and device cleanup performed, from this call's own
    /// exit path (on the MIDI thread) regardless of how it ends. A request
    /// already canceled by the time this runs exits immediately, before
    /// touching the score or device, and still acknowledges completion.
    void playScore(const ConstScoreLocation &start_score_location,
                   const MidiPlaybackSettings &initial_settings,
                   const std::shared_ptr<PlaybackRequest> &request);
    void playSingleNote(MidiFile &midi_data,
                        const ConstScoreLocation &start_location,
                        const MidiPlaybackSettings &initial_settings);

    /// Thread-safe, Qt::DirectConnection may be used to invoke from another
    /// thread immediately while playback is running.
    void liveChangePlaybackSpeed(int speed);

    /// Thread-safe, Qt::DirectConnection may be used to invoke from another
    /// thread immediately while playback is running.
    void liveChangePlayerSettings(int player, uint8_t max_volume, uint8_t pan);

signals:
    /// These signals are used to move the caret when a position change is
    /// necessary.
    void playbackSystemChanged(int system);
    void playbackPositionChanged(int position);
    void playbackFinished();

    void error(const QString &msg);

private slots:
    void updateDeviceSettings();
    /// Thread-safe, Qt::DirectConnection may be used to invoke from another
    /// thread immediately while playback is running.
    void updateLiveSettings();

private:
    /// How a playEvents() run ended.
    enum class PlaybackResult
    {
        /// Reached the end of the event list.
        Finished,
        /// Aborted via stopPlayback().
        Stopped,
        /// Interrupted by seekToLocation(); should be restarted from the
        /// requested location.
        Seek
    };

    void setPlaybackSettings(const MidiPlaybackSettings &settings);

    bool isPlaybackStopped(const PlaybackRequest *request) const;
    void performCountIn(const Score &score, const SystemLocation &location,
                        Midi::Tempo beat_duration,
                        const PlaybackRequest *request);
    PlaybackResult playEvents(const MidiEventList &events, int ticks_per_beat,
                              const SystemLocation &start_location,
                              const MidiPlaybackSettings &initial_settings,
                              bool allow_count_in, const Score *score,
                              const PlaybackRequest *request);

    const SettingsManager &mySettingsManager;
    boost::signals2::scoped_connection mySettingsListener;

    std::unique_ptr<MidiOutputDevice> myDevice;
    /// The API/port pair from the last device (re)initialization attempt;
    /// unset until the first attempt. Only ever touched from the MIDI
    /// thread (updateDeviceSettings() runs there exclusively).
    std::optional<std::pair<std::string, std::string>> myLastAttemptedMidiDevice;
    std::atomic<bool> myMetronomeEnabled = false;

    /// Flag used to terminate playback.
    std::atomic<bool> myIsPlaying = false;
    /// The current playback speed (percent).
    std::atomic<int> myPlaybackSpeed = 100;
    /// Location where playback began.
    std::optional<ConstScoreLocation> myStartLocation;

    /// Set when a seek has been requested; polled by the playback loop.
    std::atomic<bool> mySeekRequested = false;
    /// Guards mySeekLocation, which isn't trivially copyable.
    std::mutex mySeekMutex;
    /// Location requested by the most recent seekToLocation() call.
    SystemLocation mySeekLocation;

    /// Max volume and pan for each channel.
    std::array<std::atomic<uint8_t>, Midi::NUM_MIDI_CHANNELS_PER_PORT> myChannelMaxVolumes;
    std::array<std::atomic<uint8_t>, Midi::NUM_MIDI_CHANNELS_PER_PORT> myChannelPans;
};

#endif
