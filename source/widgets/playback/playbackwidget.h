/*
  * Copyright (C) 2012 Cameron White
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

#ifndef WIDGETS_PLAYBACKWIDGET_H
#define WIDGETS_PLAYBACKWIDGET_H

#include <QWidget>

#include <array>

namespace Ui {
class PlaybackWidget;
}

class Document;
class QButtonGroup;

class PlaybackWidget : public QWidget
{
    Q_OBJECT

public:
    static constexpr int MIN_SPEED = 25;
    static constexpr int MAX_SPEED = 125;
    static constexpr std::array<int, 5> SPEED_LEVELS = { MIN_SPEED, 50, 75, 100, MAX_SPEED };

    explicit PlaybackWidget(const QAction &play_pause_command,
                            const QAction &rewind_command,
                            const QAction &stop_command,
                            const QAction &metronome_command,
                            const QAction &count_in_command,
                            double initial_zoom, QWidget *parent);
    ~PlaybackWidget();

    /// Reload any settings for the given score.
    void reset(const Document &doc);

    /// Get the current playback speed.
    int getPlaybackSpeed() const;

    /// Toggles the play/pause button.
    void setPlaybackMode(bool isPlaying);

    /// Updates the text containing the caret's location.
    void updateLocationLabel(const std::string &location);

signals:
    void playbackSpeedChanged(int speed);
    void activeVoiceChanged(int voice);
    void activeFilterChanged(bool is_player, int index);
    void zoomChanged(int zoom);

private:
    void setupZoomComboBox(double initial_zoom);
    void setupSpeedComboBox(int initial_speed);
    void onSettingChanged(const std::string &setting);

    Ui::PlaybackWidget *ui;
    QButtonGroup *myVoices;
    int myPlayerFilterStart = 0;
    int myPlaybackSpeed = 100;
};

#endif
