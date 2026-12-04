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
#include <atomic>
#include <audio/midiplayer.h>
#include <audio/settings.h>
#include <chrono>
#include <future>
#include <memory>
#include <QSemaphore>
#include <QThread>
#include <score/playerchange.h>
#include <score/score.h>
#include <score/scorelocation.h>
#include <score/system.h>
#include <thread>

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

/// Adds `count` playable notes in sequence to an otherwise-empty score, so
/// a playback run covers several real sleep_for() intervals instead of
/// finishing instantly - needed for the stress tests below, which race a
/// background thread against a playback run in progress.
void
addNotes(Score &score, int count)
{
    Player player;
    score.insertPlayer(player);

    Instrument instrument;
    score.insertInstrument(instrument);

    System system;
    Staff staff;
    Voice &voice = staff.getVoices().front();

    for (int i = 0; i < count; ++i)
    {
        Position pos(i);
        pos.insertNote(Note(0, 0));
        voice.insertPosition(pos);
    }

    system.insertStaff(staff);

    PlayerChange change;
    change.insertActivePlayer(0, ActivePlayer(0, 0));
    system.insertPlayerChange(change);

    score.insertSystem(system);
}

/// Repeatedly flips Settings::MetronomeEnabled on a background thread,
/// via the same settings-changed notification real UI toggling uses,
/// until destroyed - for racing a toggle against an in-progress playback
/// run without needing a QMainWindow or real MIDI hardware.
class MetronomeToggler
{
public:
    explicit MetronomeToggler(SettingsManager &settings_manager)
        : myThread(
              [&settings_manager, this]()
              {
                  bool enabled = false;
                  while (!myStop)
                  {
                      enabled = !enabled;
                      {
                          auto settings = settings_manager.getWriteHandle();
                          settings->set(Settings::MetronomeEnabled, enabled);
                      }
                      std::this_thread::sleep_for(
                          std::chrono::microseconds(500));
                  }
              })
    {
    }

    ~MetronomeToggler()
    {
        myStop = true;
        myThread.join();
    }

private:
    std::atomic<bool> myStop{false};
    std::thread myThread;
};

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

TEST_CASE("Audio/MidiPlayer/StopWaitsForClaimedRequestBeforeScoreSetup")
{
    SettingsManager settings_manager;
    {
        auto settings = settings_manager.getWriteHandle();
        settings->set(Settings::MidiApiName, std::string("no-such-api"));
    }

    Score score;
    addOneNote(score);
    const ConstScoreLocation location(score);
    const MidiPlaybackSettings playback_settings(2000, score);
    auto request = std::make_shared<PlaybackRequest>(location);

    QThread midi_thread;
    auto *player = new MidiPlayer(settings_manager);
    player->moveToThread(&midi_thread);
    QObject::connect(&midi_thread, &QThread::finished, player,
                     &QObject::deleteLater);
    std::atomic<bool> naturally_finished = false;
    QObject::connect(player, &MidiPlayer::playbackFinished,
                     [&] { naturally_finished = true; });

    QSemaphore start_setup;
    std::promise<bool> claimed;
    auto claim_result = claimed.get_future();
    midi_thread.start();
    QMetaObject::invokeMethod(player, &MidiPlayer::init,
                              Qt::BlockingQueuedConnection);
    QMetaObject::invokeMethod(
        player,
        [&] {
            const bool did_claim = request->claim();
            claimed.set_value(did_claim);
            start_setup.acquire();
            if (did_claim)
                player->playScore(location, playback_settings, request);
        },
        Qt::QueuedConnection);

    using namespace std::chrono_literals;
    if (claim_result.wait_for(5s) != std::future_status::ready ||
        !claim_result.get())
    {
        start_setup.release();
        midi_thread.quit();
        midi_thread.wait();
        FAIL("MIDI worker did not claim the request");
        return;
    }

    std::promise<bool> acknowledged_on_return;
    auto stop_result = acknowledged_on_return.get_future();
    std::jthread stop_thread([&] {
        player->stopPlayback(request);
        acknowledged_on_return.set_value(request->isCompletionAcknowledged());
    });

    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!request->isCancellationRequested() &&
           std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);

    const bool canceled_while_held = request->isCancellationRequested();
    const bool returned_while_held =
        stop_result.wait_for(250ms) == std::future_status::ready;
    start_setup.release();
    stop_thread.join();
    QMetaObject::invokeMethod(player, [] {}, Qt::BlockingQueuedConnection);
    midi_thread.quit();
    midi_thread.wait();

    CHECK(canceled_while_held);
    CHECK_FALSE(returned_while_held);
    CHECK(stop_result.get());
    CHECK_FALSE(naturally_finished.load());
}

TEST_CASE("Audio/MidiPlayer/RapidMetronomeToggleDuringPlaybackDoesNotCrash")
{
    // AC-1.2: rapid metronome toggling during playback must not crash or
    // corrupt playback state. No real output device or UI is needed - this
    // races a real background thread's settings-changed notifications
    // (the same path the mixer UI uses) against playEvents()'s
    // myMetronomeEnabled read, with playback sped way up so the ten runs
    // stay fast while still covering many real sleep_for() intervals.
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    Score score;
    addNotes(score, 12);
    const ConstScoreLocation location(score);
    MidiPlaybackSettings playback_settings(2000, score);

    for (int run = 0; run < 10; ++run)
    {
        MetronomeToggler toggler(settings_manager);

        // Must not crash regardless of how the toggles land.
        player.playScore(location, playback_settings, nullptr);
    }
}

TEST_CASE("Audio/MidiPlayer/RepeatedEndOfScorePlaybackFinishesExactlyOnce")
{
    // AC-1.3: repeating the maintainer's end-of-score sequence, with the
    // metronome being toggled rapidly around natural completion each time,
    // must not crash and must report completion exactly once per run.
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    forceNullDevice(settings_manager, player);

    Score score;
    addNotes(score, 6);
    const ConstScoreLocation location(score);
    MidiPlaybackSettings playback_settings(2000, score);

    for (int run = 0; run < 10; ++run)
    {
        int finished_count = 0;
        auto connection = QObject::connect(
            &player, &MidiPlayer::playbackFinished,
            [&]() { ++finished_count; });

        {
            MetronomeToggler toggler(settings_manager);
            player.playScore(location, playback_settings, nullptr);
        }

        REQUIRE(finished_count == 1);
        QObject::disconnect(connection);
    }
}
