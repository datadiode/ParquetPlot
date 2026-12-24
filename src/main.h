#include <QMainWindow>

class MainWindow;
class QMdiArea;

class Main : public QMainWindow
{
    Q_OBJECT

public:
    Main();
    MainWindow *createWindow();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void updateMenus();
    void updateWindowMenu();
    void updateToolsMenu();
    void updateDemoMenu();
    void openTool();
    void openDemo();
    void createActions();
    void about();

    QMdiArea *const mdiArea;
    QMenu *windowMenu;
    QAction *newAct;
    QAction *closeAct;
    QAction *closeAllAct;
    QAction *tileAct;
    QAction *cascadeAct;
    QAction *nextAct;
    QAction *previousAct;
    QAction *windowMenuSeparatorAct;
    QMenu *toolsMenu;
    QMenu *demoMenu;
    QMenu *helpMenu;
    QAction *aboutAct;
    QAction *aboutQtAct;

#ifdef WIN32
private:
    QString browser;
public:
	void initBrowser();
public slots:
    void openBrowser(const QUrl& url);
#endif
};
