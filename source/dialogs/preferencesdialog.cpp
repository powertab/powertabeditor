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

#include "preferencesdialog.h"
#include "ui_preferencesdialog.h"

#include <app/settings.h>
#include <app/settingsmanager.h>
#include <audio/midioutputdevice.h>
#include <audio/settings.h>
#include <dialogs/tuningdialog.h>
#include <score/generalmidi.h>
#include <util/tostring.h>

typedef std::pair<std::string, std::string> MidiApiAndPort;
Q_DECLARE_METATYPE(MidiApiAndPort)

PreferencesDialog::PreferencesDialog(QWidget *parent,
                                     SettingsManager &settings_manager,
                                     const TuningDictionary &dictionary)
    : QDialog(parent),
      ui(new Ui::PreferencesDialog),
      mySettingsManager(settings_manager),
      myDictionary(dictionary)
{
    ui->setupUi(this);

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this,
            &PreferencesDialog::reject);

    // Add available MIDI ports.
    MidiOutputDevice device;
    for (size_t i = 0; i < device.getApiCount(); ++i)
    {
        std::string api_name = device.getApiName(i);

        for (unsigned int j = 0; j < device.getPortCount(i); ++j)
        {
            std::string port_name = device.getPortName(i, j);
            ui->midiPortComboBox->addItem(
                QString::fromStdString(port_name),
                QVariant::fromValue(std::make_pair(api_name, port_name)));
        }
    }

    for (const std::string &name : Midi::getPresetNames())
        ui->defaultPresetComboBox->addItem(QString::fromStdString(name));

    for (const std::string &name : Midi::getPercussionPresetNames())
    {
        ui->metronomePresetComboBox->addItem(QString::fromStdString(name));
        ui->countInPresetComboBox->addItem(QString::fromStdString(name));
    }

    ui->vibratoStrengthSpinBox->setRange(1, 127);
    ui->wideVibratoStrengthSpinBox->setRange(1, 127);

    ui->strongAccentVolumeSpinBox->setRange(0, 127);
    ui->weakAccentVolumeSpinBox->setRange(0, 127);

    ui->countInVolumeSpinBox->setRange(0, 127);

    ui->systemSpacingSpinBox->setRange(0, 100);

    ui->backupIntervalSpinBox->setRange(5, 1000);

    loadCurrentSettings();

    {
        auto settings = mySettingsManager.getReadHandle();
        myOriginalSettings = *settings;
    }

    const auto updateSettings = [this]() { saveCurrentSettings(); };
    connect(ui->midiPortComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
    connect(ui->vibratoStrengthSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->wideVibratoStrengthSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->playNotesWhileEditingCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->metronomeEnabledCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->metronomePresetComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
    connect(ui->strongAccentVolumeSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->weakAccentVolumeSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->countInEnabledCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->countInPresetComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
    connect(ui->countInVolumeSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->scoreThemeComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
    connect(ui->openInNewWindowCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->drawSystemOutlineCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->systemSpacingSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->toolboxIconSizeComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
    connect(ui->enableAutoBackupCheckBox, &QCheckBox::toggled, this,
            updateSettings);
    connect(ui->backupIntervalSpinBox,
            QOverload<int>::of(&QSpinBox::valueChanged), this, updateSettings);
    connect(ui->defaultInstrumentNameLineEdit, &QLineEdit::textChanged, this,
            updateSettings);
    connect(ui->defaultPresetComboBox,
            QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            updateSettings);
}

PreferencesDialog::~PreferencesDialog()
{
    delete ui;
}

void PreferencesDialog::loadCurrentSettings()
{
    auto settings = mySettingsManager.getReadHandle();

    const std::string preferred_api = settings->get(Settings::MidiApiName);
    const std::string preferred_port = settings->get(Settings::MidiPortName);

    // Find the preferred midi port in the combo box.
    int index = ui->midiPortComboBox->findData(
        QVariant::fromValue(std::make_pair(preferred_api, preferred_port)));
    if (index >= 0)
        ui->midiPortComboBox->setCurrentIndex(index);

    ui->vibratoStrengthSpinBox->setValue(
        settings->get(Settings::MidiVibratoLevel));

    ui->wideVibratoStrengthSpinBox->setValue(
        settings->get(Settings::MidiWideVibratoLevel));

    ui->playNotesWhileEditingCheckBox->setChecked(
        settings->get(Settings::PlayNotesWhileEditing));

    ui->metronomeEnabledCheckBox->setChecked(
        settings->get(Settings::MetronomeEnabled));

    ui->metronomePresetComboBox->setCurrentIndex(
        settings->get(Settings::MetronomePreset));

    ui->strongAccentVolumeSpinBox->setValue(
        settings->get(Settings::MetronomeStrongAccent));

    ui->weakAccentVolumeSpinBox->setValue(
        settings->get(Settings::MetronomeWeakAccent));

    ui->countInEnabledCheckBox->setChecked(
        settings->get(Settings::CountInEnabled));

    ui->countInPresetComboBox->setCurrentIndex(
        settings->get(Settings::CountInPreset));

    ui->countInVolumeSpinBox->setValue(settings->get(Settings::CountInVolume));

    ui->scoreThemeComboBox->setCurrentIndex(
        static_cast<int>(settings->get(Settings::Theme)));

    ui->openInNewWindowCheckBox->setChecked(
        settings->get(Settings::OpenFilesInNewWindow));

    ui->drawSystemOutlineCheckBox->setChecked(
        settings->get(Settings::DrawSystemOutline));

    ui->systemSpacingSpinBox->setValue(
      settings->get(Settings::SystemSpacing));

    const int toolboxIconSize = settings->get(Settings::ToolboxIconSize);
    ui->toolboxIconSizeComboBox->setCurrentIndex(
        toolboxIconSize >= 0 &&
                toolboxIconSize < ui->toolboxIconSizeComboBox->count()
            ? toolboxIconSize
            : 1);

    ui->defaultInstrumentNameLineEdit->setText(
        QString::fromStdString(settings->get(Settings::DefaultInstrumentName)));
    ui->defaultPresetComboBox->setCurrentIndex(
        settings->get(Settings::DefaultInstrumentPreset));

    ui->enableAutoBackupCheckBox->setChecked(settings->get(Settings::BackupEnabled));
    ui->backupIntervalSpinBox->setValue(settings->get(Settings::BackupInterval));

    ui->defaultTuningClickButton->setToolTip(tr("Click to adjust tuning."));
    myDefaultTuning = settings->get(Settings::DefaultTuning);
    ui->defaultTuningClickButton->setText(
        QString::fromStdString(Util::toString(myDefaultTuning)));
    connect(ui->defaultTuningClickButton, &ClickableLabel::clicked, this,
            &PreferencesDialog::editTuning);
}

void PreferencesDialog::saveCurrentSettings()
{
    auto settings = mySettingsManager.getWriteHandle();

    const int midiPortIndex = ui->midiPortComboBox->currentIndex();
    if (midiPortIndex >= 0)
    {
        MidiApiAndPort apiAndPort =
            ui->midiPortComboBox->itemData(midiPortIndex)
                .value<MidiApiAndPort>();
        settings->set(Settings::MidiApiName, apiAndPort.first);
        settings->set(Settings::MidiPortName, apiAndPort.second);
    }

    settings->set(Settings::MidiVibratoLevel,
                  ui->vibratoStrengthSpinBox->value());

    settings->set(Settings::MidiWideVibratoLevel,
                  ui->wideVibratoStrengthSpinBox->value());

    settings->set(Settings::PlayNotesWhileEditing,
                  ui->playNotesWhileEditingCheckBox->isChecked());

    settings->set(Settings::MetronomeEnabled,
                  ui->metronomeEnabledCheckBox->isChecked());

    settings->set(Settings::MetronomePreset,
                  ui->metronomePresetComboBox->currentIndex());

    settings->set(Settings::MetronomeStrongAccent,
                  ui->strongAccentVolumeSpinBox->value());

    settings->set(Settings::MetronomeWeakAccent,
                  ui->weakAccentVolumeSpinBox->value());

    settings->set(Settings::CountInEnabled,
                  ui->countInEnabledCheckBox->isChecked());

    settings->set(Settings::CountInPreset,
                  ui->countInPresetComboBox->currentIndex());

    settings->set(Settings::CountInVolume, ui->countInVolumeSpinBox->value());

    settings->set(Settings::Theme, static_cast<ScoreTheme>(
                                       ui->scoreThemeComboBox->currentIndex()));

    settings->set(Settings::OpenFilesInNewWindow,
                  ui->openInNewWindowCheckBox->isChecked());

    settings->set(Settings::DrawSystemOutline,
                  ui->drawSystemOutlineCheckBox->isChecked());

    settings->set(Settings::SystemSpacing,
                  ui->systemSpacingSpinBox->value());

    settings->set(Settings::ToolboxIconSize,
                  ui->toolboxIconSizeComboBox->currentIndex());

    settings->set(Settings::BackupEnabled,
                  ui->enableAutoBackupCheckBox->isChecked());
    settings->set(Settings::BackupInterval,
                  ui->backupIntervalSpinBox->value());

    settings->set(Settings::DefaultInstrumentName,
                  ui->defaultInstrumentNameLineEdit->text().toStdString());

    settings->set(Settings::DefaultInstrumentPreset,
                  ui->defaultPresetComboBox->currentIndex());

    settings->set(Settings::DefaultTuning, myDefaultTuning);

    mySettingsChanged = true;
}

void PreferencesDialog::restoreOriginalSettings()
{
    if (!mySettingsChanged)
        return;

    auto settings = mySettingsManager.getWriteHandle();

    settings->set(Settings::MidiApiName,
                  myOriginalSettings.get(Settings::MidiApiName));
    settings->set(Settings::MidiPortName,
                  myOriginalSettings.get(Settings::MidiPortName));
    settings->set(Settings::MidiVibratoLevel,
                  myOriginalSettings.get(Settings::MidiVibratoLevel));
    settings->set(Settings::MidiWideVibratoLevel,
                  myOriginalSettings.get(Settings::MidiWideVibratoLevel));
    settings->set(Settings::PlayNotesWhileEditing,
                  myOriginalSettings.get(Settings::PlayNotesWhileEditing));
    settings->set(Settings::MetronomeEnabled,
                  myOriginalSettings.get(Settings::MetronomeEnabled));
    settings->set(Settings::MetronomePreset,
                  myOriginalSettings.get(Settings::MetronomePreset));
    settings->set(Settings::MetronomeStrongAccent,
                  myOriginalSettings.get(Settings::MetronomeStrongAccent));
    settings->set(Settings::MetronomeWeakAccent,
                  myOriginalSettings.get(Settings::MetronomeWeakAccent));
    settings->set(Settings::CountInEnabled,
                  myOriginalSettings.get(Settings::CountInEnabled));
    settings->set(Settings::CountInPreset,
                  myOriginalSettings.get(Settings::CountInPreset));
    settings->set(Settings::CountInVolume,
                  myOriginalSettings.get(Settings::CountInVolume));
    settings->set(Settings::Theme,
                  myOriginalSettings.get(Settings::Theme));
    settings->set(Settings::OpenFilesInNewWindow,
                  myOriginalSettings.get(Settings::OpenFilesInNewWindow));
    settings->set(Settings::DrawSystemOutline,
                  myOriginalSettings.get(Settings::DrawSystemOutline));
    settings->set(Settings::SystemSpacing,
                  myOriginalSettings.get(Settings::SystemSpacing));
    settings->set(Settings::ToolboxIconSize,
                  myOriginalSettings.get(Settings::ToolboxIconSize));
    settings->set(Settings::BackupEnabled,
                  myOriginalSettings.get(Settings::BackupEnabled));
    settings->set(Settings::BackupInterval,
                  myOriginalSettings.get(Settings::BackupInterval));
    settings->set(Settings::DefaultInstrumentName,
                  myOriginalSettings.get(Settings::DefaultInstrumentName));
    settings->set(Settings::DefaultInstrumentPreset,
                  myOriginalSettings.get(Settings::DefaultInstrumentPreset));
    settings->set(Settings::DefaultTuning,
                  myOriginalSettings.get(Settings::DefaultTuning));

    mySettingsChanged = false;
}

void PreferencesDialog::accept()
{
    done(Accepted);
}

void PreferencesDialog::reject()
{
    restoreOriginalSettings();
    QDialog::reject();
}

void PreferencesDialog::editTuning()
{
    TuningDialog dialog(this, myDefaultTuning, myDictionary);

    if (dialog.exec() == QDialog::Accepted)
    {
        myDefaultTuning = dialog.getTuning();
        ui->defaultTuningClickButton->setText(
            QString::fromStdString(Util::toString(myDefaultTuning)));
        saveCurrentSettings();
    }
}
