#pragma once

#include <QMainWindow>
#include <QPointer>
#include <QVector>

#include "glyphicons.h"

class HeaderBar;
class PerformancePage;
class QLineEdit;
class QStackedWidget;
class Sampler;
class SettingsDialog;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool eventFilter(QObject *watched, QEvent *event) override;

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    struct View {
        QWidget *page;
        QString key; // persisted as the last open view
        bool needsProcesses;
        bool needsResources;
        bool needsServices;
    };

    void addView(QWidget *page, const QString &key, Glyph glyph, const QString &text,
                 const QString &toolTip, bool needsProcesses, bool needsResources,
                 bool needsServices = false);
    void showView(int index);
    void setSearchVisible(bool visible);
    void setPaused(bool paused);
    void setupShortcuts();
    void restoreSettings();
    void saveSettings();
    void openSettings();
    void showShortcuts();
    void showAbout();

    Sampler *m_sampler;
    HeaderBar *m_header;
    QWidget *m_searchBar;
    QLineEdit *m_searchField;
    QStackedWidget *m_stack;
    PerformancePage *m_performancePage = nullptr;
    QVector<View> m_views;
    int m_currentView = -1;
    bool m_paused = false;
    // Modeless, so it is kept and re-shown rather than rebuilt each time.
    QPointer<SettingsDialog> m_settingsDialog;
};
