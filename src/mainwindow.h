// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Furkan Selim Cetin

#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QColor>
#include <QJSEngine>
#include <QList>
#include <memory>
#include <QMap>
#include <QPoint>
#include <QPair>
#include <QStack>
#include <QStringList>

class QCustomPlot;
class ParquetData;
class QLabel;
class QPushButton;
class QCPGraph;
class QCPItemLine;
class QCPItemText;
class QCPItemTracer;
class QCPAxis;
class QCPAxisRect;
class QCPLegend;
class QCPMarginGroup;
class QCPAbstractPlottable;
class QStackedWidget;
class QToolBar;
class QAction;
class TableBrowser;
class QTreeWidget;
class QTableWidget;
class SignalTreeWidget;

struct PlotPanelSettings
{
    QString label = "Values";
    bool logarithmic = false;
    bool automatic_range = true;
    double minimum = 0.0;
    double maximum = 1.0;
    double height = 1.0;
};

struct PlotSeriesSettings
{
    int panel = 0;
    int style = 0; // Line, step, or points (signals only).
    double multiplier = 1.0;
    double offset = 0.0;
};

enum class InteractionMode
{
    Normal,
    BoxZoom,
    xZoom,
    yZoom,
    AddMarker
};

enum class MarkerType
{
    Generic,
    FalsePositive,
    FalseNegative
};

struct ZoomState
{
    double x_min, x_max;
    QList<QPair<double, double>> y_ranges;
};

struct MarkerData
{
    double x;
    double y;
    int curve_index;
    int point_index;
    MarkerType type;
    QCPItemTracer *point;
    QCPItemText *label;
};

class MainWindow : public QMainWindow
{
    Q_OBJECT
    friend class MainWindowTest;

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    void openParquetFile(const QString &filename);
    void openTableFiles(const QStringList &filenames);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private slots:
    void openFile();
    void showPlot();
    void reopenColumnDialog();
    void setBoxZoomMode();
    void setXZoomMode();
    void setYZoomMode();
    void setAddMarkerMode();
    void setAddFalsePositiveMode();
    void setAddFalseNegativeMode();
    void exportMarkers();
    void saveEditedParquet();
    void zoomIn();
    void zoomOut();
    void fitView();
    void undoZoom();
    void applyTargetHeight();
    void deleteMarker(int id);

private:
    QScopedPointer<QJSEngine> js_engine;
    // Maps pseudo signal names ("<formula path>|<export>") to the module exporting them.
    QHash<QString, QJSValue> formula_signals;
    std::vector<double> evaluateFormulaSignal(const QString &name, size_t row_count);
    // In-memory copies of dropped .browser files and the name of their x variable.
    QMap<QString, QByteArray> browser_files;
    QMap<QString, QByteArray> browser_x_variables;
    // Per .browser file: variable name -> assigned signal name.
    QMap<QString, QMap<QString, QString>> browser_assignments;
    void writeBrowserContextScript(QIODevice *socket, const QString &path) const;
    class QTcpServer *browser_server = nullptr;
    class QWebSocketServer *signal_socket_server = nullptr;
    void startSignalSocketServer();
    void handleSignalSocketMessage(class QWebSocket *socket, const QString &message);
    void openDroppedBrowserFile(const QString &filename);
    void assignBrowserVariable(const QString &path, const QString &variable, int signal_index);
    void serveBrowserFile(QIODevice *socket, const QString &path, const QByteArray &request);
    void serveBrowserFile(const QString &path);
    QString cookie();
    QCustomPlot *plot;
    SignalTreeWidget *signal_tree = nullptr;
    QTableWidget *signal_table = nullptr;
    QWidget *plot_splitter_handle = nullptr;
    int legend_drag_signal = -1;
    QPoint legend_drag_start;
    QCPAbstractPlottable *plottableAtLegend(QPoint pos) const;
    int indexOfPlottable(QCPAbstractPlottable *plottable) const;
    void moveSignalToPanel(int signal_index, int panel);
    void removeSignalFromPlot(int signal_index);
    double cursor_x[2] = {0.0, 0.0};
    bool cursors_valid = false;
    int dragging_cursor = -1;
    QList<QCPItemLine *> cursor_lines[2];
    QCPItemText *cursor_labels[2] = {nullptr, nullptr};
    void createCursorItems();
    void updateCursorItems();
    int cursorAt(QPoint pos) const;
    size_t sampleIndexAt(double x) const;
    void updateSignalTable();
    QString formatXValue(double x) const;
    void populateSignalTree(const std::vector<std::string> &column_names);
    void addSignalsToPlot(const QStringList &names, int panel);
    void openDroppedParquetFile(const QString &filename);
    void openDroppedFormulaFile(const QString &filename);
    QStackedWidget *view_stack;
    QWidget *plot_page;
    TableBrowser *table_browser;
    QToolBar *plot_toolbar;
    QToolBar *annotation_toolbar;
    QAction *plot_action;
    QAction *table_action;
    QList<QAction *> plot_shortcuts;
    bool annotations_visible = true;
    std::shared_ptr<ParquetData> current_data;
    InteractionMode current_mode = InteractionMode::Normal;

    QMap<int, MarkerData> markers;
    int next_marker_id = 0;
    int selected_marker_id = -1;
    MarkerType current_marker_type = MarkerType::Generic;

    QStack<ZoomState> zoom_history;
    QList<QCPGraph *> target_graphs;
    QString current_file_path;
    QString x_column_name = "raw_idx";
    std::vector<std::string> column_names;
    QStringList signal_column_names = {"ecg1_raw", "puls_raw"};
    QStringList trigger_column_names = {"target"};
    QMap<QString, QColor> custom_plot_colors;
    QMap<QString, QString> signal_meas_unit;
    QList<PlotPanelSettings> panel_settings = {PlotPanelSettings{}};
    QList<PlotSeriesSettings> signal_settings;
    QList<PlotSeriesSettings> target_settings;
    QList<QCPAxisRect *> panel_rects;
    QList<QCPLegend *> panel_legends;
    QCPMarginGroup *panel_margin_group = nullptr;
    QCPAxisRect *active_panel = nullptr;
    bool synchronizing_x = false;

    QPoint drag_start;
    QCPItemLine *selection_rect[4];
    bool dragging = false;
    QPoint view_drag_start;
    double view_drag_x_lower = 0.0;
    double view_drag_x_upper = 0.0;
    bool view_dragging = false;
    bool view_drag_active = false;

    QPushButton *box_zoom_btn;
    QPushButton *x_zoom_btn;
    QPushButton *y_zoom_btn;
    QPushButton *add_marker_btn;
    QPushButton *add_fp_marker_btn;
    QPushButton *add_fn_marker_btn;
    QPushButton *undo_btn;
    QPushButton *select_columns_btn;
    class QDoubleSpinBox *target_height_spin;
    double target_height = 1000.0;

    void setupUI();
    void setupToolbar();
    void showTable(bool from_current_x);
    bool selectColumnsForFile(const QString &filename, bool preserve_view, const char *preferred_x_column = nullptr);
    void setupPlot(const std::shared_ptr<ParquetData> &data, bool preserve_view);
    void setupPanels();
    void fitPanelRanges();
    void synchronizeXRange(double lower, double upper);
    QCPAxisRect *panelAt(QPoint position) const;
    QCPAxis *activeYAxis() const;
    void showSelection(QPoint current_pos, bool full_x, bool full_y);
    QColor automaticPlotColor(int series_index) const;
    QColor plotColor(bool target, int series_index) const;
    QString plotColorKey(bool target, int series_index) const;
    void updateModeButtons();
    void saveZoomState();
    void updateTargetPlot();
    bool isTargetGraph(const QCPGraph *graph) const;
    void addMarkerAtCurve(QPoint pixel_pos);
    QString markerLabelText(MarkerType type, double x, double y) const;
    QString markerTypeName(MarkerType type) const;
    QColor markerTypeColor(MarkerType type) const;
    QString formatMarkerLine(const QString &name, MarkerType type) const;
    bool isGraphAllowedForMarker(MarkerType type, int curve_idx) const;
    void refreshFalsePositiveMarkerPositions();
    double findNearestPointOnCurve(int curve_idx, QPoint pixel_pos, int &point_idx);
    int findMarkerAt(QPoint pixel_pos) const;
    int findNearestPointByKey(int curve_idx, double x) const;
    void selectMarker(int marker_id);
    void moveSelectedMarker(int key);
    void updateMarkerPosition(int marker_id, int curve_idx, int point_idx);
    void updateMarkerVisual(int marker_id);
    void updateMarkerLabelPosition(int marker_id);
    void updateMarkerLabelPositions();
    void clearSelectionRect();
    void showBoxSelection(QPoint current_pos);
    void showXSelection(QPoint current_pos);
    //
    void showYSelection(QPoint current_pos);
    //
    void handleMousePress(QMouseEvent *event);
    void handleMouseMove(QMouseEvent *event);
    void handleMouseRelease(QMouseEvent *event);
};

#endif // MAINWINDOW_H
