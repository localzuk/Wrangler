// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "KonsoleLauncher.h"

#include <KParts/ReadOnlyPart>
#include <KPluginFactory>
#include <KPluginMetaData>
#include <kde_terminal_interface.h>

#include <QCloseEvent>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
// A plain window that reports when the user closes it.
class TerminalWindow : public QWidget
{
    Q_OBJECT
  public:
    using QWidget::QWidget;
  Q_SIGNALS:
    void closed();

  protected:
    void closeEvent(QCloseEvent *e) override
    {
        Q_EMIT closed();
        QWidget::closeEvent(e);
    }
};

KPluginFactory *konsoleFactory()
{
    static KPluginFactory *factory = [] {
        const auto result = KPluginFactory::loadFactory(KPluginMetaData(QStringLiteral("kf6/parts/konsolepart")));
        return result ? result.plugin : nullptr;
    }();
    return factory;
}
} // namespace

KonsoleLauncher::KonsoleLauncher(QObject *parent) : Wrangler::TerminalLauncher(parent) {}

bool KonsoleLauncher::partAvailable()
{
    return konsoleFactory() != nullptr;
}

void KonsoleLauncher::launch(const QString &title, const QStringList &command)
{
    if (command.isEmpty()) {
        Q_EMIT finished(); // nothing to run; the job's check reports that nothing was installed
        return;
    }
    if (m_running) {
        return; // one terminal at a time: AurTerminalJob checks isRunning() before it gets here
    }
    auto *window = new TerminalWindow;
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(title);
    window->resize(960, 600);
    KParts::ReadOnlyPart *part =
        konsoleFactory() ? konsoleFactory()->create<KParts::ReadOnlyPart>(window, window) : nullptr;
    auto *terminal = qobject_cast<TerminalInterface *>(part);
    if (!part || !terminal) {
        delete window;
        launchExternal(command);
        return;
    }
    auto *layout = new QVBoxLayout(window);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(part->widget());
    m_running = true;

    // The part goes away when the program in it ends; closing the window ends it too. Either way, say so once.
    auto done = std::make_shared<bool>(false);
    auto finish = [this, done] {
        if (!*done) {
            *done = true;
            m_running = false;
            Q_EMIT finished();
        }
    };
    connect(part, &QObject::destroyed, this, finish);
    connect(window, &TerminalWindow::closed, this, finish);
    // The Konsole part does not go away when its program ends: it stays on screen showing the end of the output, and
    // says so with this signal. That is the moment the build is over.
    if (part->metaObject()->indexOfSignal("terminalExited()") >= 0) {
        connect(part, SIGNAL(terminalExited()), this, SLOT(onProgramExited()));
    }
    m_window = window;
    m_finish = finish;
    window->show();
    terminal->startProgram(command.first(), command);
}

void KonsoleLauncher::onProgramExited()
{
    if (m_finish) {
        m_finish();
    }
}

void KonsoleLauncher::closeWindow()
{
    if (m_window) {
        m_window->close();
    }
}

void KonsoleLauncher::launchExternal(const QStringList &command)
{
    // No Konsole part: use whatever terminal the desktop offers, and finish when it exits.
    QString program;
    QStringList args;
    if (!QStandardPaths::findExecutable(QStringLiteral("konsole")).isEmpty()) {
        // --separate: never hand the window to an already running Konsole, or this process would exit at once and
        // the build would be judged before it has even started.
        program = QStringLiteral("konsole");
        args = QStringList{QStringLiteral("--separate"), QStringLiteral("-e")} + command;
    } else if (!QStandardPaths::findExecutable(QStringLiteral("xdg-terminal-exec")).isEmpty()) {
        program = QStringLiteral("xdg-terminal-exec");
        args = command;
    } else {
        Q_EMIT finished(); // nothing to run it in: the job's check will report that nothing was installed
        return;
    }
    m_running = true;
    auto *p = new QProcess(this);
    auto done = [this, p] {
        if (!p->property("reported").toBool()) {
            p->setProperty("reported", true);
            p->deleteLater();
            m_running = false;
            Q_EMIT finished();
        }
    };
    connect(p, &QProcess::finished, this, done);
    // A terminal that cannot be started never emits finished(); without this the job would wait forever.
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart || p->state() == QProcess::NotRunning) {
            done();
        }
    });
    p->start(program, args);
}

#include "KonsoleLauncher.moc"
