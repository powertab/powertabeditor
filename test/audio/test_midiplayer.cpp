/*
  * Copyright (C) 2026 Cameron White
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

#include <doctest/doctest.h>

#include <app/settingsmanager.h>
#include <audio/midiplayer.h>
#include <audio/settings.h>
#include <memory>
#include <score/playerchange.h>
#include <score/score.h>
#include <score/scorelocation.h>
#include <score/system.h>

namespace
{
/// Adds exactly one playable note to an otherwise-empty score, so that
/// playScore()/playSingleNote() actually reach the MIDI send/volume/pan
/// call sites instead of trivially returning with an empty event list.
/// Takes an out-parameter rather than returning by value since Score's
/// copy/move constructors are explicit.
void
addOneNote(Score &score)
{
    Player player;
    score.insertPlayer(player);

    Instrument instrument;
    score.insertInstrument(instrument);

    System system;
    Staff staff;
    Voice &voice = staff.getVoices().front();

    Position pos(0);
    pos.insertNote(Note(0, 0));
    voice.insertPosition(pos);

    system.insertStaff(staff);

    PlayerChange change;
    change.insertActivePlayer(0, ActivePlayer(0, 0));
    system.insertPlayerChange(change);

    score.insertSystem(system);
}

/// Sets up a MidiPlayer whose device initialization is forced to fail
/// (an API name matching no compiled RtMidi API), so myDevice stays null.
/// The fallback to "the first available port" (midioutputdevice.cpp)
/// only applies when both settings are empty, so a non-empty bogus API
/// name fails deterministically regardless of the test machine's
/// hardware.
void
forceNullDevice(SettingsManager &settings_manager, MidiPlayer &player)
{
    {
        auto settings = settings_manager.getWriteHandle();
        settings->set(Settings::MidiApiName, std::string("no-such-api"));
        settings->set(Settings::MidiPortName, std::string(""));
    }

    player.init();
}
}

TEST_CASE("Audio/MidiPlayer/PlayScoreWithoutDeviceDoesNotCrash")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    Score score;
    addOneNote(score);
    const ConstScoreLocation location(score);
    MidiPlaybackSettings playback_settings(100, score);

    // Must not crash, and must not throw, with no output device.
    player.playScore(location, playback_settings, nullptr);
}

TEST_CASE("Audio/MidiPlayer/PlaySingleNoteWithoutDeviceDoesNotCrash")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    Score score;
    addOneNote(score);
    const ConstScoreLocation location(score);
    MidiFile midi_data =
        MidiPlayer::generateSingleNote(location, settings_manager);
    MidiPlaybackSettings playback_settings(100, score);

    player.playSingleNote(midi_data, location, playback_settings);
}

TEST_CASE("Audio/MidiPlayer/StopPlaybackWithoutDeviceDoesNotCrash")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    // Not playing; stopPlayback() should still be safe to call with no
    // device.
    player.stopPlayback();
}

TEST_CASE("Audio/MidiPlayer/PlayScoreSkipsAlreadyCanceledRequest")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    Score score;
    addOneNote(score);
    const ConstScoreLocation location(score);
    MidiPlaybackSettings playback_settings(100, score);

    // Simulate Stop arriving after the MIDI worker claimed this request but
    // before it actually reached playScore() (e.g. still behind a backlog
    // of queued calls) - requestCancellation() is the only signal visible
    // across that gap, since myIsPlaying doesn't exist for this request
    // until playScore() itself sets it.
    auto request = std::make_shared<PlaybackRequest>(location);
    REQUIRE(request->claim());
    request->requestCancellation();

    bool finished = false;
    QObject::connect(&player, &MidiPlayer::playbackFinished,
                      [&]() { finished = true; });

    player.playScore(location, playback_settings, request);

    // A request canceled before playScore() ever ran must not actually
    // play - it has to exit before touching the event loop, acknowledging
    // completion the same way every other claimed exit path does.
    REQUIRE_FALSE(finished);
    REQUIRE(request->isCompletionAcknowledged());
}
