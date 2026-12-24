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

#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H

#include <QByteArray>
#include <QKeySequence>
#include <score/tuning.h>
#include <util/settingstree.h>

class QWidget;

/// Preference for whether the score should follow the system default colors,
/// or always use a light / dark theme.
enum class ScoreTheme : int
{
    SystemDefault,
    Light,
    Dark
};

enum class ApplicationTheme : int
{
    SystemDefault,
    Light,
    Dark
};

void applyApplicationTheme(ApplicationTheme theme, const QString &systemStyle);
void refreshStyleOnPaletteChange(QWidget &widget);

/// All predefined settings and their default values.
namespace Settings
{
    extern const Setting<std::string> PreviousDirectory;
    extern const Setting<int> LastZoomLevel;

    extern const Setting<QByteArray> WindowState;
    extern const Setting<std::vector<std::string>> RecentFiles;
    extern const Setting<ScoreTheme> Theme;
    extern const Setting<ApplicationTheme> AppTheme;
    extern const Setting<bool> OpenFilesInNewWindow;
    extern const Setting<bool> DrawSystemOutline;
    extern const Setting<int> SystemSpacing;
    extern const Setting<int> ToolboxIconSize;

    extern const Setting<std::string> DefaultInstrumentName;
    extern const Setting<int> DefaultInstrumentPreset;
    extern const Setting<Tuning> DefaultTuning;

    extern const Setting<bool> BackupEnabled;
    extern const Setting<int> BackupInterval;
}

template <>
struct SettingValueConverter<Tuning>
{
    static Tuning from(const SettingsTree::SettingValue &v);
    static SettingsTree::SettingValue to(const Tuning &t);
};

template <>
struct SettingValueConverter<QByteArray>
{
    static QByteArray from(const SettingsTree::SettingValue &v);
    static SettingsTree::SettingValue to(const QByteArray &array);
};

template <>
struct SettingValueConverter<QKeySequence>
{
    static QKeySequence from(const SettingsTree::SettingValue &v);
    static SettingsTree::SettingValue to(const QKeySequence &seq);
};

template <>
struct SettingValueConverter<ScoreTheme>
{
    static ScoreTheme from(const SettingsTree::SettingValue &v);
    static SettingsTree::SettingValue to(const ScoreTheme &theme);
};

template <>
struct SettingValueConverter<ApplicationTheme>
{
    static ApplicationTheme from(const SettingsTree::SettingValue &v);
    static SettingsTree::SettingValue to(const ApplicationTheme &theme);
};

#endif
