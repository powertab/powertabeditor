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

#include <audio/midiplayer.h>
#include <score/score.h>

// PlaybackRequest resolves the race between Stop, on the UI thread, and the
// MIDI thread starting to play a queued request.

TEST_CASE("Audio/PlaybackRequest/StopBeforeClaimRestoresCapturedStart")
{
    Score score;
    score.insertSystem(System());

    const ConstScoreLocation start_location(score, 0);
    PlaybackRequest request(start_location);

    // Simulate Stop arriving before the worker's queued callback runs.
    REQUIRE(request.cancelIfPending());

    // The caret can still be restored to where playback would have started.
    REQUIRE(request.getStartLocation().getSystemIndex() ==
            start_location.getSystemIndex());
}

TEST_CASE("Audio/PlaybackRequest/ClaimOnCanceledRequestSkipsPlayback")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.cancelIfPending());

    // The MIDI thread must not play a request that was already canceled.
    REQUIRE_FALSE(request.claim());
}

TEST_CASE("Audio/PlaybackRequest/CanceledRequestDoesNotAffectNextRequest")
{
    Score score;
    score.insertSystem(System());
    score.insertSystem(System());

    PlaybackRequest first(ConstScoreLocation(score, 0));
    REQUIRE(first.cancelIfPending());

    PlaybackRequest second(ConstScoreLocation(score, 1));
    REQUIRE(second.claim());
    REQUIRE(second.getStartLocation().getSystemIndex() == 1);
}

TEST_CASE("Audio/PlaybackRequest/CancelAfterClaimReportsAlreadyClaimed")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.claim());

    // Stop has to wait for the MIDI thread instead.
    REQUIRE_FALSE(request.cancelIfPending());
}

TEST_CASE("Audio/PlaybackRequest/IndependentRequestsDoNotShareState")
{
    Score score;
    score.insertSystem(System());
    score.insertSystem(System());

    PlaybackRequest first(ConstScoreLocation(score, 0));
    PlaybackRequest second(ConstScoreLocation(score, 1));

    REQUIRE(first.cancelIfPending());
    REQUIRE(second.claim());

    REQUIRE(first.getStartLocation().getSystemIndex() == 0);
    REQUIRE(second.getStartLocation().getSystemIndex() == 1);
}

TEST_CASE("Audio/PlaybackRequest/RequestCancellationIsObservable")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.claim());
    REQUIRE_FALSE(request.isCancellationRequested());

    request.requestCancellation();
    REQUIRE(request.isCancellationRequested());
}

TEST_CASE("Audio/PlaybackRequest/AcknowledgeCompletionIsObservable")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.claim());
    REQUIRE_FALSE(request.isCompletionAcknowledged());

    request.acknowledgeCompletion();
    REQUIRE(request.isCompletionAcknowledged());
}
