/*
  * Copyright (C) 2026
  *
  * This program is free software: you can redistribute it and/or modify
  * it under the terms of the GNU General Public License as published by
  * the Free Software Foundation, either version 3 of the License, or
  * (at your option) any later version.
  */

#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <app/scorearea.h>
#include <app/settings.h>
#include <app/settingsmanager.h>
#include <app/tuningdictionary.h>
#include <dialogs/preferencesdialog.h>

#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenuBar>
#include <QStyle>
#include <QTabWidget>

TEST_CASE("Preferences/ThemePreview")
{
    SettingsManager settings;
    TuningDictionary dictionary;
    int updates = 0;
    const QString systemStyle = QApplication::style()->objectName();
    const QColor systemWindow = QApplication::palette().color(QPalette::Window);
    settings.subscribeToChanges([&]() {
        ++updates;
        ApplicationTheme theme;
        {
            auto read = settings.getReadHandle();
            theme = read->get(Settings::AppTheme);
        }
        applyApplicationTheme(theme, systemStyle);
    });

    PreferencesDialog dialog(nullptr, settings, dictionary);
    dialog.show();
    QApplication::processEvents();
    auto tabs = dialog.findChild<QTabWidget *>("tabWidget");
    auto theme = dialog.findChild<QComboBox *>("applicationThemeComboBox");
    auto scoreTheme = dialog.findChild<QComboBox *>("scoreThemeComboBox");
    auto layout = dialog.findChild<QFormLayout *>("formLayout_5");
    REQUIRE(tabs != nullptr);
    REQUIRE(theme != nullptr);
    REQUIRE(scoreTheme != nullptr);
    REQUIRE(layout != nullptr);
    CHECK(tabs->widget(0)->objectName() == "generalTab");
    CHECK(tabs->widget(1)->objectName() == "midiTab");
    CHECK(tabs->widget(2)->objectName() == "defaultsTab");
    CHECK(tabs->currentIndex() == 0);
    int themeRow, scoreRow;
    QFormLayout::ItemRole role;
    layout->getWidgetPosition(theme, &themeRow, &role);
    layout->getWidgetPosition(scoreTheme, &scoreRow, &role);
    CHECK(themeRow < scoreRow);

    theme->setCurrentIndex(static_cast<int>(ApplicationTheme::Dark));
    QApplication::processEvents();
    CHECK(settings.getReadHandle()->get(Settings::AppTheme) ==
          ApplicationTheme::Dark);
    CHECK(dialog.palette().color(QPalette::Window).lightness() < 100);
    CHECK(updates == 1);
    static_cast<QDialog &>(dialog).reject();
    CHECK(settings.getReadHandle()->get(Settings::AppTheme) ==
          ApplicationTheme::SystemDefault);
    CHECK(QApplication::palette().color(QPalette::Window) == systemWindow);
    CHECK(updates == 2);

    PreferencesDialog accepted(nullptr, settings, dictionary);
    accepted.show();
    QApplication::processEvents();
    auto acceptedTheme =
        accepted.findChild<QComboBox *>("applicationThemeComboBox");
    REQUIRE(acceptedTheme != nullptr);
    acceptedTheme->setCurrentIndex(static_cast<int>(ApplicationTheme::Light));
    QApplication::processEvents();
    static_cast<QDialog &>(accepted).accept();
    CHECK(settings.getReadHandle()->get(Settings::AppTheme) ==
          ApplicationTheme::Light);
    CHECK(accepted.palette().color(QPalette::Window).lightness() > 150);
    applyApplicationTheme(ApplicationTheme::SystemDefault, systemStyle);
}

TEST_CASE("Preferences/ScoreFollowsApplicationPalette")
{
    SettingsManager settings;
    QWidget parent;
    ScoreArea score(settings, &parent);

    QPalette palette = parent.palette();
    palette.setColor(QPalette::Base, QColor(25, 30, 35));
    parent.setPalette(palette);
    CHECK(score.backgroundBrush().color() == QColor(25, 30, 35));

    {
        auto write = settings.getWriteHandle();
        write->set(Settings::Theme, ScoreTheme::Light);
    }
    palette.setColor(QPalette::Base, QColor(45, 50, 55));
    parent.setPalette(palette);
    CHECK(score.backgroundBrush().color() == QColor(Qt::white));

    {
        auto write = settings.getWriteHandle();
        write->set(Settings::Theme, ScoreTheme::SystemDefault);
    }
    CHECK(score.backgroundBrush().color() == QColor(45, 50, 55));
}

TEST_CASE("Preferences/ThemeAffectsAllWindows")
{
    const QString systemStyle = QApplication::style()->objectName();
    SettingsManager settings;
    TuningDictionary dictionary;
    settings.subscribeToChanges([&]() {
        ApplicationTheme theme;
        {
            auto read = settings.getReadHandle();
            theme = read->get(Settings::AppTheme);
        }
        applyApplicationTheme(theme, systemStyle);
    });
    QMainWindow window;
    window.setStyleSheet("QMainWindow::separator { background: palette(mid); "
                         "width: 1px; height: 1px; }");
    refreshStyleOnPaletteChange(window);
    QDockWidget dock("Panel", &window);
    QLabel panel("Panel contents");
    dock.setWidget(&panel);
    window.addDockWidget(Qt::LeftDockWidgetArea, &dock);
    window.menuBar()->addMenu("Menu");
    QDialog childDialog(&window);
    QDialog otherWindow;
    PreferencesDialog preferences(&window, settings, dictionary);
    auto theme =
        preferences.findChild<QComboBox *>("applicationThemeComboBox");
    REQUIRE(theme != nullptr);
    window.show();
    childDialog.show();
    otherWindow.show();
    preferences.show();
    QApplication::processEvents();
    const QColor initialWindow = window.palette().color(QPalette::Window);
    const QColor initialPanel = panel.palette().color(QPalette::Window);

    theme->setCurrentIndex(static_cast<int>(ApplicationTheme::Dark));
    QApplication::processEvents();
    CHECK(window.palette().color(QPalette::Window).lightness() < 100);
    CHECK(dock.palette().color(QPalette::Window).lightness() < 100);
    CHECK(panel.palette().color(QPalette::Window).lightness() < 100);
    CHECK(childDialog.palette().color(QPalette::Window).lightness() < 100);
    CHECK(otherWindow.palette().color(QPalette::Window).lightness() < 100);
    CHECK(preferences.palette().color(QPalette::Window).lightness() < 100);

    theme->setCurrentIndex(static_cast<int>(ApplicationTheme::Light));
    QApplication::processEvents();
    CHECK(window.palette().color(QPalette::Window).lightness() > 150);
    CHECK(dock.palette().color(QPalette::Window).lightness() > 150);
    CHECK(panel.palette().color(QPalette::Window).lightness() > 150);
    CHECK(childDialog.palette().color(QPalette::Window).lightness() > 150);
    CHECK(otherWindow.palette().color(QPalette::Window).lightness() > 150);
    CHECK(preferences.palette().color(QPalette::Window).lightness() > 150);
    static_cast<QDialog &>(preferences).reject();
    QApplication::processEvents();
    CHECK(window.palette().color(QPalette::Window) == initialWindow);
    CHECK(panel.palette().color(QPalette::Window) == initialPanel);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    return doctest::Context(argc, argv).run();
}
