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

namespace
{
using LastAttempted = std::optional<std::pair<std::string, std::string>>;
}

TEST_CASE("Audio/MidiDeviceSettings/FirstAttemptAlwaysReattempts")
{
    REQUIRE(MidiPlayer::midiDeviceSettingsChanged(LastAttempted(), "", ""));
    REQUIRE(MidiPlayer::midiDeviceSettingsChanged(LastAttempted(), "CoreMIDI",
                                                  "Port 1"));
}

TEST_CASE("Audio/MidiDeviceSettings/UnchangedPairAfterSuccessSkipsAttempt")
{
    LastAttempted last = std::make_pair(std::string("CoreMIDI"),
                                        std::string("Port 1"));
    REQUIRE_FALSE(
        MidiPlayer::midiDeviceSettingsChanged(last, "CoreMIDI", "Port 1"));
}

TEST_CASE("Audio/MidiDeviceSettings/UnchangedPairAfterFailureSkipsAttempt")
{
    // The comparison doesn't know whether the attempt succeeded - the
    // "last attempted" pair is recorded either way, so an unchanged pair
    // is not retried even if it previously failed.
    LastAttempted last = std::make_pair(std::string("bad-api"),
                                        std::string("bad-port"));
    REQUIRE_FALSE(
        MidiPlayer::midiDeviceSettingsChanged(last, "bad-api", "bad-port"));
}

TEST_CASE("Audio/MidiDeviceSettings/ApiOnlyChangeNeedsAttempt")
{
    LastAttempted last = std::make_pair(std::string("CoreMIDI"),
                                        std::string("Port 1"));
    REQUIRE(MidiPlayer::midiDeviceSettingsChanged(last, "ALSA", "Port 1"));
}

TEST_CASE("Audio/MidiDeviceSettings/PortOnlyChangeNeedsAttempt")
{
    LastAttempted last = std::make_pair(std::string("CoreMIDI"),
                                        std::string("Port 1"));
    REQUIRE(
        MidiPlayer::midiDeviceSettingsChanged(last, "CoreMIDI", "Port 2"));
}

TEST_CASE("Audio/MidiDeviceSettings/BothChangedNeedsAttempt")
{
    LastAttempted last = std::make_pair(std::string("CoreMIDI"),
                                        std::string("Port 1"));
    REQUIRE(MidiPlayer::midiDeviceSettingsChanged(last, "ALSA", "Port 2"));
}

TEST_CASE("Audio/MidiDeviceSettings/ChangedPairAfterFailureNeedsAttempt")
{
    LastAttempted last = std::make_pair(std::string("bad-api"),
                                        std::string("bad-port"));
    REQUIRE(
        MidiPlayer::midiDeviceSettingsChanged(last, "CoreMIDI", "Port 1"));
}
