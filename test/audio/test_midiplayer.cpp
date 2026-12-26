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
#include <cstdlib>
#include <future>
#include <iostream>
#include <memory>
#include <QSemaphore>
#include <QThread>
#include <score/playerchange.h>
#include <score/score.h>
#include <score/scorelocation.h>
#include <score/system.h>
#include <thread>

// The tests marked with doctest::skip() are slower integration tests, and some
// of them need a MIDI output device. Run them with:
//   pte_tests --no-skip --test-case="Audio/MidiPlayer/*"

namespace
{
/// Adds a sequence of playable notes to an empty score.
void
addNotes(Score &score, int count)
{
    score.insertPlayer(Player());
    score.insertInstrument(Instrument());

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

/// Initializes the player without an output device, regardless of the
/// machine's hardware, by requesting an API that doesn't exist.
void
initWithoutDevice(SettingsManager &settings_manager, MidiPlayer &player)
{
    settings_manager.getWriteHandle()->set(Settings::MidiApiName,
                                           std::string("no-such-api"));
    player.init();
}

/// Runs a MidiPlayer on its own thread with the default output device, as the
/// application does.
class PlayerThread
{
public:
    PlayerThread() : myPlayer(new MidiPlayer(mySettingsManager))
    {
        myPlayer->moveToThread(&myThread);
        QObject::connect(&myThread, &QThread::finished, myPlayer,
                         &QObject::deleteLater);
        QObject::connect(myPlayer, &MidiPlayer::error,
                         [this](const QString &) { ++myErrorCount; });
        QObject::connect(myPlayer, &MidiPlayer::playbackFinished,
                         [this]() { ++myFinishedCount; });

        myThread.start();
        QMetaObject::invokeMethod(myPlayer, &MidiPlayer::init,
                                  Qt::QueuedConnection);
    }

    ~PlayerThread()
    {
        myThread.quit();
        // It isn't safe to continue if the thread is stuck, since it could
        // still be using objects that are about to be destroyed.
        if (!myThread.wait(TIMEOUT))
        {
            std::cerr << "The MIDI thread did not stop" << std::endl;
            std::abort();
        }
    }

    std::shared_ptr<PlaybackRequest> play(const Score &score, int speed)
    {
        auto request =
            std::make_shared<PlaybackRequest>(ConstScoreLocation(score));
        QMetaObject::invokeMethod(
            myPlayer,
            [player = myPlayer, request,
             settings = MidiPlaybackSettings(speed, score)]()
            {
                if (request->claim())
                    player->playScore(settings, request);
            },
            Qt::QueuedConnection);
        return request;
    }

    /// Toggles the metronome until the request has completed. Returns false
    /// and cancels the request if this takes too long.
    [[nodiscard]] bool toggleMetronomeDuring(PlaybackRequest &request)
    {
        const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
        bool enabled = false;
        while (!request.isCompletionAcknowledged())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                // Don't use stopPlayback(), which waits for completion.
                request.requestCancellation();
                return false;
            }

            enabled = !enabled;
            mySettingsManager.getWriteHandle()->set(Settings::MetronomeEnabled,
                                                    enabled);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        return true;
    }

    /// Stops playback from the calling thread, as the UI does.
    void stop(const std::shared_ptr<PlaybackRequest> &request)
    {
        myPlayer->stopPlayback(request);
    }

    /// Waits for the player to handle everything queued so far, including any
    /// settings changes made while it was busy playing. Returns false if this
    /// takes too long.
    [[nodiscard]] bool processQueuedEvents()
    {
        auto done = std::make_shared<QSemaphore>();
        QMetaObject::invokeMethod(myPlayer, [done]() { done->release(); },
                                  Qt::QueuedConnection);

        const auto timeout_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(TIMEOUT);
        return done->tryAcquire(1, static_cast<int>(timeout_ms.count()));
    }

    int getErrorCount() const { return myErrorCount; }
    int getFinishedCount() const { return myFinishedCount; }

private:
    static constexpr std::chrono::seconds TIMEOUT{10};

    SettingsManager mySettingsManager;
    QThread myThread;
    MidiPlayer *myPlayer;
    std::atomic<int> myErrorCount{0};
    std::atomic<int> myFinishedCount{0};
};
}

TEST_CASE("Audio/MidiPlayer/PlayScoreWithoutDevice")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    initWithoutDevice(settings_manager, player);

    int num_errors = 0;
    int num_finished = 0;
    QObject::connect(&player, &MidiPlayer::error,
                     [&](const QString &) { ++num_errors; });
    QObject::connect(&player, &MidiPlayer::playbackFinished,
                     [&]() { ++num_finished; });

    Score score;
    addNotes(score, 1);
    auto request = std::make_shared<PlaybackRequest>(ConstScoreLocation(score));
    REQUIRE(request->claim());
    player.playScore(MidiPlaybackSettings(100, score), request);

    // The device is retried once and the failure is reported. Playback must
    // also finish, so that the UI doesn't stay in playback mode, and
    // acknowledge completion, so that Stop can't wait forever.
    CHECK(num_errors == 1);
    CHECK(num_finished == 1);
    CHECK(request->isCompletionAcknowledged());
}

TEST_CASE("Audio/MidiPlayer/PlaySingleNoteWithoutDevice")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    initWithoutDevice(settings_manager, player);

    int num_errors = 0;
    QObject::connect(&player, &MidiPlayer::error,
                     [&](const QString &) { ++num_errors; });

    Score score;
    addNotes(score, 1);
    const ConstScoreLocation location(score);
    MidiFile midi_data =
        MidiPlayer::generateSingleNote(location, settings_manager);
    player.playSingleNote(midi_data, location,
                          MidiPlaybackSettings(100, score));

    // Notes are played while editing, so this shouldn't report an error for
    // every note.
    CHECK(num_errors == 0);
}

TEST_CASE("Audio/MidiPlayer/PlayScoreSkipsAlreadyCanceledRequest")
{
    SettingsManager settings_manager;
    MidiPlayer player(settings_manager);
    initWithoutDevice(settings_manager, player);

    int num_signals = 0;
    QObject::connect(&player, &MidiPlayer::error,
                     [&](const QString &) { ++num_signals; });
    QObject::connect(&player, &MidiPlayer::playbackFinished,
                     [&]() { ++num_signals; });

    Score score;
    addNotes(score, 1);

    // Stop can arrive after the request was claimed, but before playScore()
    // has started.
    auto request = std::make_shared<PlaybackRequest>(ConstScoreLocation(score));
    REQUIRE(request->claim());
    request->requestCancellation();
    player.playScore(MidiPlaybackSettings(100, score), request);

    // The device must not be touched, and completion is still acknowledged.
    CHECK(num_signals == 0);
    CHECK(request->isCompletionAcknowledged());
}

TEST_CASE("Audio/MidiPlayer/StopWaitsForClaimedRequestBeforeScoreSetup" *
          doctest::skip())
{
    SettingsManager settings_manager;
    {
        auto settings = settings_manager.getWriteHandle();
        settings->set(Settings::MidiApiName, std::string("no-such-api"));
    }

    Score score;
    addNotes(score, 1);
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
                player->playScore(playback_settings, request);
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
    std::thread stop_thread([&] {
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

// The time limits below catch the output device being recreated for each
// metronome change, which takes far longer than the playback itself.
TEST_CASE("Audio/MidiPlayer/ToggleMetronomeDuringPlayback" * doctest::skip() *
          doctest::timeout(10))
{
    // The score must outlive the thread playing it.
    Score score;
    addNotes(score, 12);

    PlayerThread player;
    REQUIRE(player.processQueuedEvents());
    REQUIRE_MESSAGE(player.getErrorCount() == 0,
                    "This test requires a MIDI output device");

    REQUIRE(player.toggleMetronomeDuring(*player.play(score, 500)));
    REQUIRE(player.processQueuedEvents());

    CHECK(player.getErrorCount() == 0);
    CHECK(player.getFinishedCount() == 1);
}

TEST_CASE("Audio/MidiPlayer/ToggleMetronomeAcrossRepeatedPlayback" *
          doctest::skip() * doctest::timeout(10))
{
    // The score must outlive the thread playing it.
    Score score;
    addNotes(score, 6);

    PlayerThread player;
    REQUIRE(player.processQueuedEvents());
    REQUIRE_MESSAGE(player.getErrorCount() == 0,
                    "This test requires a MIDI output device");

    // The UI also stops the player when it reaches the end of the score. Do
    // this, and then start the next run, while settings changes made during
    // playback are still queued.
    const int num_runs = 10;
    for (int i = 0; i < num_runs; ++i)
    {
        auto request = player.play(score, 2000);
        REQUIRE(player.toggleMetronomeDuring(*request));
        player.stop(request);
        CHECK(player.getFinishedCount() == i + 1);
    }

    REQUIRE(player.processQueuedEvents());
    CHECK(player.getErrorCount() == 0);
    CHECK(player.getFinishedCount() == num_runs);
}
