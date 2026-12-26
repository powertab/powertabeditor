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

#include "playbackwidget.h"
#include "ui_playbackwidget.h"

#include <app/viewoptions.h>
#include <app/documentmanager.h>
#include <score/score.h>
#include <score/staff.h>
#include <widgets/common.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>

#include <QAction>
#include <QButtonGroup>
#include <QLineEdit>

static QString getShortcutHint(const QAction &action)
{
    if (!action.shortcut().isEmpty())
    {
        QString shortcut = action.shortcut().toString(QKeySequence::NativeText);
        return QStringLiteral(" (%1)").arg(shortcut);
    }
    else
        return QString();
}

static QString extractPercent(const QString &text, const QLocale &locale)
{
    QString number_only(text);
    number_only.remove(locale.percent());
    return number_only;
}

static QString
percentToString(double zoom)
{
    QLocale locale;
    return QStringLiteral("%1%2").arg(zoom).arg(locale.percent());
}

static std::optional<int> parseWholePercent(const QString &text, const QLocale &locale)
{
    bool ok = false;
    const int value = locale.toInt(extractPercent(text, locale), &ok);
    return ok ? std::optional<int>(value) : std::nullopt;
}

class PercentageValidator : public QValidator
{
public:
    PercentageValidator(int min, int max, QObject *parent)
        : QValidator(parent),
          myMin(min),
          myMax(max),
          myNumberValidator(1, 500, 2),
          myIntValidator(min, max)
    {
    }

    /// Whole percentages only; fixup() clamps out-of-range text or restores the fallback.
    PercentageValidator(int min, int max, std::function<int()> fallback, QObject *parent)
        : PercentageValidator(min, max, parent)
    {
        myFallback = std::move(fallback);
        myIntValidator.setLocale(locale());
    }

    State validate(QString &input, int &pos) const override
    {
        if (myFallback)
            return validateWholePercent(input, pos);

        QString number = extractPercent(input, locale());
        auto state = myNumberValidator.validate(number, pos);

        // Record a property on the widget indicating whether it has a valid
        // value.
        QLocale locale;
        double percent = locale.toDouble(number);
        parent()->setProperty("acceptableInput", (percent >= myMin && percent <= myMax));
        return state;
    }

    void fixup(QString &input) const override
    {
        if (!myFallback)
            return;

        const std::optional<int> value = parseWholePercent(input, locale());
        input = percentToString(value ? std::clamp(*value, myMin, myMax) : myFallback());
    }

private:
    State validateWholePercent(QString &input, int &pos) const
    {
        QString number = extractPercent(input, locale());
        const State state = myIntValidator.validate(number, pos);

        const std::optional<int> value = parseWholePercent(input, locale());
        parent()->setProperty("acceptableInput", value && *value >= myMin && *value <= myMax);
        return state;
    }

    const int myMin;
    const int myMax;
    std::function<int()> myFallback;
    QDoubleValidator myNumberValidator;
    QIntValidator myIntValidator;
};

PlaybackWidget::PlaybackWidget(const QAction &play_pause_command,
                               const QAction &rewind_command,
                               const QAction &stop_command,
                               const QAction &metronome_command,
                               const QAction &count_in_command,
                               double initial_zoom,
                               QWidget *parent)
    : QWidget(parent),
      ui(new Ui::PlaybackWidget),
      myVoices(new QButtonGroup(this))
{
    ui->setupUi(this);

    myVoices->addButton(ui->voice1Button, 0);
    myVoices->addButton(ui->voice2Button, 1);
    Q_ASSERT(myVoices->buttons().length() == Staff::NUM_VOICES);
    ui->voice1Button->setChecked(true);

    ui->rewindToStartButton->setIcon(
        style()->standardIcon(QStyle::SP_MediaSkipBackward));
    connect(&rewind_command, &QAction::changed, [&]() {
        ui->rewindToStartButton->setToolTip(
            tr("Click to move playback to the beginning of the score%1.")
                .arg(getShortcutHint(rewind_command)));
    });

    ui->playPauseButton->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    connect(&play_pause_command, &QAction::changed, [&]() {
        ui->playPauseButton->setToolTip(
            tr("Click to start or pause playback%1.")
                .arg(getShortcutHint(play_pause_command)));
    });

    ui->stopButton->setIcon(style()->standardIcon(QStyle::SP_MediaStop));
    connect(&stop_command, &QAction::changed, [&]() {
        ui->stopButton->setToolTip(
            tr("Click to stop playback and return to the initial "
               "location%1.")
                .arg(getShortcutHint(stop_command)));
    });

    ui->metronomeToggleButton->setIcon(
        style()->standardIcon(QStyle::SP_MediaVolume));
    connect(&metronome_command, &QAction::changed, [&]() {
        ui->metronomeToggleButton->setToolTip(
            tr("Click to toggle whether the metronome is turned on%1.")
                .arg(getShortcutHint(metronome_command)));
    });

    ui->countInToggleButton->setIcon(
        style()->standardIcon(QStyle::SP_ArrowDown));
    connect(&count_in_command, &QAction::changed, [&]() {
        ui->countInToggleButton->setToolTip(
            tr("Click to toggle whether a count-in before playback is enabled%1.")
                .arg(getShortcutHint(count_in_command)));
    });

    connect(myVoices, &QButtonGroup::idClicked, this, &PlaybackWidget::activeVoiceChanged);
    connect(ui->filterComboBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [&](int index)
            {
                bool is_player = false;
                if (index >= myPlayerFilterStart)
                {
                    is_player = true;
                    index -= myPlayerFilterStart;
                }
                emit activeFilterChanged(is_player, index);
            });

    connectButtonToAction(ui->playPauseButton, &play_pause_command);
    connectButtonToAction(ui->metronomeToggleButton, &metronome_command);
    connectButtonToAction(ui->countInToggleButton, &count_in_command);
    connectButtonToAction(ui->rewindToStartButton, &rewind_command);
    connectButtonToAction(ui->stopButton, &stop_command);

    setupZoomComboBox(initial_zoom);
    setupSpeedComboBox(100);
}

PlaybackWidget::~PlaybackWidget()
{
    delete ui;
}

void PlaybackWidget::reset(const Document &doc)
{
    ui->filterComboBox->blockSignals(true);

    // Rebuild the filter list.
    ui->filterComboBox->clear();
    for (const ViewFilter &filter : doc.getScore().getViewFilters())
    {
        ui->filterComboBox->addItem(
            QString::fromStdString(filter.getDescription()));
    }

    ui->filterComboBox->insertSeparator(ui->filterComboBox->count());
    myPlayerFilterStart = ui->filterComboBox->count();
    for (const Player &player : doc.getScore().getPlayers())
    {
        ui->filterComboBox->addItem(
            QString::fromStdString(player.getDescription()));
    }

    // Update the selected filter.
    if (doc.getViewOptions().getSelectedFilterIndex())
        ui->filterComboBox->setCurrentIndex(*doc.getViewOptions().getSelectedFilterIndex());
    else if (doc.getViewOptions().getPlayerFilterIndex())
    {
        ui->filterComboBox->setCurrentIndex(myPlayerFilterStart +
                                            *doc.getViewOptions().getPlayerFilterIndex());
    }

    // Update the selected voice.
    myVoices->button(doc.getCaret().getLocation().getVoiceIndex())
        ->setChecked(true);

    // Update zoom.
    const double zoom = doc.getViewOptions().getZoom();
    ui->zoomComboBox->setCurrentText(percentToString(zoom));

    ui->filterComboBox->blockSignals(false);
}

int PlaybackWidget::getPlaybackSpeed() const
{
    return myPlaybackSpeed;
}

void PlaybackWidget::setPlaybackMode(bool isPlaying)
{
    if (isPlaying)
    {
        ui->playPauseButton->setIcon(
            style()->standardIcon(QStyle::SP_MediaPause));
    }
    else
    {
        ui->playPauseButton->setIcon(
            style()->standardIcon(QStyle::SP_MediaPlay));
    }
}

void PlaybackWidget::updateLocationLabel(const std::string &location)
{
    ui->locationLabel->setText(QString::fromStdString(location));
}

void
PlaybackWidget::setupZoomComboBox(double initial_zoom)
{
    // Add zoom options
    for (int zoom : ViewOptions::ZOOM_LEVELS)
        ui->zoomComboBox->addItem(percentToString(zoom));

    ui->zoomComboBox->setCurrentText(percentToString(initial_zoom));

    // Display a different style for invalid zoom values.
    ui->zoomComboBox->setStyleSheet(
        QStringLiteral("QComboBox[acceptableInput=false] { color: red; }"));

    ui->zoomComboBox->setValidator(
        new PercentageValidator(ViewOptions::MIN_ZOOM, ViewOptions::MAX_ZOOM, ui->zoomComboBox));

    connect(ui->zoomComboBox, &QComboBox::currentTextChanged,
            [this](const QString &text) {
                // Trigger an update for the stylesheet.
                ui->zoomComboBox->style()->unpolish(ui->zoomComboBox);
                ui->zoomComboBox->style()->polish(ui->zoomComboBox);

                QLocale locale;
                int percentage =
                    std::clamp(locale.toInt(extractPercent(text, locale)),
                               ViewOptions::MIN_ZOOM, ViewOptions::MAX_ZOOM);
                emit zoomChanged(percentage);
            });
}

void
PlaybackWidget::setupSpeedComboBox(int initial_speed)
{
    for (int speed : SPEED_LEVELS)
        ui->speedComboBox->addItem(percentToString(speed));

    myPlaybackSpeed = initial_speed;
    ui->speedComboBox->setCurrentIndex(
        ui->speedComboBox->findText(percentToString(initial_speed)));

    ui->speedComboBox->setStyleSheet(
        QStringLiteral("QComboBox[acceptableInput=false] { color: red; }"));

    auto validator = new PercentageValidator(
        MIN_SPEED, MAX_SPEED, [this]() { return myPlaybackSpeed; }, ui->speedComboBox);
    ui->speedComboBox->setValidator(validator);
    // Without this, typing "10" would autocomplete to the "100%" preset.
    ui->speedComboBox->setCompleter(nullptr);

    // Unlike zoom, the speed reaches live playback, so it only applies on commit.
    connect(ui->speedComboBox, &QComboBox::currentTextChanged, this, [this]() {
        ui->speedComboBox->style()->unpolish(ui->speedComboBox);
        ui->speedComboBox->style()->polish(ui->speedComboBox);
    });

    auto commit = [this, validator](const QString &text) {
        const std::optional<int> speed = parseWholePercent(text, validator->locale());
        if (!speed)
            return;

        // The arrow keys and mouse wheel step from the current index, so keep it
        // in sync when a preset is typed.
        const int index = ui->speedComboBox->findText(percentToString(*speed));
        if (index >= 0)
            ui->speedComboBox->setCurrentIndex(index);

        if (*speed == myPlaybackSpeed)
            return;

        myPlaybackSpeed = *speed;
        emit playbackSpeedChanged(myPlaybackSpeed);
    };
    connect(ui->speedComboBox, &QComboBox::textActivated, this, commit);
    connect(ui->speedComboBox->lineEdit(), &QLineEdit::editingFinished, this,
            [this, commit]() { commit(ui->speedComboBox->currentText()); });
}

