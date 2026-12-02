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

// These tests exercise PlaybackRequest directly - the small, testable type
// that Stop and the MIDI worker's queued callback both use to resolve the
// pending-vs-claimed race, without needing a QMainWindow, a MIDI port, or
// timing-dependent sleeps. See TASK-003/TASK-004 and the plan's Contracts
// ("Claim and cancel must resolve atomically").

TEST_CASE("Audio/PlaybackRequest/StopBeforeClaimRestoresCapturedStart")
{
    Score score;
    score.insertSystem(System());

    const ConstScoreLocation start_location(score, 0);
    PlaybackRequest request(start_location);

    // Simulate Stop arriving before the worker's queued callback runs.
    REQUIRE(request.cancelIfPending());

    // The caret-restore target is the location captured at registration,
    // independent of claim/cancel outcome.
    REQUIRE(request.getStartLocation().getSystemIndex() ==
            start_location.getSystemIndex());
}

TEST_CASE("Audio/PlaybackRequest/ClaimOnCanceledRequestSkipsPlayback")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.cancelIfPending());

    // The queued worker callback's claim attempt, dispatched after Stop
    // already canceled the request, must fail - so the controlled
    // score/device work callback it guards is never invoked.
    bool score_device_work_ran = false;
    if (request.claim())
        score_device_work_ran = true;

    REQUIRE_FALSE(score_device_work_ran);
}

TEST_CASE("Audio/PlaybackRequest/CanceledRequestDoesNotAffectNextRequest")
{
    Score score;
    score.insertSystem(System());
    score.insertSystem(System());

    PlaybackRequest first(ConstScoreLocation(score, 0));
    REQUIRE(first.cancelIfPending());

    // A newer request, registered after the old one was canceled, is
    // unaffected and can still be claimed normally.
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

    // Stop's cancel attempt must report "already claimed" (false), not
    // silently succeed, once the worker has claimed the request.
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
