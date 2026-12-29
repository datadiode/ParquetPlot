// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Furkan Selim Cetin et al.

// Reuses example code from the Qt Toolkit under the BSD License Usage option
/****************************************************************************
** Copyright (C) 2016 The Qt Company Ltd.
**
** Redistribution and use in source and binary forms, with or without
** modification, are permitted provided that the following conditions are
** met:
**   * Redistributions of source code must retain the above copyright
**     notice, this list of conditions and the following disclaimer.
**   * Redistributions in binary form must reproduce the above copyright
**     notice, this list of conditions and the following disclaimer in
**     the documentation and/or other materials provided with the
**     distribution.
**   * Neither the name of The Qt Company Ltd nor the names of its
**     contributors may be used to endorse or promote products derived
**     from this software without specific prior written permission.
**
**
** THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
** "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
** LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
** A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
** OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
** SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
** LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
** DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
** THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
** (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
** OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
****************************************************************************/

#include <QApplication>
#include <QCommandLineParser>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QUrl>
#include <QFileInfo>
#include <QTimer>
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QMenuBar>
#include <QDir>
#include <QMessageBox>
#include <QSettings>
#include <QDataStream>
#include <QLocalServer>
#include <QLocalSocket>
#include "main.h"
#include "mainwindow.h"

// #define applicationDirPath() applicationDirPath().assign("C:/Program Files/ParquetPlot") // simulates default installation path for testing purposes

Main::Main()
    : mdiArea(new QMdiArea(this))
{
    setCentralWidget(mdiArea);
    connect(mdiArea, &QMdiArea::subWindowActivated, this, &Main::updateMenus);

    createActions();
    updateMenus();

    setWindowIcon(QIcon(":/resources/io.github.selimct.ParquetPlot.svg"));
    setWindowTitle("ParquetPlot");
    setGeometry(100, 100, 1400, 900);

    QSettings settings;
    restoreGeometry(settings.value("MainWindow/geometry").toByteArray());
    restoreState(settings.value("MainWindow/windowState").toByteArray());
}

void Main::closeEvent(QCloseEvent* event)
{
    QSettings settings;
    settings.setValue("MainWindow/geometry", saveGeometry());
    settings.setValue("MainWindow/windowState", saveState());
    QMainWindow::closeEvent(event);
}

MainWindow *Main::createWindow()
{
    MainWindow *child = new MainWindow;
    mdiArea->addSubWindow(child);
    child->show();
    return child;
}

void Main::updateWindowMenu()
{
    windowMenu->clear();
    windowMenu->addAction(newAct);
    windowMenu->addSeparator();
    windowMenu->addAction(closeAct);
    windowMenu->addAction(closeAllAct);
    windowMenu->addSeparator();
    windowMenu->addAction(tileAct);
    windowMenu->addAction(cascadeAct);
    windowMenu->addSeparator();
    windowMenu->addAction(nextAct);
    windowMenu->addAction(previousAct);
    windowMenu->addAction(windowMenuSeparatorAct);

    QList<QMdiSubWindow *> windows = mdiArea->subWindowList();
    windowMenuSeparatorAct->setVisible(!windows.isEmpty());

    for (int i = 0; i < windows.size(); ++i) {
        QMdiSubWindow *child = windows.at(i);
        QString text;
        if (i < 9) {
            text = tr("&%1 %2").arg(i + 1).arg(child->windowTitle());
        } else {
            text = tr("%1 %2").arg(i + 1).arg(child->windowTitle());
        }
        QAction *action = windowMenu->addAction(text, child, [this, child]() {
            mdiArea->setActiveSubWindow(child);
        });
        action->setCheckable(true);
        action->setChecked(child == mdiArea->activeSubWindow());
    }
}

void Main::updateToolsMenu()
{
    toolsMenu->clear();
    QDir toolsDir(QCoreApplication::applicationDirPath() + "/tools");
    for (const QString &fileName : toolsDir.entryList(QDir::Files))
    {
        if (fileName.endsWith(".formula") || fileName.endsWith(".browser"))
        {
            toolsMenu->addAction(fileName, this, &Main::openTool);
        }
    }
}

void Main::updateDemoMenu()
{
    demoMenu->clear();
    QDir toolsDir(QCoreApplication::applicationDirPath() + "/demo");
    for (const QString &fileName : toolsDir.entryList(QDir::Files))
    {
        if (fileName.endsWith(".parquet"))
        {
            demoMenu->addAction(fileName, this, &Main::openDemo);
        }
    }
}

void Main::openTool()
{
    if (MainWindow* child = qobject_cast<MainWindow*>(mdiArea->activeSubWindow()->widget()))
    {
        auto sender = qobject_cast<QAction*>(QObject::sender());
        QString path = QCoreApplication::applicationDirPath();
        child->openParquetFile(path + "/tools/" + sender->text());
    }
}

void Main::openDemo()
{
    if (MainWindow* child = qobject_cast<MainWindow*>(mdiArea->activeSubWindow()->widget()))
    {
        auto sender = qobject_cast<QAction*>(QObject::sender());
        QString path = QCoreApplication::applicationDirPath();
        child->openParquetFile(path + "/demo/" + sender->text());
    }
}

void Main::updateMenus()
{
    bool hasMdiChild = mdiArea->activeSubWindow() != nullptr;
    closeAct->setEnabled(hasMdiChild);
    closeAllAct->setEnabled(hasMdiChild);
    tileAct->setEnabled(hasMdiChild);
    cascadeAct->setEnabled(hasMdiChild);
    nextAct->setEnabled(hasMdiChild);
    previousAct->setEnabled(hasMdiChild);
    windowMenuSeparatorAct->setVisible(hasMdiChild);
}

void Main::createActions()
{
    windowMenu = menuBar()->addMenu(tr("&Window"));
    connect(windowMenu, &QMenu::aboutToShow, this, &Main::updateWindowMenu);

    newAct = new QAction(tr("&New"), this);
    newAct->setStatusTip(tr("Create a new window"));
    connect(newAct, &QAction::triggered, this, &Main::createWindow);

    closeAct = new QAction(tr("Cl&ose"), this);
    closeAct->setStatusTip(tr("Close the active window"));
    connect(closeAct, &QAction::triggered, mdiArea, &QMdiArea::closeActiveSubWindow);

    closeAllAct = new QAction(tr("Close &All"), this);
    closeAllAct->setStatusTip(tr("Close all the windows"));
    connect(closeAllAct, &QAction::triggered, mdiArea, &QMdiArea::closeAllSubWindows);

    tileAct = new QAction(tr("&Tile"), this);
    tileAct->setStatusTip(tr("Tile the windows"));
    connect(tileAct, &QAction::triggered, mdiArea, &QMdiArea::tileSubWindows);

    cascadeAct = new QAction(tr("&Cascade"), this);
    cascadeAct->setStatusTip(tr("Cascade the windows"));
    connect(cascadeAct, &QAction::triggered, mdiArea, &QMdiArea::cascadeSubWindows);

    nextAct = new QAction(tr("Ne&xt"), this);
    nextAct->setShortcuts(QKeySequence::NextChild);
    nextAct->setStatusTip(tr("Move the focus to the next window"));
    connect(nextAct, &QAction::triggered, mdiArea, &QMdiArea::activateNextSubWindow);

    previousAct = new QAction(tr("Pre&vious"), this);
    previousAct->setShortcuts(QKeySequence::PreviousChild);
    previousAct->setStatusTip(tr("Move the focus to the previous window"));
    connect(previousAct, &QAction::triggered, mdiArea, &QMdiArea::activatePreviousSubWindow);

    windowMenuSeparatorAct = new QAction(this);
    windowMenuSeparatorAct->setSeparator(true);

    menuBar()->addSeparator();

    if (QFileInfo(QCoreApplication::applicationDirPath() + "/tools").isDir())
    {
        toolsMenu = menuBar()->addMenu(tr("&Tools"));
        connect(toolsMenu, &QMenu::aboutToShow, this, &Main::updateToolsMenu);
    }

    if (QFileInfo(QCoreApplication::applicationDirPath() + "/demo").isDir())
    {
        demoMenu = menuBar()->addMenu(tr("&Demo"));
        connect(demoMenu, &QMenu::aboutToShow, this, &Main::updateDemoMenu);
    }

    helpMenu = menuBar()->addMenu(tr("&Help"));

    helpMenu->addAction(tr("&About"), this, &Main::about)
            ->setStatusTip(tr("Show the application's About box"));

    helpMenu->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt)
            ->setStatusTip(tr("Show the Qt library's About box"));
}

void Main::about()
{
    QMessageBox msgbox(this);
    msgbox.setIconPixmap(windowIcon().pixmap(64, 64));
    msgbox.setWindowTitle(tr("About ParquetPlot"));
    msgbox.setTextFormat(Qt::RichText);
    msgbox.setTextInteractionFlags(Qt::TextBrowserInteraction);
    msgbox.setText("Version: " VERSION_STRING "<br>"
        "Copyright(C) 2026 Furkan Selim Cetin et al.<br>"
        "<a href='https://github.com/datadiode/ParquetPlot'>https://github.com/datadiode/ParquetPlot</a>");
    msgbox.exec();
}

#ifdef WIN32

#include <QProcess>
#include <windows.h>
#include <shlwapi.h>

void Main::initBrowser()
{
    WCHAR wchPath[MAX_PATH];
    DWORD cchPath = MAX_PATH;
    if (SUCCEEDED(AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, L"IridiumHTML", NULL, wchPath, &cchPath)))
    {
        PathQuoteSpacesW(wchPath);
        browser = QString::fromWCharArray(wchPath);
        QDesktopServices::setUrlHandler("http", this, "openBrowser");
        QDesktopServices::setUrlHandler("https", this, "openBrowser");
    }
}

void Main::openBrowser(const QUrl &url)
{
    QString userDataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/Iridium";
    QString applicationDir = QCoreApplication::applicationDirPath();
    QProcess::startDetached(browser, { url.toString(), "--no-default-browser-check",
                            // Kill remaining Safe Browsing checks – They still talk to Google.
                            // https://www.linuxcompatible.org/story/ungoogled-chromium-144075591321-released
                            "--disable-features=SafeBrowsing,SafeBrowsingExtendedReporting",
                            QLatin1String("--user-agent=%1").arg(MainWindow::exclusiveUserAgent()),
                            QLatin1String("--user-data-dir=%1").arg(QDir::toNativeSeparators(userDataDir)),
                            QLatin1String("--load-extension=%1").arg(QDir::toNativeSeparators(applicationDir + "/unique_tabs")) });
}

#endif

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
#ifdef _WIN32
    app.setStyle("windowsvista");
#endif
    QApplication::setOrganizationName("ParquetPlot");
    QApplication::setApplicationName("ParquetPlot");

    QCommandLineParser parser;
    parser.setApplicationDescription("Plot, annotate, and browse Parquet data");
    parser.addHelpOption();
    parser.addPositionalArgument("files", "Parquet files to open", "[files...]");
    parser.process(app);

    static constexpr QLatin1String single_instance_key("c740730b985e41a384e1ebc4eab37296");

    // Try talking to an already-running instance
    QLocalSocket socket;
    socket.connectToServer(single_instance_key);
    if (socket.waitForConnected(200))
    {
        QByteArray byteArray;
        QDataStream out(&byteArray, QIODevice::WriteOnly);
        out << QDir::currentPath() << parser.positionalArguments();
        socket.write(byteArray);
        socket.waitForBytesWritten(200);
        return 0;
    }

    Main window;

    // Start a local server to listen for future instances
    QLocalServer server;
    server.listen(single_instance_key);

    QObject::connect(&server, &QLocalServer::newConnection, [&server, &window]()
    {
        if (QLocalSocket *client = server.nextPendingConnection())
        {
            client->waitForReadyRead();
            QByteArray byteArray = client->readAll();
            QString dir;
            QStringList filenames;
            QDataStream in(&byteArray, QIODevice::ReadOnly);
            in >> dir >> filenames;
            client->deleteLater();
            QDir::setCurrent(dir);
            for (const QString &filename : filenames)
            {
                MainWindow *child = window.createWindow();
                child->openParquetFile(filename);
            }
        }
    });

#ifdef _WIN32
    window.initBrowser();
#endif
    window.show();

    const QStringList filenames = parser.positionalArguments();
    if (filenames.isEmpty())
    {
        // Start with 4 windows.
        MainWindow *child = nullptr;
        for (int i = 0; i < 4; ++i)
            child = window.createWindow();
        child->setWindowState(Qt::WindowActive | Qt::WindowMaximized);
    }
    else
    {
        QTimer::singleShot(0, &window, [&window, filenames]()
        {
            MainWindow *child = nullptr;
            for (const QString &filename : filenames)
            {
                child = window.createWindow();
                child->openParquetFile(filename);
            }
            child->setWindowState(Qt::WindowActive | Qt::WindowMaximized);
        });
    }

    return app.exec();
}
