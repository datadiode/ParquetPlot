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
    void createActions();
    void about();

    QMenu *helpMenu;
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
    QAction *aboutAct;
    QAction *aboutQtAct;
};
