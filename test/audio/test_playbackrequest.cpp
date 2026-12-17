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
#include <memory>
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

// TASK-004: a claimed request's cancellation and completion signal, and the
// request-identity check that filters a stale notification after a newer
// request has superseded it. Real cross-thread/event-loop timing (claimed
// cancellation while playEvents() is mid-loop, cleanup running on the MIDI
// thread, document-release blocking on it) has no automated-test precedent
// in this codebase and is covered by the plan's manual/instrumented checks
// instead (technical-spec.md Phase 1 manual checklist).

TEST_CASE("Audio/PlaybackRequest/RequestCancellationIsObservable")
{
    Score score;
    score.insertSystem(System());
    PlaybackRequest request(ConstScoreLocation(score, 0));

    REQUIRE(request.claim());
    REQUIRE_FALSE(request.isCancellationRequested());

    // Stop, once the worker has already claimed the request, signals
    // cancellation directly rather than through a queued call.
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

    // Every claimed exit path (canceled, finished naturally, or a failed
    // device initialization) publishes this once it's done using the
    // score/device, so the UI thread can wait on the right thing.
    request.acknowledgeCompletion();
    REQUIRE(request.isCompletionAcknowledged());
}

TEST_CASE("Audio/PlaybackRequest/StaleRequestIdentityCheckFiltersSupersededRequest")
{
    // Mirrors the guard PowerTabEditor's per-request signal connections
    // use: a delayed notification captures the request it belongs to, and
    // is only acted on if that request is still the current one.
    Score score;
    score.insertSystem(System());
    score.insertSystem(System());

    auto first = std::make_shared<PlaybackRequest>(ConstScoreLocation(score, 0));
    std::shared_ptr<PlaybackRequest> current_request = first;
    REQUIRE(first->claim());

    // A newer request supersedes it (e.g. Stop then Rewind, synchronously,
    // before the UI thread returns to its event loop and delivers a
    // trailing notification from the first request).
    auto second = std::make_shared<PlaybackRequest>(ConstScoreLocation(score, 1));
    current_request = second;

    auto is_stale = [&](const std::shared_ptr<PlaybackRequest> &notification_request)
    {
        return notification_request != current_request;
    };

    REQUIRE(is_stale(first));
    REQUIRE_FALSE(is_stale(second));
}
