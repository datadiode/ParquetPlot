// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Furkan Selim Cetin

#include "mainwindow.h"
#include "qcustomplot.h"
#include "table/FileTab.h"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QFileDialog>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QDir>
#include <QStringList>
#include <QSettings>
#include <QToolBar>
#include <QToolButton>
#include <QTextStream>
#include <QSaveFile>
#include <QTemporaryFile>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QList>
#include <QSpinBox>
#include <QLineEdit>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSplitter>
#include <QTreeWidget>
#include <QHeaderView>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QDrag>
#include <functional>
#include <QDateTime>
#include <QTimeZone>
#include <cmath>
#include <QJSValueIterator>
#include <QTableWidget>
#include <QStackedWidget>
#include <QMenu>
#include <algorithm>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocketServer>
#include <QWebSocket>
#include <QUrlQuery>
#include <QDesktopServices>
#include <QTimer>

#define SRELL_NO_UNICODE_DATA
#include "srell.hpp"

namespace
{
const char *const kSignalMimeType = "application/x-parquetplot-signals";
const char *const kLegendMimeType = "application/x-parquetplot-legend-signal";
// Tree item roles identifying .browser file nodes (root) and their y variables (children).
constexpr int kBrowserFileRole = Qt::UserRole + 1;
constexpr int kBrowserVariableRole = Qt::UserRole + 2;
// Tree item role identifying .formula file nodes (root).
constexpr int kFormulaFileRole = Qt::UserRole + 3;
}

// Tree whose drag payload is the newline-separated list of full column names
// of all selected leaves (selecting a group selects all signals beneath it).
class SignalTreeWidget : public QTreeWidget
{
public:
    using QTreeWidget::QTreeWidget;
    QLineEdit *createHeaderEdit()
    {
        Q_ASSERT(header_edit == nullptr);
        header_edit = new QLineEdit(this);
        header_edit->setPlaceholderText("Signals");
        warning_action = header_edit->addAction(QIcon::fromTheme(QIcon::ThemeIcon::DialogWarning), QLineEdit::TrailingPosition);
        warning_action->setVisible(false);
        header_edit->setClearButtonEnabled(true);
        header_edit->setFrame(false);
        connect(header_edit, &QLineEdit::textChanged, this, &SignalTreeWidget::filterChanged);
        return header_edit;
    }

protected:
    QMimeData *mimeData(const QList<QTreeWidgetItem *> &items) const override
    {
        QStringList names;
        std::function<void(const QTreeWidgetItem *)> collect = [&](const QTreeWidgetItem *item)
        {
            const QString name = item->data(0, Qt::UserRole).toString();
            if (!name.isEmpty() && !names.contains(name))
                names.append(name);
            for (int i = 0; i < item->childCount(); ++i)
                collect(item->child(i));
        };
        for (const QTreeWidgetItem *item : items)
            collect(item);
        auto *mime = new QMimeData;
        mime->setData(kSignalMimeType, names.join('\n').toUtf8());
        mime->setText(names.join('\n'));
        return mime;
    }
    void resizeEvent(QResizeEvent* event)
    {
        if (header_edit)
        {
            header_edit->setGeometry(0, 0, width(), header()->height());
        }
        return QTreeWidget::resizeEvent(event);
    }

private slots:
    void filterChanged(const QString &text)
    {
        bool invalid = false;
        try
        {
            srell::wregex regex(text.toStdWString(), srell::wregex::ECMAScript | srell::wregex::icase);
            QTreeWidgetItemIterator it(this, QTreeWidgetItemIterator::NoChildren);
            while (QTreeWidgetItem* item = *it++)
            {
                QString itemText = item->text(0);
                if (item->flags() & Qt::ItemNeverHasChildren)
                    continue;
                srell::match_results<const wchar_t*> matches;
                item->setHidden(!regex.search(itemText.toStdWString(), matches));
            }
        }
        catch (const std::exception &)
        {
            invalid = true;
        }
        warning_action->setVisible(invalid);
    }

private:
    QLineEdit *header_edit = nullptr;
    QAction *warning_action = nullptr;
};

class SignalTreeItemDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QTreeWidget *tree = qobject_cast<const QTreeWidget *>(option.widget);
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        // If item sits at top level of tree, elide the text from the left so that the filename is visible.
        if (!tree->model()->parent(index).internalId())
            opt.textElideMode = Qt::ElideLeft;
        QStyledItemDelegate::paint(painter, opt, index);
    }
};

namespace
{
bool assumeTimestampXColumn(const QString& x_column_name)
{
    return x_column_name == QLatin1String(ParquetReader::kMetadataTimeColumn) || x_column_name == QLatin1String("Timestamp");
}

// Formats microseconds since 1970-01-01 UTC as ISO 8601 with fractional seconds.
QString isoFromMicroseconds(double value)
{
    const double rounded = std::round(value);
    qint64 seconds = static_cast<qint64>(std::floor(rounded / 1e6));
    qint64 micros = static_cast<qint64>(rounded - static_cast<double>(seconds) * 1e6);
    if (micros >= 1000000)
    {
        ++seconds;
        micros -= 1000000;
    }
    const QDateTime time = QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC);
    return time.toString("yyyy-MM-ddTHH:mm:ss.%1Z").arg(micros, 6, 10, QChar('0'));
}

class IsoMicrosecondTicker : public QCPAxisTicker
{
protected:
    QString getTickLabel(double tick, const QLocale &, QChar, int) override
    {
        return isoFromMicroseconds(tick);
    }
};
}

// Token sent to the browser which identifies this instance of the application.
const QString MainWindow::browser_token = QUuid::createUuid().toString(QUuid::Id128);

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setupUI();
    setupToolbar();
    startSignalSocketServer();
}

MainWindow::~MainWindow()
{
}

void MainWindow::setupUI()
{
    QWidget *central = new QWidget(this);
    setCentralWidget(central);

    QVBoxLayout *main_layout = new QVBoxLayout(central);
    main_layout->setContentsMargins(0, 0, 0, 0);

    plot = new QCustomPlot();
    plot->setInteraction(QCP::iRangeDrag, true);
    plot->setInteraction(QCP::iRangeZoom, true);
    plot->xAxis->setLabel(QString::fromUtf8(ParquetReader::kRawIdxColumn));
    plot->yAxis->setTickLabels(false);
    panel_rects.append(plot->axisRect());
    panel_legends.append(plot->legend);
    active_panel = plot->axisRect();
    panel_margin_group = new QCPMarginGroup(plot);
    plot->setAutoAddPlottableToLegend(false);
    connect(plot->xAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
            this, [this](const QCPRange &)
            { synchronizeXRange(plot->xAxis->range().lower, plot->xAxis->range().upper); });
    connect(plot->yAxis, QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
            this, [this](const QCPRange &)
            { updateMarkerLabelPositions(); });
    plot->installEventFilter(this);
    connect(plot, &QCustomPlot::mouseDoubleClick, this, &MainWindow::fitView);
    auto *plot_scroll = new QScrollArea(central);
    plot_scroll->setWidgetResizable(true);
    plot_scroll->setFrameShape(QFrame::NoFrame);
    plot_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    plot_scroll->setWidget(plot);
    signal_table = new QTableWidget(0, 9, central);
    signal_table->setObjectName("signalTable");
    signal_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    signal_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    signal_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    signal_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    signal_table->setHorizontalHeaderLabels({"Name", "Key 1", "Value 1", "Key 2", "Value 2",
                                             "Key Diff", "Value Diff", "Min Value", "Max Value"});
    signal_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    signal_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    signal_table->verticalHeader()->setVisible(false);
    signal_table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    signal_table->setStyleSheet("QTableWidget { border: none; }");
    auto *plot_splitter = new QSplitter(Qt::Vertical, central);
    plot_splitter->setHandleWidth(10);
    plot_splitter->addWidget(plot_scroll);
    plot_splitter->addWidget(signal_table);
    plot_splitter->setStretchFactor(0, 1);
    plot_splitter->setStretchFactor(1, 0);
    plot_splitter->setSizes({700, 160});
    plot_splitter_handle = plot_splitter->handle(1);
    plot_splitter_handle->setAcceptDrops(true);
    plot_splitter_handle->setToolTip("Drop signals here to show them in a new plot panel");
    plot_splitter_handle->installEventFilter(this);
    plot_page = plot_splitter;
    view_stack = new QStackedWidget(central);
    view_stack->addWidget(plot_page);
    table_browser = new FileTab(central);
    view_stack->addWidget(table_browser);
    signal_tree = new SignalTreeWidget(central);
    signal_tree->setObjectName("signalTree");
    signal_tree->setHeaderLabel("");
    signal_tree->createHeaderEdit();
    signal_tree->setItemDelegate(new SignalTreeItemDelegate(signal_tree));
    signal_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    signal_tree->setDragEnabled(true);
    signal_tree->setDragDropMode(QAbstractItemView::DragOnly);
    signal_tree->setAcceptDrops(true);
    signal_tree->setExpandsOnDoubleClick(false);
    signal_tree->viewport()->installEventFilter(this);
    signal_tree->setStyleSheet("QTreeWidget { border: none; }");
    connect(signal_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int)
    {
        const QString path = item->data(0, kBrowserFileRole).toString();
        if (!path.isEmpty())
            serveBrowserFile(path);
    });
    signal_tree->setToolTip("Drag signals or groups onto a plot panel to add them.\n"
                            "Drop .parquet files here to open them.");
    plot->setAcceptDrops(true);
    plot->setMouseTracking(true);
    auto *splitter = new QSplitter(Qt::Horizontal, central);
    splitter->addWidget(signal_tree);
    splitter->addWidget(view_stack);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({280, 1100});
    main_layout->addWidget(splitter);
    central->setLayout(main_layout);
}

void MainWindow::setupToolbar()
{
    QToolBar *view_toolbar = addToolBar("Views");
    view_toolbar->setObjectName("viewToolbar");
    view_toolbar->setIconSize(QSize(16, 16));

    view_toolbar->addAction(QIcon::fromTheme(QIcon::ThemeIcon::DocumentOpen), "Open File", this, &MainWindow::openFile);

    select_columns_btn = new QToolButton();
    select_columns_btn->setText("Select Columns");
    select_columns_btn->setToolTip("Change the signals and targets plotted from the current file");
    select_columns_btn->setEnabled(false);
    connect(select_columns_btn, &QToolButton::clicked, this, &MainWindow::reopenColumnDialog);
    view_toolbar->addWidget(select_columns_btn);

    plot_action = view_toolbar->addAction("Plot", this, &MainWindow::showPlot);
    plot_action->setObjectName("showPlot");
    plot_action->setCheckable(true);
    plot_action->setChecked(true);
    table_action = new QAction("Table", this);
    table_action->setObjectName("showTable");
    table_action->setCheckable(true);
    table_action->setToolTip("Show the table");
    connect(table_action, &QAction::triggered, this, [this]() { showTable(false); });
    auto *table_menu = new QMenu(view_toolbar);
    auto *from_plot = table_menu->addAction("From current plot X", this, [this]() { showTable(true); });
    from_plot->setObjectName("tableFromPlot");
    auto *from_start = table_menu->addAction("From beginning", this, [this]() { showTable(false); });
    from_start->setObjectName("tableFromBeginning");
    auto *table_button = new QToolButton(view_toolbar);
    table_button->setObjectName("tableViewButton");
    table_button->setDefaultAction(table_action);
    table_button->setMenu(table_menu);
    table_button->setPopupMode(QToolButton::DelayedPopup);
    view_toolbar->addWidget(table_button);

    plot_toolbar = addToolBar("Plot Controls");
    plot_toolbar->setObjectName("plotToolbar");
    plot_toolbar->setIconSize(QSize(16, 16));

    // Zoom
    box_zoom_btn = new QToolButton;
    box_zoom_btn->setText("Box Zoom");
    connect(box_zoom_btn, &QToolButton::clicked, this, &MainWindow::setBoxZoomMode);
    box_zoom_btn->setCheckable(true);
    plot_toolbar->addWidget(box_zoom_btn);
    x_zoom_btn = new QToolButton;
    x_zoom_btn->setText("X Zoom");
    connect(x_zoom_btn, &QToolButton::clicked, this, &MainWindow::setXZoomMode);
    x_zoom_btn->setCheckable(true);
    // x_zoom_btn->setToolTip("Shortcut: C");
    plot_toolbar->addWidget(x_zoom_btn);
    y_zoom_btn = new QToolButton;
    y_zoom_btn->setText("Y Zoom");
    connect(y_zoom_btn, &QToolButton::clicked, this, &MainWindow::setYZoomMode);
    y_zoom_btn->setCheckable(true);
    plot_toolbar->addWidget(y_zoom_btn);
    plot_toolbar->addAction(QIcon::fromTheme(QIcon::ThemeIcon::ZoomIn), "Zoom In", this, &MainWindow::zoomIn);
    plot_toolbar->addAction(QIcon::fromTheme(QIcon::ThemeIcon::ZoomOut), "Zoom Out", this, &MainWindow::zoomOut);
    plot_toolbar->addAction(QIcon::fromTheme(QIcon::ThemeIcon::ZoomFitBest), "Fit", this, &MainWindow::fitView);
    undo_btn = new QToolButton;
    undo_btn->setToolTip("Undo");
    undo_btn->setIcon(QIcon::fromTheme(QIcon::ThemeIcon::EditUndo));
    connect(undo_btn, &QToolButton::clicked, this, &MainWindow::undoZoom);
    undo_btn->setEnabled(false);
    plot_toolbar->addWidget(undo_btn);

    plot_toolbar->addSeparator();

    // Markers
    add_marker_btn = new QToolButton;
    add_marker_btn->setText("Add Marker");
    connect(add_marker_btn, &QToolButton::clicked, this, &MainWindow::setAddMarkerMode);
    add_marker_btn->setCheckable(true);
    add_marker_btn->setToolTip("Shortcut: M");
    plot_toolbar->addWidget(add_marker_btn);
    add_fp_marker_btn = new QToolButton;
    add_fp_marker_btn->setText("Add FP");
    connect(add_fp_marker_btn, &QToolButton::clicked, this, &MainWindow::setAddFalsePositiveMode);
    add_fp_marker_btn->setCheckable(true);
    add_fp_marker_btn->setToolTip("Shortcut: P");
    plot_toolbar->addWidget(add_fp_marker_btn);
    add_fn_marker_btn = new QToolButton;
    add_fn_marker_btn->setText("Add FN");
    connect(add_fn_marker_btn, &QToolButton::clicked, this, &MainWindow::setAddFalseNegativeMode);
    add_fn_marker_btn->setCheckable(true);
    add_fn_marker_btn->setToolTip("Shortcut: N");
    plot_toolbar->addWidget(add_fn_marker_btn);

    auto addWindowShortcut = [this](const QString &text, const QKeySequence &shortcut, auto slot)
    {
        QAction *action = new QAction(text, this);
        action->setShortcut(shortcut);
        action->setShortcutContext(Qt::WindowShortcut);
        connect(action, &QAction::triggered, this, [this, slot]()
                { (this->*slot)(); });
        addAction(action);
        plot_shortcuts.append(action);
    };

    // addWindowShortcut("Toggle X Zoom", QKeySequence("C"), &MainWindow::setXZoomMode);
    addWindowShortcut("Toggle Add Marker", QKeySequence("M"), &MainWindow::setAddMarkerMode);
    addWindowShortcut("Toggle Add FP", QKeySequence("P"), &MainWindow::setAddFalsePositiveMode);
    addWindowShortcut("Toggle Add FN", QKeySequence("N"), &MainWindow::setAddFalseNegativeMode);

    plot_toolbar->addSeparator();
    plot_toolbar->addAction("Export Markers", this, &MainWindow::exportMarkers);
    plot_toolbar->addAction("Edit Metadata", this, &MainWindow::editMetadataParquet);
    plot_toolbar->addAction(QIcon::fromTheme(QIcon::ThemeIcon::DocumentSave), "Save Parquet", this, &MainWindow::saveEditedParquet);

    plot_toolbar->addSeparator();

    plot_toolbar->addWidget(new QLabel("Target height:"));
    target_height_spin = new QDoubleSpinBox();
    target_height_spin->setRange(-1e6, 1e6);
    target_height_spin->setSingleStep(0.1);
    target_height_spin->setDecimals(4);
    target_height_spin->setValue(target_height);
    plot_toolbar->addWidget(target_height_spin);

    QToolButton *apply_btn = new QToolButton();
    apply_btn->setText("Apply");
    connect(apply_btn, &QToolButton::clicked, this, &MainWindow::applyTargetHeight);
    plot_toolbar->addWidget(apply_btn);

    setXZoomMode(); // for convenience, start in x zoom mode
}

void MainWindow::updateModeButtons()
{
    box_zoom_btn->setChecked(current_mode == InteractionMode::BoxZoom);
    x_zoom_btn->setChecked(current_mode == InteractionMode::xZoom);
    y_zoom_btn->setChecked(current_mode == InteractionMode::yZoom);
    add_marker_btn->setChecked(current_mode == InteractionMode::AddMarker &&
                               current_marker_type == MarkerType::Generic);
    add_fp_marker_btn->setChecked(current_mode == InteractionMode::AddMarker &&
                                  current_marker_type == MarkerType::FalsePositive);
    add_fn_marker_btn->setChecked(current_mode == InteractionMode::AddMarker &&
                                  current_marker_type == MarkerType::FalseNegative);
}

void MainWindow::setBoxZoomMode()
{
    current_mode = (current_mode == InteractionMode::BoxZoom) ? InteractionMode::Normal : InteractionMode::BoxZoom;
    updateModeButtons();
}

void MainWindow::setXZoomMode()
{
    current_mode = (current_mode == InteractionMode::xZoom) ? InteractionMode::Normal : InteractionMode::xZoom;
    updateModeButtons();
}

void MainWindow::setYZoomMode()
{
    current_mode = (current_mode == InteractionMode::yZoom) ? InteractionMode::Normal : InteractionMode::yZoom;
    updateModeButtons();
}

void MainWindow::setAddMarkerMode()
{
    bool already_active = current_mode == InteractionMode::AddMarker &&
                          current_marker_type == MarkerType::Generic;
    current_marker_type = MarkerType::Generic;
    current_mode = already_active ? InteractionMode::Normal : InteractionMode::AddMarker;
    updateModeButtons();
}

void MainWindow::setAddFalsePositiveMode()
{
    bool already_active = current_mode == InteractionMode::AddMarker &&
                          current_marker_type == MarkerType::FalsePositive;
    current_marker_type = MarkerType::FalsePositive;
    current_mode = already_active ? InteractionMode::Normal : InteractionMode::AddMarker;
    updateModeButtons();
}

void MainWindow::setAddFalseNegativeMode()
{
    bool already_active = current_mode == InteractionMode::AddMarker &&
                          current_marker_type == MarkerType::FalseNegative;
    current_marker_type = MarkerType::FalseNegative;
    current_mode = already_active ? InteractionMode::Normal : InteractionMode::AddMarker;
    updateModeButtons();
}

void MainWindow::exportMarkers()
{
    QString filename = QFileDialog::getSaveFileName(this, "Export Markers", "", "Text Files (*.txt);;All Files (*)");
    if (filename.isEmpty())
        return;

    QFile file(filename);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        QMessageBox::warning(this, "Export Markers", QString("Could not write to %1").arg(filename));
        return;
    }

    QString export_text = formatMarkerLine("false_pos", MarkerType::FalsePositive) + "\n" +
                          formatMarkerLine("false_neg", MarkerType::FalseNegative) + "\n";

    QTextStream out(&file);
    out << export_text;

    QApplication::clipboard()->setText(export_text);

    QMessageBox::information(this, "Export Markers",
                             QString("Exported markers to %1 and copied them to the clipboard.").arg(filename));
}

class EnsurePlaceholderRowDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override
    {
        // Follow a suggestion from https://forum.qt.io/topic/53337
        QStyledItemDelegate::setModelData(editor, model, index);
        if (QLineEdit *lineedit = qobject_cast<QLineEdit *>(editor))
        {
            if (lineedit->text().isEmpty())
            {
                if (index.row() < model->rowCount() - 1)
                {
                    model->removeRow(index.row());
                }
            }
            else if (index.row() == model->rowCount() - 1)
            {
                model->insertRow(model->rowCount());
            }
        }
    }
};

// Modified from https://stackoverflow.com/a/78987444
// Posted by CPPUIX, modified by community. See post 'Timeline' for change history
// Retrieved 2026-12-20, License - CC BY-SA 4.0
// This reworked version of the suggested solution creates the least quirky TAB
// behavior I managed to achieve. It involves an extra TAB keystroke which closes
// the persistent editor before it allows the focus to move to the next widget.
class TableWidget : public QTableWidget
{
public:
    using QTableWidget::QTableWidget;

protected:
    QModelIndex moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override
    {
        struct ParentWidget : public QWidget
        {
            using QWidget::focusNextChild;
            using QWidget::focusPreviousChild;
        };
        QModelIndex current = currentIndex();
        ParentWidget *const parent = static_cast<ParentWidget *>(parentWidget());
        if (cursorAction == MoveNext && current.row() == rowCount() - 1 && current.column() == columnCount() - 1)
        {
            if (isPersistentEditorOpen(item(current.row(), current.column())))
                parent->focusNextChild();
        }
        else if (cursorAction == MovePrevious && current.row() == 0 && current.column() == 0)
        {
            if (isPersistentEditorOpen(item(current.row(), current.column())))
                parent->focusPreviousChild();
        }
        else
        {
            current = QTableWidget::moveCursor(cursorAction, modifiers);
        }
        return current;
    }
    void focusInEvent(QFocusEvent *event) override
    {
        QTableWidget::focusInEvent(event);
        QTableWidgetItem *current = nullptr;
        switch (event->reason())
        {
        case Qt::TabFocusReason:
            current = item(0, 0);
            break;
        case Qt::BacktabFocusReason:
            current = item(rowCount() - 1, columnCount() - 1);
            break;
        default:
            break;
        }
        if (current)
        {
            setCurrentItem(current);
            editItem(current);
        }
    }
};

class MetadataDialog : public QDialog
{
public:
    explicit MetadataDialog(ColumnNames &column_names, QWidget *parent = nullptr)
        : QDialog(parent)
        , column_names(column_names)
    {
        resize(1380, 780);
        tableWidget = new TableWidget(this);
        tableWidget->setColumnCount(2);
        tableWidget->setHorizontalHeaderLabels(QStringList() << "Key" << "Value");
        tableWidget->setColumnWidth(0, 800);
        tableWidget->setColumnWidth(1, 500);
        tableWidget->setSelectionMode(QAbstractItemView::NoSelection);
        tableWidget->setEditTriggers(QAbstractItemView::AllEditTriggers);
        tableWidget->setItemDelegateForColumn(0, new EnsurePlaceholderRowDelegate(this));
        buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        int i = 0;
        if (column_names)
        {
            for (const auto &pair : *column_names)
            {
                tableWidget->insertRow(i);
                tableWidget->setItem(i, 0, new QTableWidgetItem(QString::fromStdString(pair.first)));
                tableWidget->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(pair.second)));
                ++i;
            }
        }
        tableWidget->insertRow(i);
        connect(buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QVBoxLayout *mainLayout = new QVBoxLayout;
        mainLayout->addWidget(tableWidget);
        mainLayout->addWidget(buttonBox);
        setLayout(mainLayout);
        setWindowTitle("Edit Metadata");
    }

private:
    void accept() override
    {
        ColumnNames new_column_names;
        new_column_names.optional::emplace();
        for (int i = 0; i < tableWidget->rowCount(); ++i)
        {
            std::pair<std::string, std::string> pair;
            if (QTableWidgetItem *item = tableWidget->item(i, 0))
                pair.first = item->text().trimmed().toStdString();
            if (QTableWidgetItem *item = tableWidget->item(i, 1))
                pair.second = item->text().trimmed().toStdString();
            if (!pair.first.empty())
                new_column_names->insert(pair);
        }
        column_names = std::move(new_column_names);
        QDialog::accept();
    }

private:
    ColumnNames &column_names;
    QTableWidget *tableWidget;
    QDialogButtonBox *buttonBox;
};

void MainWindow::editMetadataParquet()
{
    if (!current_data || current_file_path.isEmpty())
    {
        QMessageBox::warning(this, "Edit Metadata", "Open a Parquet file first.");
        return;
    }

    MetadataDialog dialog(column_names, this);
    dialog.exec();
}

void MainWindow::saveEditedParquet()
{
    if (!current_data || current_file_path.isEmpty())
    {
        QMessageBox::warning(this, "Save Edited Parquet", "Open a Parquet file first.");
        return;
    }

    bool has_false_negative = false;
    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        if (it.value().type == MarkerType::FalseNegative)
        {
            has_false_negative = true;
            break;
        }
    }

    QString false_negative_target;
    if (!target_graphs.isEmpty())
    {
        false_negative_target = target_graphs.first()->name();
        if (has_false_negative && target_graphs.size() > 1)
        {
            bool accepted = false;
            false_negative_target = QInputDialog::getItem(
                this, "False-negative target",
                "Apply FN markers to target column:",
                signal_column_names.sliced(0, target_graphs.size()),
                0, false, &accepted);
            if (!accepted)
                return;
        }
    }

    std::vector<ParquetCellEdit> edits;
    try
    {
        for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
        {
            const MarkerData &marker = it.value();
            if (marker.type == MarkerType::Generic)
                continue;

            int64_t matching_row = -1;
            for (int64_t row = 0; row < static_cast<int64_t>(current_data->raw_idx.size()); ++row)
            {
                if (current_data->raw_idx[row] != marker.x)
                    continue;
                if (matching_row != -1)
                {
                    throw std::runtime_error(
                        QString("Marker at x=%1 is ambiguous because the X column contains that value more than once.")
                            .arg(marker.x, 0, 'g', 16)
                            .toStdString());
                }
                matching_row = row;
            }

            if (matching_row == -1)
            {
                throw std::runtime_error(
                    QString("Could not map marker at x=%1 back to an original Parquet row.")
                        .arg(marker.x, 0, 'g', 16)
                        .toStdString());
            }

            QString target_name = false_negative_target;
            if (marker.type == MarkerType::FalsePositive)
            {
                const int target_index = target_graphs.indexOf(plot->graph(marker.curve_index));
                if (target_index < 0 || target_index >= target_graphs.size())
                    throw std::runtime_error("Could not determine the target column for an FP marker.");
                target_name = target_graphs[target_index]->name();
            }

            edits.push_back({target_name.toStdString(), matching_row,
                             marker.type == MarkerType::FalseNegative});
        }

        const QFileInfo source_info(current_file_path);
        const QString suggested = source_info.absoluteDir().filePath(
            source_info.completeBaseName() + "_edited.parquet");
        QString output_filename = QFileDialog::getSaveFileName(
            this, "Save Edited Parquet", suggested, "Parquet Files (*.parquet)");
        if (output_filename.isEmpty())
            return;
        if (!output_filename.endsWith(".parquet", Qt::CaseInsensitive))
            output_filename += ".parquet";

        const QFileInfo output_info(output_filename);
        const QString source_resolved = source_info.canonicalFilePath();
        const QString output_resolved = output_info.exists()
                                            ? output_info.canonicalFilePath()
                                            : output_info.absoluteDir().canonicalPath() +
                                                  QDir::separator() + output_info.fileName();
        if (QDir::cleanPath(output_info.absoluteFilePath()) ==
                QDir::cleanPath(source_info.absoluteFilePath()) ||
            (!source_resolved.isEmpty() &&
             QDir::cleanPath(output_resolved) == QDir::cleanPath(source_resolved)))
        {
            QMessageBox::warning(this, "Save Edited Parquet",
                                 "Choose a different filename. The open source file will not be overwritten.");
            return;
        }

        QTemporaryFile temporary(
            QFileInfo(output_filename).absoluteDir().filePath(".parquetplot-XXXXXX.parquet"));
        if (!temporary.open())
            throw std::runtime_error("Could not create a temporary file beside the output file.");
        const QString temporary_name = temporary.fileName();
        temporary.close();

        ParquetReader::writeEditedCopy(current_file_path.toStdString(),
                                       temporary_name.toStdString(),
                                       column_names, edits);

        QFile verified_file(temporary_name);
        if (!verified_file.open(QIODevice::ReadOnly))
            throw std::runtime_error("Could not reopen the verified temporary Parquet file.");

        QSaveFile destination(output_filename);
        if (!destination.open(QIODevice::WriteOnly))
            throw std::runtime_error(
                QString("Could not write to %1: %2")
                    .arg(output_filename, destination.errorString())
                    .toStdString());

        while (!verified_file.atEnd())
        {
            const QByteArray block = verified_file.read(1024 * 1024);
            if (block.isEmpty() && verified_file.error() != QFile::NoError)
                throw std::runtime_error("Failed while reading the verified temporary Parquet file.");
            if (destination.write(block) != block.size())
                throw std::runtime_error("Failed while writing the destination Parquet file.");
        }
        verified_file.close();

        if (!destination.commit())
            throw std::runtime_error(
                QString("Could not finalize %1: %2")
                    .arg(output_filename, destination.errorString())
                    .toStdString());

        QMessageBox::information(
            this, "Save Edited Parquet",
            QString("Saved %1 FP/FN change(s) to %2 using Snappy compression.\n\n"
                    "All columns, rows, schema metadata, and values other than the edited target cells were verified before the file was committed.")
                .arg(edits.size())
                .arg(output_filename));
    }
    catch (const std::exception &e)
    {
        QMessageBox::critical(this, "Save Edited Parquet", e.what());
    }
}

void MainWindow::zoomIn()
{
    saveZoomState();
    plot->xAxis->scaleRange(0.8);
    for (QCPAxisRect *rect : panel_rects)
        rect->axis(QCPAxis::atLeft)->scaleRange(0.8);
    updateMarkerLabelPositions();
    plot->replot();
}

void MainWindow::zoomOut()
{
    saveZoomState();
    plot->xAxis->scaleRange(1.25);
    for (QCPAxisRect *rect : panel_rects)
        rect->axis(QCPAxis::atLeft)->scaleRange(1.25);
    updateMarkerLabelPositions();
    plot->replot();
}

void MainWindow::fitView()
{
    saveZoomState();
    fitPanelRanges();
    updateMarkerLabelPositions();
    plot->replot();
}

void MainWindow::saveZoomState()
{
    ZoomState state;
    state.x_min = plot->xAxis->range().lower;
    state.x_max = plot->xAxis->range().upper;
    for (QCPAxisRect *rect : panel_rects)
    {
        const QCPRange range = rect->axis(QCPAxis::atLeft)->range();
        state.y_ranges.append(qMakePair(range.lower, range.upper));
    }
    zoom_history.push(state);
    undo_btn->setEnabled(true);
}

void MainWindow::undoZoom()
{
    if (zoom_history.isEmpty())
        return;
    ZoomState state = zoom_history.pop();
    plot->xAxis->setRange(state.x_min, state.x_max);
    for (int i = 0; i < panel_rects.size() && i < state.y_ranges.size(); ++i)
        panel_rects[i]->axis(QCPAxis::atLeft)->setRange(state.y_ranges[i].first, state.y_ranges[i].second);
    updateMarkerLabelPositions();
    plot->replot();
    if (zoom_history.isEmpty())
    {
        undo_btn->setEnabled(false);
    }
}

void MainWindow::applyTargetHeight()
{
    target_height = target_height_spin->value();
    if (current_data)
    {
        updateTargetPlot();
        plot->replot();
    }
}

void MainWindow::openFile()
{
    QSettings settings;
    QString last_directory = settings.value("files/lastParquetDirectory", QDir::homePath()).toString();

    QString filename = QFileDialog::getOpenFileName(this, "Open File", last_directory,
        "Supported files (*.parquet *.parquet.gz *.formula *.browser);;Parquet files (*.parquet *.parquet.gz);;Formula files (*.formula);;Browser files (*.browser)");
    if (filename.isEmpty())
        return;

    openParquetFile(filename);
}

void MainWindow::showPlot()
{
    view_stack->setCurrentWidget(plot_page);
    plot_toolbar->show();
    plot_action->setChecked(true);
    table_action->setChecked(false);
    select_columns_btn->setEnabled(current_data != nullptr);
    for (QAction *action : plot_shortcuts)
        action->setEnabled(true);
    plot->setFocus();
    plot->replot();
}

void MainWindow::showTable(bool from_current_x)
{
    table_browser->load(current_file_path);
    qsizetype row = 0;
    if (from_current_x && current_data)
    {
        const double left = plot->xAxis->range().lower;
        double best_x = std::numeric_limits<double>::infinity();
        double nearest_distance = std::numeric_limits<double>::infinity();
        qsizetype nearest_row = 0;
        bool found = false;
        for (qsizetype i = 0; i < static_cast<qsizetype>(current_data->raw_idx.size()); ++i)
        {
            const double x = current_data->raw_idx[i];
            if (!std::isfinite(x))
                continue;
            if (std::abs(x - left) < nearest_distance)
            {
                nearest_distance = std::abs(x - left);
                nearest_row = i;
            }
            if (x >= left && x < best_x)
            {
                best_x = x;
                row = i;
                found = true;
            }
        }
        if (!found)
            row = nearest_row;
    }
    view_stack->setCurrentWidget(table_browser);
    plot_toolbar->hide();
    plot_action->setChecked(false);
    table_action->setChecked(true);
    for (QAction *action : plot_shortcuts)
        action->setEnabled(false);
    table_browser->showFromRow(row);
}

void MainWindow::openParquetFile(const QString &filename)
{
    if (filename.isEmpty())
        return;

    if (filename.endsWith(".parquet", Qt::CaseInsensitive) ||
        filename.endsWith(".parquet.gz", Qt::CaseInsensitive))
    {
        QSettings settings;
        settings.setValue("files/lastParquetDirectory", QFileInfo(filename).absolutePath());
        openDroppedParquetFile(filename);
    }
    else if (filename.endsWith(".formula", Qt::CaseInsensitive))
    {
        openDroppedFormulaFile(filename);
    }
    else if (filename.endsWith(".browser", Qt::CaseInsensitive))
    {
        openDroppedBrowserFile(filename);
    }
}

void MainWindow::reopenColumnDialog()
{
    if (!current_file_path.isEmpty())
        selectColumnsForFile(current_file_path, true);
}

bool MainWindow::selectColumnsForFile(const QString &filename, bool preserve_view, const char *preferred_x_column)
{
    try
    {
        if (column_names.empty())
        {
            throw std::runtime_error("The parquet file has no columns");
        }

        if (preferred_x_column && column_names.front() == preferred_x_column)
        {
            return true;
        }

        QDialog column_dialog(this);
        column_dialog.setWindowTitle("Select Columns and Plot Panels");
        column_dialog.resize(1380, 780);
        QVBoxLayout *dialog_layout = new QVBoxLayout(&column_dialog);
        QScrollArea *scroll = new QScrollArea(&column_dialog);
        scroll->setWidgetResizable(true);
        scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        QWidget *contents = new QWidget(scroll);
        scroll->setWidget(contents);
        dialog_layout->addWidget(scroll);
        QVBoxLayout *contents_layout = new QVBoxLayout(contents);
        QFormLayout *form = new QFormLayout;
        contents_layout->addLayout(form);
        contents_layout->addStretch(INT_MAX); // prevents undesired vertical stretching of form rows
        form->setFormAlignment(Qt::AlignTop);
        QLabel *description = new QLabel(
            "Panels are stacked from top to bottom and share the X-axis. Assign each column to a panel. "
            "Signals display value × multiplier + offset; target multipliers adjust the toolbar target height. "
            "Log axes show positive values only. Click a color to customize it.");
        description->setWordWrap(false);
        form->addRow(description);

        QComboBox *x_combo = new QComboBox(&column_dialog);
        x_combo->setObjectName("xColumn");
        const bool has_metadata_time = ParquetReader::hasMetadataTime(column_names);
        x_combo->addItem(QString::fromUtf8(has_metadata_time ?ParquetReader::kMetadataTimeColumn : ParquetReader::kRawIdxColumn));

        for (const std::string &name : column_names)
        {
            const QString column = QString::fromStdString(name);
            x_combo->addItem(column);
        }

        auto preselect = [](QComboBox *combo, const QString &preferred)
        {
            const int index = combo->findText(preferred, Qt::MatchFixedString);
            if (index >= 0)
                combo->setCurrentIndex(index);
        };

        if (preserve_view)
            preselect(x_combo, x_column_name);
        else
            x_combo->setCurrentIndex(0);

        form->addRow("X axis:", x_combo);

        QSpinBox *panel_count = new QSpinBox(contents);
        panel_count->setObjectName("panelCount");
        panel_count->setRange(1, 16);
        panel_count->setValue(preserve_view ? panel_settings.size() : 1);
        form->addRow("Stacked panels:", panel_count);

        const int placeholder_height = panel_count->height(); // for buttons acting as placeholders to create new rows when clicked

        QTableWidget *panel_table = new QTableWidget(0, 7, contents);
        panel_table->setObjectName("panelSettings");
        panel_table->setHorizontalHeaderLabels({"Panel", "Y label", "Scale", "Y range", "Minimum", "Maximum", "Height weight"});
        panel_table->verticalHeader()->hide();
        panel_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        auto number_box = [](QWidget *parent, double value)
        {
            QDoubleSpinBox *box = new QDoubleSpinBox(parent);
            box->setRange(-1e12, 1e12);
            box->setDecimals(8);
            box->setValue(value);
            return box;
        };
        auto resize_panels = [&]()
        {
            const int previous = panel_table->rowCount();
            panel_table->setRowCount(panel_count->value());
            for (int i = previous; i < panel_count->value(); ++i)
            {
                const PlotPanelSettings settings = preserve_view && i < panel_settings.size()
                                                       ? panel_settings[i] : PlotPanelSettings{};
                auto *item = new QTableWidgetItem(QString::number(i + 1));
                item->setFlags(Qt::ItemIsEnabled);
                panel_table->setItem(i, 0, item);
                panel_table->setCellWidget(i, 1, new QLineEdit(settings.label, panel_table));
                auto *scale = new QComboBox(panel_table);
                scale->addItems({"Linear", "Logarithmic"});
                scale->setCurrentIndex(settings.logarithmic ? 1 : 0);
                panel_table->setCellWidget(i, 2, scale);
                auto *range = new QComboBox(panel_table);
                range->addItems({"Automatic", "Fixed"});
                range->setCurrentIndex(settings.automatic_range ? 0 : 1);
                panel_table->setCellWidget(i, 3, range);
                auto *minimum = number_box(panel_table, settings.minimum);
                auto *maximum = number_box(panel_table, settings.maximum);
                panel_table->setCellWidget(i, 4, minimum);
                panel_table->setCellWidget(i, 5, maximum);
                auto *height = number_box(panel_table, settings.height);
                height->setRange(0.1, 10.0);
                height->setDecimals(1);
                height->setSingleStep(0.1);
                panel_table->setCellWidget(i, 6, height);
                minimum->setEnabled(!settings.automatic_range);
                maximum->setEnabled(!settings.automatic_range);
                connect(range, &QComboBox::currentIndexChanged, &column_dialog, [minimum, maximum](int index)
                        { minimum->setEnabled(index == 1); maximum->setEnabled(index == 1); });
            }
            panel_table->setFixedHeight(panel_table->horizontalHeader()->height() +
                panel_table->rowHeight(0) * std::min(6, panel_count->value()) + 2 * panel_table->frameWidth());
        };
        resize_panels();
        connect(panel_count, &QSpinBox::valueChanged, &column_dialog, resize_panels);
        form->addRow(panel_table);

        QList<QComboBox *> target_combos;
        QList<QComboBox *> signal_combos;
        QMap<QComboBox *, QPushButton *> color_buttons;
        QMap<QComboBox *, QPushButton *> automatic_buttons;
        QMap<QString, QColor> pending_colors = custom_plot_colors;
        QMap<QComboBox *, QSpinBox *> series_panels;
        QMap<QComboBox *, QComboBox *> series_styles;
        QMap<QComboBox *, QDoubleSpinBox *> series_multipliers;
        QMap<QComboBox *, QDoubleSpinBox *> series_offsets;

        auto add_series_controls = [&](bool target, QComboBox *combo, QHBoxLayout *layout, QWidget *row)
        {
            const int index = (target ? target_combos.indexOf(combo) : target_combos.size() + signal_combos.indexOf(combo));
            const PlotSeriesSettings settings = preserve_view && index < signal_settings.size()
                                                ? signal_settings[index] : PlotSeriesSettings{};
            auto *panel = new QSpinBox(row);
            panel->setObjectName(target ? "targetPanel" : "signalPanel");
            panel->setPrefix("Panel ");
            panel->setRange(1, panel_count->value());
            panel->setValue(settings.panel + 1);
            series_panels.insert(combo, panel);
            layout->addWidget(panel);
            connect(panel_count, &QSpinBox::valueChanged, panel, [panel](int count) { panel->setMaximum(count); });
            if (!target)
            {
                auto *style = new QComboBox(row);
                style->addItems({"Line", "Step", "Points"});
                style->setCurrentIndex(settings.style);
                series_styles.insert(combo, style);
                layout->addWidget(style);
            }
            auto *multiplier = number_box(row, settings.multiplier);
            multiplier->setObjectName(target ? "targetMultiplier" : "signalMultiplier");
            multiplier->setPrefix(target ? "Height × " : "× ");
            multiplier->setToolTip(target ? "Multiply the toolbar target height for this column" : "Multiply signal values");
            series_multipliers.insert(combo, multiplier);
            layout->addWidget(multiplier);
            if (!target)
            {
                auto *offset = number_box(row, settings.offset);
                offset->setObjectName("signalOffset");
                offset->setPrefix("Offset ");
                series_offsets.insert(combo, offset);
                layout->addWidget(offset);
            }
        };

        auto color_key = [](bool target, const QString &name)
        {
            return QString("%1/%2").arg(target ? "target" : "signal", name);
        };

        auto refresh_color = [&](bool target, QComboBox *combo)
        {
            QPushButton *color_button = color_buttons.value(combo);
            QPushButton *automatic_button = automatic_buttons.value(combo);
            if (!color_button || !automatic_button)
                return;

            const int row_index = target ? target_combos.indexOf(combo) : signal_combos.indexOf(combo);
            const int automatic_index = (target ? 0 : target_combos.size()) + std::max(0, row_index);
            const QString key = color_key(target, combo->currentText());
            const bool is_custom = pending_colors.contains(key);
            const QColor color = is_custom ? pending_colors.value(key) : automaticPlotColor(automatic_index);
            const QString text_color = color.lightness() < 145 ? "white" : "black";

            color_button->setText(color.name(QColor::HexRgb).toUpper());
            color_button->setStyleSheet(QString("background-color: %1; color: %2;")
                                            .arg(color.name(QColor::HexRgb), text_color));
            color_button->setToolTip(is_custom ? "Choose a different custom color" : "Choose a custom color");
            automatic_button->setEnabled(is_custom);
        };

        auto refresh_all_colors = [&]()
        {
            for (QComboBox *combo : signal_combos)
                refresh_color(false, combo);
            for (QComboBox *combo : target_combos)
                refresh_color(true, combo);
        };

        auto add_color_controls = [&](bool target, QComboBox *combo, QHBoxLayout *row_layout, QWidget *row)
        {
            QPushButton *color_button = new QPushButton(row);
            color_button->setMinimumWidth(90);
            QPushButton *automatic_button = new QPushButton("Auto", row);
            automatic_button->setToolTip("Restore the automatic high-contrast palette color");
            color_buttons.insert(combo, color_button);
            automatic_buttons.insert(combo, automatic_button);
            row_layout->addWidget(color_button);
            row_layout->addWidget(automatic_button);

            connect(combo, &QComboBox::currentTextChanged, &column_dialog,
                    [&, target, combo]()
                    { refresh_color(target, combo); });
            connect(color_button, &QPushButton::clicked, &column_dialog,
                    [&, target, combo]()
                    {
                        const int row_index = target ? target_combos.indexOf(combo) : signal_combos.indexOf(combo);
                        const int automatic_index = (target ? signal_combos.size() : 0) + std::max(0, row_index);
                        const QString key = color_key(target, combo->currentText());
                        const QColor initial = pending_colors.value(key, automaticPlotColor(automatic_index));
                        const QColor selected = QColorDialog::getColor(initial, &column_dialog, "Choose Plot Color");
                        if (selected.isValid())
                        {
                            pending_colors.insert(key, selected);
                            refresh_color(target, combo);
                        }
                    });
            connect(automatic_button, &QPushButton::clicked, &column_dialog,
                    [&, target, combo]()
                    {
                        pending_colors.remove(color_key(target, combo->currentText()));
                        refresh_color(target, combo);
                    });

            refresh_color(target, combo);
        };

        QWidget *targets_widget = new QWidget(&column_dialog);
        QVBoxLayout *targets_layout = new QVBoxLayout(targets_widget);
        targets_layout->setContentsMargins(0, 0, 0, 0);
        QPushButton *add_target_button = nullptr;

        auto add_target_row = [&](const QString &preferred)
        {
            QWidget *row = new QWidget(targets_widget);
            QHBoxLayout *row_layout = new QHBoxLayout(row);
            row_layout->setContentsMargins(0, 0, 0, 0);

            QComboBox *combo = new QComboBox(row);
            for (const std::string &name : column_names)
                combo->addItem(QString::fromStdString(name));
            preselect(combo, preferred);

            QPushButton *remove_button = new QPushButton("Remove", row);
            remove_button->setToolTip("Do not plot this target");
            row_layout->addWidget(combo, 1);
            target_combos.append(combo);
            add_series_controls(true, combo, row_layout, row);
            add_color_controls(true, combo, row_layout, row);
            row_layout->addWidget(remove_button);
            if (add_target_button)
                targets_layout->insertWidget(targets_layout->indexOf(add_target_button), row);
            else
                targets_layout->addWidget(row);
            connect(remove_button, &QPushButton::clicked, &column_dialog,
                    [&, row, combo]()
                    {
                        target_combos.removeAll(combo);
                        series_panels.remove(combo);
                        series_styles.remove(combo);
                        series_multipliers.remove(combo);
                        series_offsets.remove(combo);
                        color_buttons.remove(combo);
                        automatic_buttons.remove(combo);
                        row->deleteLater();
                        refresh_all_colors();
                    });
        };

        QStringList initial_targets = preserve_view
                                    ? signal_column_names.sliced(0, target_graphs.size())
                                    : QStringList{"target"};
        for (const QString &target_name : initial_targets)
            if (preserve_view || x_combo->findText(target_name) >= 0)
                add_target_row(target_name);

        add_target_button = new QPushButton("Add target", targets_widget);
        add_target_button->setFixedHeight(placeholder_height);
        targets_layout->addWidget(add_target_button);
        connect(add_target_button, &QPushButton::clicked, &column_dialog,
                [&add_target_row]()
                { add_target_row(QString()); });
        form->addRow("Targets:", targets_widget);

        QWidget *signals_widget = new QWidget(&column_dialog);
        QVBoxLayout *signals_layout = new QVBoxLayout(signals_widget);
        signals_layout->setContentsMargins(0, 0, 0, 0);
        QPushButton *add_signal_button = nullptr;

        auto add_signal_row = [&](const QString &preferred)
        {
            QWidget *row = new QWidget(signals_widget);
            QHBoxLayout *row_layout = new QHBoxLayout(row);
            row_layout->setContentsMargins(0, 0, 0, 0);

            QComboBox *combo = new QComboBox(row);
            for (const std::string &name : column_names)
                combo->addItem(QString::fromStdString(name));
            preselect(combo, preferred);

            QPushButton *remove_button = new QPushButton("Remove", row);
            remove_button->setToolTip("Do not plot this signal");
            row_layout->addWidget(combo, 1);
            signal_combos.append(combo);
            add_series_controls(false, combo, row_layout, row);
            add_color_controls(false, combo, row_layout, row);
            row_layout->addWidget(remove_button);
            if (add_signal_button)
                signals_layout->insertWidget(signals_layout->indexOf(add_signal_button), row);
            else
                signals_layout->addWidget(row);
            connect(remove_button, &QPushButton::clicked, &column_dialog,
                    [&, row, combo]()
                    {
                        signal_combos.removeAll(combo);
                        series_panels.remove(combo);
                        series_styles.remove(combo);
                        series_multipliers.remove(combo);
                        series_offsets.remove(combo);
                        color_buttons.remove(combo);
                        automatic_buttons.remove(combo);
                        row->deleteLater();
                        refresh_all_colors();
                    });

            refresh_all_colors();
        };

        QStringList initial_signals = preserve_view
                                    ? signal_column_names.sliced(target_graphs.size())
                                    : QStringList{"ecg1_raw", "puls_raw"};
        for (const QString &signal_name : initial_signals)
            if (preserve_view || x_combo->findText(signal_name) >= 0)
                add_signal_row(signal_name);

        add_signal_button = new QPushButton("Add signal", signals_widget);
        add_signal_button->setFixedHeight(placeholder_height);
        signals_layout->addWidget(add_signal_button);
        connect(add_signal_button, &QPushButton::clicked, &column_dialog,
                [&add_signal_row]()
                { add_signal_row(QString()); });
        form->addRow("Signals:", signals_widget);

        QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel,
                                                         Qt::Horizontal, &column_dialog);
        if (preserve_view)
            buttons->button(QDialogButtonBox::Open)->setText("Apply");
        connect(buttons, &QDialogButtonBox::accepted, &column_dialog, [&]()
                {
                    for (int i = 0; i < panel_table->rowCount(); ++i)
                    {
                        const bool logarithmic = static_cast<QComboBox *>(panel_table->cellWidget(i, 2))->currentIndex() == 1;
                        const bool fixed = static_cast<QComboBox *>(panel_table->cellWidget(i, 3))->currentIndex() == 1;
                        const double minimum = static_cast<QDoubleSpinBox *>(panel_table->cellWidget(i, 4))->value();
                        const double maximum = static_cast<QDoubleSpinBox *>(panel_table->cellWidget(i, 5))->value();
                        if (fixed && (!QCPRange::validRange(minimum, maximum) || minimum >= maximum || (logarithmic && minimum <= 0)))
                        {
                            QMessageBox::warning(&column_dialog, "Invalid Y Range",
                                QString("Panel %1 needs a minimum below its maximum. Logarithmic ranges must be positive.").arg(i + 1));
                            return;
                        }
                    }
                    column_dialog.accept();
                });
        connect(buttons, &QDialogButtonBox::rejected, &column_dialog, &QDialog::reject);
        dialog_layout->addWidget(buttons);

        if (column_dialog.exec() != QDialog::Accepted)
            return false;

        const QString selected_x_column = x_combo->currentText();
        QStringList selected_signal_names;
        std::vector<std::string> selected_signals;
        selected_signals.reserve(target_combos.size() + signal_combos.size());
        for (QComboBox *combo : target_combos)
        {
            const QString name = combo->currentText();
            selected_signal_names.append(name);
            selected_signals.push_back(name.toStdString());
        }

        for (QComboBox *combo : signal_combos)
        {
            const QString name = combo->currentText();
            selected_signal_names.append(name);
            selected_signals.push_back(name.toStdString());
        }

        std::shared_ptr<ParquetData> selected_data = ParquetReader::read(filename.toStdString(),
                                                                         selected_x_column.toStdString(),
                                                                         column_names,
                                                                         selected_signals);

        QList<PlotPanelSettings> selected_panels;
        for (int i = 0; i < panel_table->rowCount(); ++i)
        {
            PlotPanelSettings settings;
            settings.label = static_cast<QLineEdit *>(panel_table->cellWidget(i, 1))->text();
            settings.logarithmic = static_cast<QComboBox *>(panel_table->cellWidget(i, 2))->currentIndex() == 1;
            settings.automatic_range = static_cast<QComboBox *>(panel_table->cellWidget(i, 3))->currentIndex() == 0;
            settings.minimum = static_cast<QDoubleSpinBox *>(panel_table->cellWidget(i, 4))->value();
            settings.maximum = static_cast<QDoubleSpinBox *>(panel_table->cellWidget(i, 5))->value();
            settings.height = static_cast<QDoubleSpinBox *>(panel_table->cellWidget(i, 6))->value();
            selected_panels.append(settings);
        }
        auto selected_series = [&](const QList<QComboBox *> &combos)
        {
            QList<PlotSeriesSettings> result;
            for (QComboBox *combo : combos)
            {
                PlotSeriesSettings settings;
                settings.panel = series_panels[combo]->value() - 1;
                settings.style = series_styles.contains(combo) ? series_styles[combo]->currentIndex() : 0;
                settings.multiplier = series_multipliers[combo]->value();
                settings.offset = series_offsets.contains(combo) ? series_offsets[combo]->value() : 0.0;
                result.append(settings);
            }
            return result;
        };

        target_graphs.clear();
        target_graphs.resize(target_combos.size());
        signal_settings = selected_series(target_combos) + selected_series(signal_combos);
        panel_settings = selected_panels;

        const bool keep_view = preserve_view && selected_x_column == x_column_name;
        x_column_name = selected_x_column;
        signal_column_names = selected_signal_names;
        custom_plot_colors = pending_colors;
        current_data = std::move(selected_data);
        setupPlot(current_data, keep_view);

        current_file_path = filename;
        populateSignalTree();
        setWindowTitle(QFileInfo(current_file_path).fileName());
        select_columns_btn->setEnabled(true);
        showPlot();
    }
    catch (const std::exception &e)
    {
        qWarning() << "Error reading file:" << e.what();
        QMessageBox::critical(this, preserve_view ? "Select Columns" : "Open Parquet File", e.what());
    }
    return false;
}

void MainWindow::populateSignalTree()
{
    signal_tree->clear();
    signal_meas_unit.clear();
    formula_signals.clear();
    browser_files.clear();
    browser_x_variables.clear();
    browser_assignments.clear();
    js_engine.reset(nullptr);
    try
    {
        if (column_names)
        {
            auto *root = new QTreeWidgetItem(signal_tree);
            root->setText(0, "Metadata");
            std::function<void(QTreeWidgetItem *, const QString &, const QJsonValue &)> addJson =
                [&](QTreeWidgetItem *parent, const QString &key, const QJsonValue &value)
            {
                auto *item = new QTreeWidgetItem(parent);
                if (value.isObject())
                {
                    item->setText(0, key);
                    const QJsonObject object = value.toObject();
                    for (auto it = object.begin(); it != object.end(); ++it)
                        addJson(item, it.key(), it.value());
                }
                else if (value.isArray())
                {
                    item->setText(0, key);
                    const QJsonArray array = value.toArray();
                    for (qsizetype i = 0; i < array.size(); ++i)
                        addJson(item, QString("[%1]").arg(i), array.at(i));
                }
                else
                {
                    const QString text = value.isString() ? value.toString()
                                         : value.isBool() ? (value.toBool() ? "true" : "false")
                                         : value.isDouble() ? QString::number(value.toDouble(), 'g', 17)
                                                            : QString("null");
                    item->setText(0, QString("%1: %2").arg(key, text));
                    item->setToolTip(0, text);
                }
            };
            for (const auto &[key, value] : *column_names)
            {
                if (key.ends_with("]unit") && !value.empty())
                {
                    signal_meas_unit[QString::fromStdString(key.substr(1, key.size() - 6))] = QString::fromStdString(value);
                }
                const QString key_text = QString::fromStdString(key);
                const qsizetype bracket = key_text.startsWith('[') ? key_text.indexOf(']') : -1;
                QStringList parts;
                if (bracket > 1 && bracket + 1 < key_text.size())
                {
                    // "[Group|Signal]suffix" is organized by the pipe-delimited signal name.
                    parts = key_text.mid(1, bracket - 1).split('|', Qt::SkipEmptyParts);
                    parts.append(key_text.mid(bracket + 1));
                }
                else
                {
                    parts = key_text.split('/', Qt::SkipEmptyParts);
                }
                if (parts.isEmpty())
                    continue;
                QTreeWidgetItem *parent = root;
                for (qsizetype i = 0; i < parts.size() - 1; ++i)
                {
                    QTreeWidgetItem *found = nullptr;
                    for (int c = 0; c < parent->childCount() && !found; ++c)
                        if (parent->child(c)->text(0) == parts[i])
                            found = parent->child(c);
                    if (!found)
                    {
                        found = new QTreeWidgetItem(parent);
                        found->setText(0, parts[i]);
                    }
                    parent = found;
                }
                const QString name = parts.last();
                const QByteArray bytes = QByteArray::fromStdString(value);
                QJsonParseError error{};
                const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);
                if (error.error == QJsonParseError::NoError && document.isObject())
                    addJson(parent, name, document.object());
                else if (error.error == QJsonParseError::NoError && document.isArray())
                    addJson(parent, name, document.array());
                else
                    addJson(parent, name, QString::fromUtf8(bytes));
            }
        }
    }
    catch (const std::exception &e)
    {
        qWarning() << "Error reading metadata:" << e.what();
    }
    for (const std::string &column : column_names)
    {
        const QString name = QString::fromStdString(column);
        const QStringList parts = name.split('|');
        QTreeWidgetItem *parent = nullptr;
        for (int i = 0; i < parts.size(); ++i)
        {
            const bool leaf = i == parts.size() - 1;
            QTreeWidgetItem *found = nullptr;
            const int count = parent ? parent->childCount() : signal_tree->topLevelItemCount();
            for (int c = 0; c < count && !leaf; ++c)
            {
                QTreeWidgetItem *child = parent ? parent->child(c) : signal_tree->topLevelItem(c);
                if (child->text(0) == parts[i] && child->data(0, Qt::UserRole).toString().isEmpty())
                {
                    found = child;
                    break;
                }
            }
            if (!found)
            {
                found = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(signal_tree);
                found->setText(0, parts[i]);
                if (leaf)
                {
                    found->setData(0, Qt::UserRole, name);
                    found->setToolTip(0, name);
                }
            }
            parent = found;
        }
    }
}

void MainWindow::openDroppedParquetFile(const QString &filename)
{
    try
    {
        const std::string path = filename.toStdString();

        column_names.clear();
        column_names.reset();
        column_names = ParquetReader::columnNames(path);

        if (ParquetReader::hasMetadataTime(column_names))
        {
            x_column_name = QString::fromUtf8(ParquetReader::kMetadataTimeColumn);
        }
        else if (selectColumnsForFile(filename, false, "Timestamp"))
        {
            x_column_name = "Timestamp";
        }
        else
        {
            return;
        }

        QApplication::setOverrideCursor(Qt::WaitCursor);
        QScopeGuard restoreOverrideCursor(QApplication::restoreOverrideCursor);

        std::shared_ptr<ParquetData> data = ParquetReader::read(path, x_column_name.toStdString(), column_names, {});

        target_graphs.clear();
        signal_column_names.clear();
        signal_settings.clear();
        panel_settings = {PlotPanelSettings{}};
        current_data = std::move(data);
        setupPlot(current_data, false);

        current_file_path = filename;
        populateSignalTree();
        setWindowTitle(QFileInfo(current_file_path).fileName());
        select_columns_btn->setEnabled(true);
        showPlot();
    }
    catch (const std::exception &e)
    {
        QMessageBox::critical(this, "Open Parquet File", e.what());
    }
}

void MainWindow::openDroppedFormulaFile(const QString& path)
{
    if (js_engine.isNull())
        js_engine.reset(new QJSEngine);

    QJSValue value = js_engine->importModule(path);
    if (value.isError())
    {
        QString error_message = QString("Error loading formula module:\n%1\nFile: %2\nLine: %3")
            .arg(value.property("message").toString())
            .arg(value.property("fileName").toString())
            .arg(value.property("lineNumber").toInt());
        QMessageBox::critical(this, "Load Formula module", error_message);
        return;
    }

    for (int i = signal_tree->topLevelItemCount(); i--; )
        if (signal_tree->topLevelItem(i)->data(0, kFormulaFileRole).toString() == path)
            delete signal_tree->takeTopLevelItem(i);

    auto *const root = new QTreeWidgetItem(signal_tree);
    root->setText(0, path);
    root->setData(0, kFormulaFileRole, path);
    QJSValueIterator it(value);
    while (it.next())
    {
        QString name = it.name();
        value = it.value();
        const QString signal_name = path + '|' + name;
        formula_signals.insert(signal_name, value);
        if (value.isArray() || value.isNumber() || value.isCallable())
        {
            auto *const item = new QTreeWidgetItem(root);
            item->setData(0, Qt::UserRole, signal_name);
            item->setToolTip(0, signal_name);
            item->setText(0, name);
            item->setFlags(item->flags() | Qt::ItemNeverHasChildren);
        }
    }
    root->setExpanded(true);
}

namespace
{
// Returns the extent of the first <script> section of a .browser file.
QPair<qsizetype, qsizetype> firstScriptSection(const QByteArray &content)
{
    if (!content.startsWith("<script"))
        return {-1, -1};
    const qsizetype begin = content.indexOf('>', 7);
    const qsizetype end = content.indexOf("</script>", begin);
    if (begin < 0 || end < 0)
        return {-1, -1};
    return {begin + 1, end};
}

QByteArray toJsonArray(const std::vector<double> &values)
{
    QList<QByteArray> items;
    items.reserve(static_cast<qsizetype>(values.size()));
    for (double value : values)
        items.append(std::isfinite(value) ? QByteArray::number(value, 'g', 17) : QByteArray("null"));
    return '[' + items.join(',') + ']';
}

// Expands <!--#include file="..." --> and <!--#include virtual="..." --> directives,
// resolving the given locations relative to the including file.
void expandServerSideIncludes(QIODevice *socket, const QByteArray &content, const QString &including_path, int depth)
{
    static const srell::regex pattern(R"re(<!--#include\s+(?:file|virtual)\s*=\s*"([^"]*)"\s*-->)re");
    qsizetype last = 0;
    srell::match_results<const char *> matches;
    for (srell::regex::contiguous_container_view view(content.constData(), content.size());
        pattern.search(view, matches);
        view = srell::regex::contiguous_container_view(matches[0].second, view.data() + view.size() - matches[0].second))
    {
        socket->write(content.constData() + last, matches[0].first - view.data() - last);
        QUrl url;
        url.setPath(QString::fromStdString(matches[1].str()), QUrl::StrictMode);
        const QString path = QFileInfo(including_path).dir().filePath(url.path());
        QFile file(path);
        if (depth >= 16)
            socket->write(QString("<!-- include nesting too deep: %1 -->").arg(path).toUtf8());
        else if (!file.open(QIODevice::ReadOnly))
            socket->write(QString("<!-- include failed: %1 (%2) -->").arg(path, file.errorString()).toUtf8());
        else
            expandServerSideIncludes(socket, file.readAll(), path, depth + 1);
        last = matches[0].second - content.constData();
    }
    socket->write(content.constData() + last, content.size() - last);
}
}

void MainWindow::openDroppedBrowserFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        QMessageBox::critical(this, "Load Browser file", file.errorString());
        return;
    }
    const QByteArray content = file.readAll();
    QList<QByteArray> y_variables;
    const auto [begin, end] = firstScriptSection(content);
    if (begin < end)
    {
        static const srell::regex pattern(R"re(\bvar\s+(\w+)\s*=\s*\[\s*"([xy])"\s*\]\s*;)re");
        QByteArray x_variable;
        srell::match_results<const char *> matches;
        for (srell::regex::contiguous_container_view view(content.constData() + begin, end - begin);
            pattern.search(view, matches);
            view = srell::regex::contiguous_container_view(matches[0].second, view.data() + view.size() - matches[0].second))
        {
            const std::string name = matches[1].str();
            if (matches[2] == "x")
                x_variable = QByteArray::fromStdString(name);
            else
                y_variables.append(QByteArray::fromStdString(name));
        }
        browser_x_variables.insert(path, x_variable);
    }
    browser_files.insert(path, content);
    browser_assignments.remove(path);

    for (int i = signal_tree->topLevelItemCount(); i--; )
        if (signal_tree->topLevelItem(i)->data(0, kBrowserFileRole).toString() == path)
            delete signal_tree->takeTopLevelItem(i);

    auto *const root = new QTreeWidgetItem(signal_tree);
    root->setText(0, path);
    root->setData(0, kBrowserFileRole, path);
    root->setToolTip(0, "Double-click to show in the web browser.");
    for (const QByteArray &name : y_variables)
    {
        auto *const item = new QTreeWidgetItem(root);
        item->setText(0, name);
        item->setData(0, kBrowserFileRole, path);
        item->setData(0, kBrowserVariableRole, name);
        item->setFlags((item->flags() | Qt::ItemNeverHasChildren) & ~Qt::ItemIsDragEnabled);
    }
    root->setExpanded(true);
}

void MainWindow::assignBrowserVariable(const QString &path, const QString &variable, int signal_index)
{
    if (!current_data || !browser_files.contains(path) || signal_index < 0 ||
        signal_index >= static_cast<int>(current_data->signal_values.size()))
        return;
    QByteArray &content = browser_files[path];
    browser_assignments[path].insert(variable, signal_column_names.value(signal_index));
    // Pages built on parquetplot-lib.snippet fetch their data via the WebSocket, as named in the URL query.
    if (content.contains("parquetplot-lib.snippet"))
        return;
    const auto replace = [&content](const QString &name, const QByteArray &value)
    {
        const auto [begin, end] = firstScriptSection(content);
        if (begin < 0 || name.isEmpty())
            return;
        srell::regex pattern(R"re(\bvar\s+)re" + name.toStdString() + R"re(\s*=\s*)re");
        srell::match_results<const char *> matches;
        srell::regex::contiguous_container_view view(content.constData() + begin, end - begin);
        if (!pattern.search(view, matches))
            return;
        const qsizetype value_start = matches[0].second - content.data();
        const qsizetype value_end = content.indexOf(';', value_start);
        if (value_end < 0 || value_end > end)
            return;
        content.replace(value_start, value_end - value_start, value);
    };
    replace(variable, toJsonArray(current_data->signal_values[signal_index]));
    replace(browser_x_variables.value(path), toJsonArray(current_data->raw_idx));
}

// Describes the assigned signals, x-axis and cursor range for the page as a global `parquetplot` object.
void MainWindow::writeBrowserContextScript(QIODevice *socket, const QString &path) const
{
    QJsonObject signals_object;
    const QMap<QString, QString> assignments = browser_assignments.value(path);
    for (auto it = assignments.begin(); it != assignments.end(); ++it)
    {
        QJsonObject signal;
        signal["name"] = it.value();
        const QString unit = signal_meas_unit.value(it.value());
        signal["unit"] = unit.isEmpty() ? QJsonValue() : QJsonValue(unit);
        signals_object[it.key()] = signal;
    }
    QJsonObject context;
    context["file"] = QFileInfo(current_file_path).fileName();
    context["xColumn"] = x_column_name;
    context["xIsTimestamp"] = assumeTimestampXColumn(x_column_name);
    context["xVariable"] = browser_x_variables.value(path).data();
    context["signals"] = signals_object;
    if (cursors_valid)
        context["cursors"] = QJsonArray{std::min(cursor_x[0], cursor_x[1]), std::max(cursor_x[0], cursor_x[1])};
    else
        context["cursors"] = QJsonValue();
    // Neither is known from the recordings; pages ask the user if null.
    context["nominalFrequency"] = QJsonValue();
    socket->write("<script>\nvar parquetplot = ");
    socket->write(QJsonDocument(context).toJson(QJsonDocument::Compact));
    socket->write(";\n</script>\n");
}

void MainWindow::serveBrowserFile(QIODevice *socket, const QString &path, const QByteArray &request)
{
    socket->write("HTTP/1.0 200 OK\r\n"
                  "Content-Type: text/html; charset=utf-8\r\n");
    QTextStream(socket) << "Set-Cookie: token=" << browser_token << "; Path=/; SameSite=Strict; HttpOnly\r\n";
    QSet<int> ports;
    QWidget *ancestor = this;
    do
    {
        ancestor = ancestor->parentWidget();
    } while (ancestor && !qobject_cast<QMdiArea *>(ancestor));
    if (ancestor)
    {
        for (auto sibling : ancestor->findChildren<MainWindow *>())
        {
            const QString cookie = sibling->cookie();
            if (cookie.endsWith("=")) // no file loaded yet
                continue;
            ports.insert(cookie.section('=', 0, 0).toInt());
            QTextStream(socket) << "Set-Cookie: " << cookie << "\r\n";
        }
    }
    // Expire any leftover cookies for windows which have disappeared.
    // See https://stackoverflow.com/a/15804874 on how to expire cookies in JavaScript.
    srell::match_results<const char*> matches;
    static const srell::regex pattern(R"re(^Cookie:.*$)re", srell::regex::icase | srell::regex::multiline);
    if (srell::regex::contiguous_container_view view(request.constData(), request.size()); pattern.search(view, matches))
    {
        view = srell::regex::contiguous_container_view(matches[0].first, matches[0].second - matches[0].first);
        static const srell::regex pattern(R"re(\b(\d+)=)re");
        while (pattern.search(view, matches))
        {
            const int match = atoi(matches[1].first);
            if (!ports.contains(match))
            {
                QTextStream(socket) << "Set-Cookie: " << match << "=;expires=Thu, 01 Jan 1970 00:00:00 GMT\r\n";
            }
            view = srell::regex::contiguous_container_view(matches[0].second, view.data() + view.size() - matches[0].second);
        }
    }
    socket->write("\r\n<!DOCTYPE html>\r\n");
    writeBrowserContextScript(socket, path);
    expandServerSideIncludes(socket, browser_files.value(path), path, 0);
}

void MainWindow::startSignalSocketServer()
{
    signal_socket_server = new QWebSocketServer("ParquetPlot", QWebSocketServer::NonSecureMode, this);
    connect(signal_socket_server, &QWebSocketServer::newConnection, this, [this]
    {
        while (QWebSocket *socket = signal_socket_server->nextPendingConnection())
        {
            // Only pages served by ParquetPlot itself may read signal data.
            const QUrl origin(socket->origin());
            if (!origin.isEmpty() && origin.host() != "localhost" && origin.host() != "127.0.0.1")
            {
                socket->close(QWebSocketProtocol::CloseCodePolicyViolated);
                socket->deleteLater();
                continue;
            }
            connect(socket, &QWebSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QWebSocket::textMessageReceived, this,
                    [this, socket](const QString &message) { handleSignalSocketMessage(socket, message); });
        }
    });
    // Upgrade requests arriving at the HTTP port are handed over via handleConnection().
    browser_server = new QTcpServer(this);
    connect(browser_server, &QTcpServer::newConnection, this, [this]
    {
        while (QTcpSocket *socket = browser_server->nextPendingConnection())
        {
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            // Answer once the request header is complete; the file carries its own response header.
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket]
            {
                // Peek so a WebSocket handshake stays buffered for QWebSocketServer.
                const qint64 bytesAvailable = socket->bytesAvailable();
                const QByteArray request = socket->peek(bytesAvailable);
                if (!request.contains("\r\n\r\n"))
                    return;
                srell::regex::contiguous_container_view view(request.constData(), request.size());
                srell::match_results<const char *> matches;
                static const srell::regex upgrade(R"re(\r\nUpgrade:\s*websocket\s*\r\n)re", srell::regex::icase);
                if (upgrade.search(view, matches))
                {
                    static const srell::regex token("^Cookie:.*\\btoken=" + browser_token.toStdString() + "\\b.*$",
                                                    srell::regex::icase | srell::regex::multiline);
                    if (token.search(view, matches))
                    {
                        socket->disconnect(this);
                        socket->disconnect(socket);
                        signal_socket_server->handleConnection(socket);
                    }
                    else
                    {
                        socket->write("HTTP/1.1 403 Forbidden\r\n"
                                      "Content-Type: text/plain\r\n"
                                      "Content-Length: 9\r\n\r\nForbidden");
                        socket->disconnectFromHost();
                    }
                    return;
                }
                socket->skip(bytesAvailable);
                static const srell::regex pattern(R"re(^GET\s+/(\S*)\s+)re");
                QUrl url;
                if (pattern.search(view, matches))
                {
                    // Drop the query (variable assignments, evaluated by the page script).
                    const QString target = QString::fromStdString(matches[1].str());
                    url.setPath(target.section('?', 0, 0), QUrl::StrictMode);
                }
                const QString path = url.path();
                if (path == "favicon.ico")
                {
                    QFile file(":/resources/io.github.selimct.ParquetPlot.svg");
                    file.open(QIODevice::ReadOnly);
                    QByteArray blob = file.readAll();
                    blob.prepend("HTTP/1.1 200 OK\r\n"
                                 "Content-Type: image/svg+xml\r\n"
                                 "Content-Length: " + QByteArray::number(blob.size()) + "\r\n\r\n");
                    socket->write(blob);
                }
                else if (browser_files.contains(path))
                {
                    serveBrowserFile(socket, path, request);
                }
                else
                {
                    socket->write("HTTP/1.1 404 Not Found\r\n"
                                  "Content-Type: text/plain\r\n"
                                  "Content-Length: 9\r\n\r\nNot Found");
                }
                socket->disconnectFromHost();
            });
        }
    });
    browser_server->listen(QHostAddress::LocalHost);
}

// Requests are JSON text messages carrying an "id" echoed in the reply:
//   {"id":1,"cmd":"list"[,"signals":["<name>",...]]} -> {"id":1,"type":"list","file":...,"xColumn":...,"xIsTimestamp":...,
//                              "signals":{"<name>":{"unit":...|null,"plotted":bool},...}} (only the named ones if given)
//   {"id":2,"cmd":"get","signal":"<name>","arrayType":"Float64Array"}
//       -> {"id":2,"type":"data","signal":...,"arrayType":...,"length":n} followed by one binary
//          message holding n little-endian elements of the requested type.
//   Errors are answered with {"id":...,"type":"error","message":...}.
void MainWindow::handleSignalSocketMessage(QWebSocket *socket, const QString &message)
{
    const QJsonObject request = QJsonDocument::fromJson(message.toUtf8()).object();
    QJsonObject reply;
    reply["id"] = request.value("id");
    const auto fail = [&](const QString &text)
    {
        reply["type"] = "error";
        reply["message"] = text;
        socket->sendTextMessage(QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
    };
    if (current_file_path.isEmpty())
        return fail("No .parquet file is loaded.");
    const QString cmd = request.value("cmd").toString();
    if (cmd == "list")
    {
        // Optional "signals":[names] restricts the reply to those columns.
        const QJsonValue filter = request.value("signals");
        QSet<QString> wanted;
        for (const QJsonValue &value : filter.toArray())
            wanted.insert(value.toString());
        QJsonObject signal_list;
        try
        {
            for (const std::string &column : column_names)
            {
                const QString name = QString::fromStdString(column);
                if (filter.isArray() && !wanted.contains(name))
                    continue;
                QJsonObject info;
                const QString unit = signal_meas_unit.value(name);
                info["unit"] = unit.isEmpty() ? QJsonValue() : QJsonValue(unit);
                info["plotted"] = signal_column_names.contains(name);
                signal_list[name] = info;
            }
        }
        catch (const std::exception &e)
        {
            return fail(QString::fromUtf8(e.what()));
        }
        reply["type"] = "list";
        reply["file"] = QFileInfo(current_file_path).fileName();
        reply["xColumn"] = x_column_name;
        reply["xIsTimestamp"] = assumeTimestampXColumn(x_column_name);
        reply["signals"] = signal_list;
        socket->sendTextMessage(QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
        return;
    }
    if (cmd != "get")
        return fail("Unknown command: " + cmd);

    const QString name = request.value("signal").toString();
    const QString array_type = request.value("arrayType").toString("Float64Array");
    std::vector<double> values;
    if (name == x_column_name && current_data)
        values = current_data->raw_idx;
    else if (const qsizetype index = signal_column_names.indexOf(name);
             index >= 0 && current_data && index < static_cast<qsizetype>(current_data->signal_values.size()))
        values = current_data->signal_values[index];
    else
    {
        try
        {
            values = ParquetReader::read(current_file_path.toStdString(), x_column_name.toStdString(),
                                         column_names, {name.toStdString()})->signal_values.front();
        }
        catch (const std::exception &e)
        {
            return fail(QString::fromUtf8(e.what()));
        }
    }

    QByteArray blob;
    const auto convert = [&]<typename T>()
    {
        blob.resize(static_cast<qsizetype>(values.size() * sizeof(T)));
        T *out = reinterpret_cast<T *>(blob.data());
        for (size_t i = 0; i < values.size(); ++i)
        {
            const double v = values[i];
            if constexpr (std::is_floating_point_v<T>)
                out[i] = static_cast<T>(v);
            else if (std::isnan(v))
                out[i] = 0;
            else if (v >= static_cast<double>(std::numeric_limits<T>::max()))
                out[i] = std::numeric_limits<T>::max();
            else if (v <= static_cast<double>(std::numeric_limits<T>::lowest()))
                out[i] = std::numeric_limits<T>::lowest();
            else
                out[i] = static_cast<T>(v);
        }
    };
    if (array_type == "Int8Array") convert.operator()<qint8>();
    else if (array_type == "Uint8Array") convert.operator()<quint8>();
    else if (array_type == "Int16Array") convert.operator()<qint16>();
    else if (array_type == "Uint16Array") convert.operator()<quint16>();
    else if (array_type == "Int32Array") convert.operator()<qint32>();
    else if (array_type == "Uint32Array") convert.operator()<quint32>();
    else if (array_type == "BigInt64Array") convert.operator()<qint64>();
    else if (array_type == "BigUint64Array") convert.operator()<quint64>();
    else if (array_type == "Float32Array") convert.operator()<float>();
    else if (array_type == "Float64Array") convert.operator()<double>();
    else return fail("Unsupported array type: " + array_type);

    reply["type"] = "data";
    reply["signal"] = name;
    reply["arrayType"] = array_type;
    reply["length"] = static_cast<qint64>(values.size());
    socket->sendTextMessage(QString::fromUtf8(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
    socket->sendBinaryMessage(blob);
    // Push the reply out now rather than when the event loop is next idle, so clients see progress.
    socket->flush();
}

void MainWindow::serveBrowserFile(const QString &path)
{
    QUrlQuery query;
    const QMap<QString, QString> assignments = browser_assignments.value(path);
    for (auto it = assignments.begin(); it != assignments.end(); ++it)
        query.addQueryItem(QString::fromUtf8(QUrl::toPercentEncoding(it.key())),
                           QString::fromUtf8(QUrl::toPercentEncoding(it.value())));
    QString target = QString("http://localhost:%1/%2").arg(browser_server->serverPort()).arg(path);
    if (!query.isEmpty())
        target += '?' + query.toString(QUrl::FullyEncoded);
    QDesktopServices::openUrl(QUrl(target));
}

QString MainWindow::cookie()
{
    return QString("%1=%2").arg(browser_server->serverPort()).arg(QFileInfo(current_file_path).fileName());
}

std::vector<double> MainWindow::evaluateFormulaSignal(const QString &name, size_t row_count)
{
    std::vector<double> values(row_count, std::numeric_limits<double>::quiet_NaN());
    QJSValue result = formula_signals.value(name);
    if (result.isCallable())
        result = result.call();
    if (result.isError())
    {
        throw std::runtime_error(QString("Error evaluating %1:\n%2\nLine: %3")
                                     .arg(name, result.property("message").toString())
                                     .arg(result.property("lineNumber").toInt())
                                     .toStdString());
    }
    const QString unit_name = name.section('|', 0, 0) + "|unit";
    if (formula_signals.contains(unit_name))
    {
        QJSValue object = formula_signals.value(unit_name);
        QJSValue unit = object.property(name.section('|', -1));
        if (unit.isCallable())
            unit = unit.callWithInstance(object);
        if (unit.isError())
        {
            throw std::runtime_error(QString("Error evaluating %1:\n%2\nLine: %3")
                                         .arg(unit_name, unit.property("message").toString())
                                         .arg(unit.property("lineNumber").toInt())
                                         .toStdString());
        }
        signal_meas_unit[name] = unit.toString();
    }
    if (result.isArray())
    {
        const size_t length = result.property("length").toUInt();
        for (size_t i = 0; i < length && i < row_count; ++i)
            values[i] = result.property(static_cast<quint32>(i)).toNumber();
    }
    else if (result.isNumber())
    {
        std::fill(values.begin(), values.end(), result.toNumber());
    }
    else
    {
        throw std::runtime_error(QString("%1 does not yield an array or a number").arg(name).toStdString());
    }
    return values;
}

QCPPlottableLegendItem *MainWindow::itemAt(QPoint pos) const
{
    for (QCPLegend *legend : panel_legends)
    {
        if (!legend->visible() || !legend->outerRect().contains(pos))
            continue;
        for (int i = 0; i < legend->itemCount(); ++i)
        {
            auto *item = qobject_cast<QCPPlottableLegendItem *>(legend->item(i));
            if (!item || !item->outerRect().contains(pos))
                continue;
            return item;
        }
    }
    return nullptr;
}

int MainWindow::indexOfPlottable(QCPAbstractPlottable *plottable) const
{
    if (current_data && plottable)
    {
        const int signal_count = static_cast<int>(current_data->signal_values.size());
        for (int g = 0; g < signal_count && g < plot->graphCount(); ++g)
            if (plot->graph(g) == plottable)
                return g;
    }
    return -1;
}

void MainWindow::moveSignalToPanel(int signal_index, int panel)
{
    if (signal_index < 0 || signal_index >= static_cast<int>(signal_column_names.size()))
        return;
    signal_settings.resize(signal_column_names.size());
    if (panel < 0)
    {
        PlotPanelSettings settings;
        settings.label = signal_column_names[signal_index].section('|', -1);
        panel_settings.append(settings);
        panel = static_cast<int>(panel_settings.size()) - 1;
    }
    if (signal_settings[signal_index].panel == panel)
        return;
    signal_settings[signal_index].panel = panel;
    setupPlot(current_data, true);
}

void MainWindow::removeSignalFromPlot(int signal_index)
{
    if (!current_data || signal_index < 0 ||
        signal_index >= static_cast<int>(current_data->signal_values.size()))
        return;
    current_data->signal_values.erase(current_data->signal_values.begin() + signal_index);
    if (signal_index < signal_column_names.size())
        signal_column_names.removeAt(signal_index);
    if (signal_index < signal_settings.size())
        signal_settings.removeAt(signal_index);
    setupPlot(current_data, true);
}

void MainWindow::addSignalsToPlot(const QStringList &names, int panel)
{
    const bool new_panel = panel < 0;
    if (new_panel)
        panel = static_cast<int>(panel_settings.size());
    QStringList new_signals = signal_column_names;
    const qsizetype previous_signal_count = signal_column_names.size();
    QList<PlotSeriesSettings> new_settings = signal_settings;
    new_settings.resize(new_signals.size());
    for (const QString &name : names)
    {
        if (new_signals.contains(name))
            continue;
        new_signals.append(name);
        PlotSeriesSettings settings;
        settings.panel = panel;
        new_settings.append(settings);
    }
    if (new_signals.size() == signal_column_names.size())
        return;

    try
    {
        std::vector<std::string> signal_names;
        for (const QString &name : new_signals)
            if (!formula_signals.contains(name))
                signal_names.push_back(name.toStdString());
        std::shared_ptr<ParquetData> data = ParquetReader::read(current_file_path.toStdString(),
                                                                x_column_name.toStdString(),
                                                                column_names, signal_names);
        if (!formula_signals.isEmpty())
        {
            // Interleave formula results with the columns read from the file.
            std::vector<std::vector<double>> read_values = std::move(data->signal_values);
            data->signal_values.clear();
            size_t next_read = 0;
            for (const QString &name : new_signals)
            {
                if (formula_signals.contains(name))
                    data->signal_values.push_back(evaluateFormulaSignal(name, data->raw_idx.size()));
                else
                    data->signal_values.push_back(std::move(read_values[next_read++]));
            }
        }
        signal_column_names = new_signals;
        signal_settings = new_settings;
        const QString label = names.size() == 1 ? names.first().section('|', -1) : QString("Values");
        if (new_panel)
        {
            PlotPanelSettings settings;
            settings.label = label;
            panel_settings.append(settings);
        }
        else if (panel < panel_settings.size() &&
                 std::none_of(signal_settings.begin(), signal_settings.begin() + previous_signal_count,
                              [panel](const PlotSeriesSettings &s) { return s.panel == panel; }))
        {
            panel_settings[panel].label = label;
        }
        current_data = std::move(data);
        setupPlot(current_data, previous_signal_count != 0);
    }
    catch (const std::exception &e)
    {
        QMessageBox::critical(this, "Add Signals", e.what());
    }
}

void MainWindow::synchronizeXRange(double lower, double upper)
{
    if (synchronizing_x)
        return;
    synchronizing_x = true;
    for (QCPAxisRect *rect : panel_rects)
        rect->axis(QCPAxis::atBottom)->setRange(lower, upper);
    synchronizing_x = false;
    updateMarkerLabelPositions();
}

QCPAxisRect *MainWindow::panelAt(QPoint position) const
{
    for (QCPAxisRect *rect : panel_rects)
        if (rect->rect().contains(position))
            return rect;
    return nullptr;
}

QCPAxis *MainWindow::activeYAxis() const
{
    return active_panel ? active_panel->axis(QCPAxis::atLeft) : plot->yAxis;
}

void MainWindow::setupPanels()
{
    active_panel = panel_rects.first();
    while (panel_rects.size() > 1)
    {
        QCPAxisRect *rect = panel_rects.takeLast();
        panel_legends.removeLast();
        plot->plotLayout()->remove(rect);
    }
    plot->plotLayout()->simplify();
    for (int i = 0; i < panel_settings.size(); ++i)
    {
        if (i > 0)
        {
            auto *rect = new QCPAxisRect(plot);
            plot->plotLayout()->addElement(i, 0, rect);
            panel_rects.append(rect);
            auto *legend = new QCPLegend;
            rect->insetLayout()->addElement(legend, Qt::AlignTop | Qt::AlignRight);
            panel_legends.append(legend);
            connect(rect->axis(QCPAxis::atBottom), QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
                    this, [this](const QCPRange &range) { synchronizeXRange(range.lower, range.upper); });
            connect(rect->axis(QCPAxis::atLeft), QOverload<const QCPRange &>::of(&QCPAxis::rangeChanged),
                    this, [this](const QCPRange &) { updateMarkerLabelPositions(); });
        }
        QCPAxisRect *rect = panel_rects[i];
        const PlotPanelSettings &settings = panel_settings[i];
        rect->insetLayout()->setMargins(QMargins(0, 0, 0, 0));
        rect->setMarginGroup(QCP::msLeft | QCP::msRight, panel_margin_group);
        rect->setMinimumSize(0, 130);
        rect->setRangeZoomAxes(rect->axis(QCPAxis::atBottom), rect->axis(QCPAxis::atLeft));
        QCPAxis *x_axis = rect->axis(QCPAxis::atBottom);
        x_axis->setTickLabels(i == panel_settings.size() - 1);
        x_axis->setLabel(i == panel_settings.size() - 1 ? x_column_name : QString());
        if (assumeTimestampXColumn(x_column_name))
            x_axis->setTicker(QSharedPointer<IsoMicrosecondTicker>::create());
        else
            x_axis->setTicker(QSharedPointer<QCPAxisTicker>::create());
        QCPAxis *y_axis = rect->axis(QCPAxis::atLeft);
        y_axis->setScaleType(settings.logarithmic ? QCPAxis::stLogarithmic : QCPAxis::stLinear);
        if (settings.logarithmic)
            y_axis->setTicker(QSharedPointer<QCPAxisTickerLog>::create());
        else
            y_axis->setTicker(QSharedPointer<QCPAxisTicker>::create());
        y_axis->setRange(settings.logarithmic ? 0.1 : 0.0, settings.logarithmic ? 10.0 : 1.0);
        panel_legends[i]->setVisible(false);
        panel_legends[i]->setLayer(QStringLiteral("legend"));
        panel_legends[i]->setFont(QFont(font().family(), 9));
        panel_legends[i]->setBorderPen(QPen(Qt::black));
        panel_legends[i]->setBrush(QBrush(QColor(255, 255, 255, 200)));
        plot->plotLayout()->setRowStretchFactor(i, settings.height);
    }
    plot->setMinimumHeight(std::max(210, 180 * static_cast<int>(panel_settings.size())));
}

void MainWindow::fitPanelRanges()
{
    if (current_data)
    {
        double lower = std::numeric_limits<double>::infinity();
        double upper = -std::numeric_limits<double>::infinity();
        for (double x : current_data->raw_idx)
        {
            if (std::isfinite(x))
            {
                lower = std::min(lower, x);
                upper = std::max(upper, x);
            }
        }
        if (lower == upper && std::isfinite(lower))
        {
            const double padding = std::max(0.5, std::abs(lower) * 0.01);
            lower -= padding;
            upper += padding;
        }
        if (QCPRange::validRange(lower, upper))
            synchronizeXRange(lower, upper);
    }
    for (int i = 0; i < panel_rects.size(); ++i)
    {
        for (QCPAxis *axis : panel_rects[i]->axes())
        {
            for (QCPGraph *graph : panel_rects[i]->graphs())
                if (graph->valueAxis() == axis && !isTargetGraph(graph))
                    axis = nullptr;
            if (axis && axis->axisType() == QCPAxis::atLeft)
            {
                if (panel_rects[i]->axisCount(QCPAxis::atLeft) > 1)
                {
                    panel_rects[i]->removeAxis(axis);
                }
                else
                {
                    axis->setLabel(QString());
                    axis->setTickLabels(false);
                }
            }
        }
        const PlotPanelSettings &settings = panel_settings[i];
        for (int j = 0, n = panel_rects[i]->axisCount(QCPAxis::atLeft); j < n; ++j)
        {
            QCPAxis *axis = panel_rects[i]->axis(QCPAxis::atLeft, j);
            if (settings.automatic_range)
                axis->rescale();
            else
                axis->setRange(settings.minimum, settings.maximum);
        }
    }
}

void MainWindow::setupPlot(const std::shared_ptr<ParquetData> &data, bool preserve_view)
{
    const QCPRange previous_x = plot->xAxis->range();
    markers.clear();
    next_marker_id = 0;
    selected_marker_id = -1;
    dragging = false;
    view_dragging = false;
    view_drag_active = false;
    clearSelectionRect();
    plot->clearPlottables();
    plot->clearItems();
    zoom_history.clear();
    undo_btn->setEnabled(false);
    setupPanels();

    target_graphs.assign(target_graphs.size(), nullptr);
    updateTargetPlot();

    QVector<double> x(data->raw_idx.begin(), data->raw_idx.end());
    for (int i = static_cast<int>(target_graphs.size()); i < static_cast<int>(data->signal_values.size()); ++i)
    {
        const PlotSeriesSettings settings = signal_settings.value(i);
        const int panel = std::clamp(settings.panel, 0, static_cast<int>(panel_rects.size()) - 1);
        const std::vector<double> &signal = data->signal_values[i];
        QVector<double> y;
        y.reserve(signal.size());
        for (double value : signal)
            y.append(value * settings.multiplier + settings.offset);

        QCPAxis *y_axis = panel_rects[panel]->axis(QCPAxis::atLeft);
        if (const auto &assoc = signal_meas_unit.find(signal_column_names[i]); assoc != signal_meas_unit.end())
        {
            if (i > static_cast<int>(target_graphs.size()))
            {
                y_axis = nullptr;
                for (int j = 0, n = panel_rects[panel]->axisCount(QCPAxis::atLeft); j < n; ++j)
                {
                    QCPAxis* axis = panel_rects[panel]->axis(QCPAxis::atLeft, j);
                    if (axis->label() == assoc.value())
                    {
                        y_axis = axis;
                        break;
                    }
                }
            }
            if (y_axis == nullptr)
                y_axis = panel_rects[panel]->addAxis(QCPAxis::atLeft);
            y_axis->setLabel(assoc.value());
        }
        y_axis->setTickLabels(true);

        QCPGraph *graph = plot->addGraph(panel_rects[panel]->axis(QCPAxis::atBottom), y_axis);
        graph->setData(x, y);
        graph->setName(signal_column_names.value(i, QString("Signal %1").arg(i + 1)));
        graph->setLineStyle(settings.style == 2 ? QCPGraph::lsNone :
                            settings.style == 1 ? QCPGraph::lsStepLeft : QCPGraph::lsLine);
        graph->setScatterStyle(settings.style == 2 ? QCPScatterStyle(QCPScatterStyle::ssDisc, 4) : QCPScatterStyle());
        graph->setPen(QPen(plotColor(i), 1));
        graph->addToLegend(panel_legends[panel]);
        panel_legends[panel]->setVisible(true);
    }
    if (!preserve_view || data->signal_values.empty())
        cursors_valid = false;
    if (!cursors_valid && data->signal_values.size() > static_cast<size_t>(target_graphs.size()) && !data->raw_idx.empty())
    {
        if (const size_t count = std::min(data->raw_idx.size(), data->signal_values.front().size()))
        {
            cursor_x[0] = data->raw_idx[0];
            cursor_x[1] = data->raw_idx[count - 1];
            cursors_valid = true;
        }
    }
    dragging_cursor = -1;
    createCursorItems();
    updateSignalTable();
    fitPanelRanges();
    if (preserve_view)
        synchronizeXRange(previous_x.lower, previous_x.upper);
    plot->replot();
}

QString MainWindow::formatXValue(double x) const
{
    if (assumeTimestampXColumn(x_column_name))
        return isoFromMicroseconds(x);
    return QString::number(x, 'g', 15);
}

size_t MainWindow::sampleIndexAt(double x) const
{
    const std::vector<double> &xs = current_data->raw_idx;
    if (xs.empty())
        return 0;
    if (std::is_sorted(xs.begin(), xs.end()))
    {
        auto it = std::lower_bound(xs.begin(), xs.end(), x);
        if (it == xs.end())
            return xs.size() - 1;
        size_t index = static_cast<size_t>(it - xs.begin());
        if (index > 0 && std::abs(xs[index - 1] - x) <= std::abs(xs[index] - x))
            --index;
        return index;
    }
    size_t best = 0;
    for (size_t i = 1; i < xs.size(); ++i)
        if (std::abs(xs[i] - x) < std::abs(xs[best] - x))
            best = i;
    return best;
}

void MainWindow::createCursorItems()
{
    for (int c = 0; c < 2; ++c)
    {
        cursor_lines[c].clear();
        cursor_labels[c] = nullptr;
    }
    if (!cursors_valid)
        return;
    const QPen pen(Qt::red, 1.5);
    for (int c = 0; c < 2; ++c)
    {
        for (QCPAxisRect *rect : panel_rects)
        {
            auto *line = new QCPItemLine(plot);
            line->setClipAxisRect(rect);
            line->setPen(pen);
            line->setSelectable(false);
            for (QCPItemPosition *position : {line->start, line->end})
            {
                position->setAxisRect(rect);
                position->setAxes(rect->axis(QCPAxis::atBottom), rect->axis(QCPAxis::atLeft));
                position->setTypeX(QCPItemPosition::ptPlotCoords);
                position->setTypeY(QCPItemPosition::ptAxisRectRatio);
            }
            cursor_lines[c].append(line);
        }
        QCPAxisRect *top = panel_rects.first();
        auto *label = new QCPItemText(plot);
        label->setClipAxisRect(top);
        label->setText(QString("Marker %1").arg(c + 1));
        label->setColor(Qt::red);
        label->setSelectable(false);
        label->setPositionAlignment((c == 0 ? Qt::AlignLeft : Qt::AlignRight) | Qt::AlignTop);
        label->setPadding(QMargins(3, 0, 3, 0));
        label->position->setAxisRect(top);
        label->position->setAxes(top->axis(QCPAxis::atBottom), top->axis(QCPAxis::atLeft));
        label->position->setTypeX(QCPItemPosition::ptPlotCoords);
        label->position->setTypeY(QCPItemPosition::ptAxisRectRatio);
        cursor_labels[c] = label;
    }
    updateCursorItems();
}

void MainWindow::updateCursorItems()
{
    for (int c = 0; c < 2; ++c)
    {
        for (QCPItemLine *line : cursor_lines[c])
        {
            line->start->setCoords(cursor_x[c], 0.0);
            line->end->setCoords(cursor_x[c], 1.0);
        }
        if (cursor_labels[c])
            cursor_labels[c]->position->setCoords(cursor_x[c], 0.0);
    }
}

int MainWindow::cursorAt(QPoint pos) const
{
    if (!cursors_valid)
        return -1;
    QCPAxisRect *rect = panelAt(pos);
    if (!rect)
        return -1;
    QCPAxis *x_axis = rect->axis(QCPAxis::atBottom);
    int best = -1;
    double best_distance = 6.0;
    for (int c = 0; c < 2; ++c)
    {
        const double distance = std::abs(x_axis->coordToPixel(cursor_x[c]) - pos.x());
        if (distance <= best_distance)
        {
            best = c;
            best_distance = distance;
        }
    }
    return best;
}

void MainWindow::updateSignalTable()
{
    signal_table->setRowCount(0);
    if (!current_data)
        return;
    const std::vector<double> &x = current_data->raw_idx;
    const int signal_count = static_cast<int>(current_data->signal_values.size());
    signal_table->setRowCount(signal_count);
    for (int i = 0; i < signal_count; ++i)
    {
        const std::vector<double> &values = current_data->signal_values[i];
        const size_t count = std::min(values.size(), x.size());
        const PlotSeriesSettings settings = signal_settings.value(i);
        auto scaled = [&](double v) { return v * settings.multiplier + settings.offset; };
        auto number = [](double v) { return QString::number(v, 'f', 6); };

        QStringList cells(9);
        cells[0] = signal_column_names.value(i, QString("Signal %1").arg(i + 1));
        if (count > 0)
        {
            double minimum = std::numeric_limits<double>::infinity();
            double maximum = -std::numeric_limits<double>::infinity();
            for (size_t j = 0; j < count; ++j)
            {
                const double v = scaled(values[j]);
                if (std::isfinite(v))
                {
                    minimum = std::min(minimum, v);
                    maximum = std::max(maximum, v);
                }
            }
            const size_t first = cursors_valid ? std::min(sampleIndexAt(cursor_x[0]), count - 1) : 0;
            const size_t last = cursors_valid ? std::min(sampleIndexAt(cursor_x[1]), count - 1) : count - 1;
            cells[1] = formatXValue(x[first]);
            cells[2] = number(scaled(values[first]));
            cells[3] = formatXValue(x[last]);
            cells[4] = number(scaled(values[last]));
            const double key_diff = x[last] - x[first];
            cells[5] = assumeTimestampXColumn(x_column_name)
                           ? QString("%1 µs").arg(QString::number(key_diff, 'f', 3))
                           : QString::number(key_diff, 'g', 15);
            cells[6] = number(scaled(values[last]) - scaled(values[first]));
            if (std::isfinite(minimum))
            {
                cells[7] = number(minimum);
                cells[8] = number(maximum);
            }
        }
        for (int c = 0; c < cells.size(); ++c)
        {
            auto *item = new QTableWidgetItem(cells[c]);
            if (c == 0)
                item->setForeground(plotColor(i));
            else
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            signal_table->setItem(i, c, item);
        }
    }
}

QColor MainWindow::automaticPlotColor(int series_index) const
{
    // A high-contrast qualitative palette based on colorblind-safe hues. The order
    // deliberately alternates warm and cool colors so adjacent series stand apart.
    static const QVector<QColor> palette = {
        QColor("#0072B2"), // blue
        QColor("#D55E00"), // vermillion
        QColor("#009E73"), // bluish green
        QColor("#CC3D8F"), // magenta
        QColor("#E69F00"), // orange
        QColor("#6F4EAD"), // violet
        QColor("#008EAA"), // cyan
        QColor("#A63D40"), // red
        QColor("#5A7D00"), // olive green
        QColor("#8C564B"), // brown
        QColor("#4D4D4D"), // dark gray
        QColor("#E7298A")  // pink
    };

    const int normalized_index = ((series_index % palette.size()) + palette.size()) % palette.size();
    return palette[normalized_index];
}

QString MainWindow::plotColorKey(bool target, int series_index) const
{
    const QString name = signal_column_names.value(series_index, QString::number(series_index));
    return QString("%1/%2").arg(target ? "target" : "signal", name);
}

QColor MainWindow::plotColor(int series_index) const
{
    const bool target = series_index < static_cast<int>(target_graphs.size());
    const QString key = plotColorKey(target, target ? series_index : series_index - static_cast<int>(target_graphs.size()));
    if (custom_plot_colors.contains(key))
        return custom_plot_colors.value(key);
    return automaticPlotColor(series_index);
}

void MainWindow::updateTargetPlot()
{
    if (!current_data)
        return;

    for (qsizetype target_index = 0; target_index < target_graphs.size(); ++target_index)
    {
        if (target_graphs[target_index])
            continue;

        const int panel = std::clamp(signal_settings.value(target_index).panel, 0, static_cast<int>(panel_rects.size()) - 1);
        QCPGraph *graph = plot->addGraph(panel_rects[panel]->axis(QCPAxis::atBottom),
                                         panel_rects[panel]->axis(QCPAxis::atLeft));
        target_graphs[target_index] = graph;
        graph->addToLegend(panel_legends[panel]);
        panel_legends[panel]->setVisible(true);

        const std::vector<double> &target = current_data->signal_values[target_index];
        QVector<double> target_x;
        QVector<double> target_y;
        size_t sample_count = std::min(current_data->raw_idx.size(), target.size());
        target_x.reserve(sample_count);
        target_y.reserve(sample_count);

        for (size_t i = 0; i < sample_count; ++i)
        {
            if (target[i] == 1)
            {
                target_x.append(current_data->raw_idx[i]);
                target_y.append(target_height * signal_settings.value(target_index).multiplier);
            }
        }

        graph->setName(signal_column_names.value(target_index,
                                                 QString("Target %1").arg(target_index + 1)));
        graph->setData(target_x, target_y);
        graph->setLineStyle(QCPGraph::lsImpulse);
        graph->setScatterStyle(QCPScatterStyle::ssNone);
        graph->setPen(QPen(plotColor(target_index), 1, Qt::DashLine));
    }

    refreshFalsePositiveMarkerPositions();
}

bool MainWindow::isTargetGraph(const QCPAbstractPlottable *graph) const
{
    return target_graphs.contains(graph);
}

QString MainWindow::markerTypeName(MarkerType type) const
{
    switch (type)
    {
    case MarkerType::FalsePositive:
        return "FP";
    case MarkerType::FalseNegative:
        return "FN";
    case MarkerType::Generic:
    default:
        return "Marker";
    }
}

QColor MainWindow::markerTypeColor(MarkerType type) const
{
    switch (type)
    {
    case MarkerType::FalsePositive:
        return QColor(220, 40, 40);
    case MarkerType::FalseNegative:
        return QColor(0, 150, 120);
    case MarkerType::Generic:
    default:
        return QColor(110, 95, 180);
    }
}

QString MainWindow::markerLabelText(MarkerType type, double x, double y) const
{
    return QString("%1\nx: %2\ny: %3")
        .arg(markerTypeName(type))
        .arg(x, 0, 'f', 1)
        .arg(y, 0, 'f', 3);
}

QString MainWindow::formatMarkerLine(const QString &name, MarkerType type) const
{
    QVector<qint64> positions;
    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        if (it.value().type == type)
            positions.append(static_cast<qint64>(std::llround(it.value().x)));
    }

    std::sort(positions.begin(), positions.end());

    QStringList values;
    values.reserve(positions.size());
    for (qint64 position : positions)
    {
        values.append(QString::number(position));
    }

    return QString("      \"%1\": [%2],").arg(name, values.join(","));
}

bool MainWindow::isGraphAllowedForMarker(MarkerType type, int curve_idx) const
{
    QCPGraph *graph = plot->graph(curve_idx);
    if (!graph)
        return false;

    bool is_target_graph = isTargetGraph(graph);
    switch (type)
    {
    case MarkerType::FalsePositive:
        return is_target_graph;
    case MarkerType::FalseNegative:
        return curve_idx == 0 && !is_target_graph;
    case MarkerType::Generic:
    default:
        return !is_target_graph;
    }
}

void MainWindow::refreshFalsePositiveMarkerPositions()
{
    if (target_graphs.isEmpty())
        return;

    QVector<int> marker_ids;
    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        if (it.value().type == MarkerType::FalsePositive)
            marker_ids.append(it.key());
    }

    for (int marker_id : marker_ids)
    {
        const int target_curve = markers[marker_id].curve_index;
        if (!isTargetGraph(plot->graph(target_curve)))
            continue;
        int point_idx = findNearestPointByKey(target_curve, markers[marker_id].x);
        if (point_idx != -1)
            updateMarkerPosition(marker_id, target_curve, point_idx);
    }
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    if (signal_tree && obj == signal_tree->viewport() &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
         event->type() == QEvent::Drop))
    {
        auto *drop = static_cast<QDropEvent *>(event);
        if (current_data && drop->mimeData()->hasFormat(kLegendMimeType))
        {
            // Legend items may be dropped onto variables exported by a formula module.
            QTreeWidgetItem *item = signal_tree->itemAt(drop->position().toPoint());
            const QString browser_path = item ? item->data(0, kBrowserFileRole).toString() : QString();
            const QString browser_variable = item ? item->data(0, kBrowserVariableRole).toString() : QString();
            if (!browser_variable.isEmpty())
            {
                drop->acceptProposedAction();
                if (event->type() == QEvent::Drop)
                {
                    const int signal_index = drop->mimeData()->data(kLegendMimeType).toInt();
                    assignBrowserVariable(browser_path, browser_variable, signal_index);
                    if (signal_index >= 0 && signal_index < signal_column_names.size())
                    {
                        const QString &signal_name = signal_column_names[signal_index];
                        item->setText(0, QString("%1 = %2").arg(browser_variable, signal_name.section('|', -1)));
                        item->setToolTip(0, QString("%1 = %2").arg(browser_variable, signal_name));
                    }
                }
                return true;
            }
            const QString name = item ? item->data(0, Qt::UserRole).toString() : QString();
            QJSValue variable;
            if (formula_signals.contains(name))
                variable = formula_signals.value(name);
            if (event->type() == QEvent::DragEnter || (variable.isArray() && !variable.isCallable()))
                drop->acceptProposedAction();
            else
                drop->ignore();
            if (event->type() == QEvent::Drop && drop->isAccepted())
            {
                const int signal_index = drop->mimeData()->data(kLegendMimeType).toInt();
                if (signal_index >= 0 && signal_index < static_cast<int>(current_data->signal_values.size()))
                {
                    // Module bindings are read-only from outside, so update the array in place.
                    const std::vector<double> &values = current_data->signal_values[signal_index];
                    variable.setProperty("length", 0);
                    for (size_t i = 0; i < values.size(); ++i)
                        variable.setProperty(static_cast<quint32>(i), values[i]);
                    if (signal_index < signal_column_names.size())
                    {
                        const QString &signal_name = signal_column_names[signal_index];
                        item->setText(0, QString("%1 = %2").arg(name.section('|', -1), signal_name.section('|', -1)));
                        item->setToolTip(0, QString("%1 = %2").arg(name, signal_name));
                        const QString &unit_name = name.section('|', 0, 0) + "|unit";
                        if (formula_signals.contains(unit_name) && signal_meas_unit.contains(signal_name))
                        {
                            variable = formula_signals.value(unit_name);
                            variable.setProperty(name.section('|', -1), signal_meas_unit[signal_name]);
                        }
                    }
                }
            }
            return true;
        }
        if (drop->mimeData()->hasUrls())
        {
            // Check for Parquet files
            for (const QUrl& url : drop->mimeData()->urls())
            {
                if (!url.isLocalFile())
                    continue;
                const QString path = url.toLocalFile();
                if (path.endsWith(".parquet", Qt::CaseInsensitive) ||
                    path.endsWith(".parquet.gz", Qt::CaseInsensitive))
                {
                    drop->acceptProposedAction();
                    if (event->type() == QEvent::Drop)
                    {
                        openDroppedParquetFile(path);
                    }
                    break;
                }
            }
            // Check for formula files
            for (const QUrl& url : drop->mimeData()->urls())
            {
                if (!url.isLocalFile())
                    continue;
                const QString path = url.toLocalFile();
                if (path.endsWith(".formula", Qt::CaseInsensitive))
                {
                    drop->acceptProposedAction();
                    if (event->type() == QEvent::Drop)
                    {
                        openDroppedFormulaFile(path);
                    }
                }
            }
            // Check for browser files
            for (const QUrl& url : drop->mimeData()->urls())
            {
                if (!url.isLocalFile())
                    continue;
                const QString path = url.toLocalFile();
                if (path.endsWith(".browser", Qt::CaseInsensitive))
                {
                    drop->acceptProposedAction();
                    if (event->type() == QEvent::Drop)
                    {
                        openDroppedBrowserFile(path);
                    }
                }
            }
        }
        if (drop->isAccepted())
        {
            return true;
        }
    }
    if (obj == plot_splitter_handle &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove ||
         event->type() == QEvent::Drop))
    {
        auto *drop = static_cast<QDropEvent *>(event);
        if (current_data && drop->mimeData()->hasFormat(kLegendMimeType))
        {
            drop->acceptProposedAction();
            if (event->type() == QEvent::Drop)
                moveSignalToPanel(drop->mimeData()->data(kLegendMimeType).toInt(), -1);
            return true;
        }
        if (current_data && drop->mimeData()->hasFormat(kSignalMimeType))
        {
            drop->acceptProposedAction();
            if (event->type() == QEvent::Drop)
            {
                const QStringList names = QString::fromUtf8(drop->mimeData()->data(kSignalMimeType))
                                              .split('\n', Qt::SkipEmptyParts);
                addSignalsToPlot(names, -1);
            }
            return true;
        }
    }
    if (obj == plot)
    {
        if (event->type() == QEvent::KeyPress)
        {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right ||
                key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)
            {
                // Handle plot navigation before the surrounding scroll area consumes it.
                keyPressEvent(key);
                return true;
            }
        }
        else if (event->type() == QEvent::Wheel)
        {
            auto *wheel = static_cast<QWheelEvent *>(event);
            if (QCPAxisRect *rect = panelAt(wheel->position().toPoint()))
            {
                active_panel = rect;
                saveZoomState();
            }
        }
        else if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove)
        {
            auto *drag = static_cast<QDropEvent *>(event);
            if (current_data && (drag->mimeData()->hasFormat(kSignalMimeType) ||
                                 drag->mimeData()->hasFormat(kLegendMimeType)))
            {
                drag->acceptProposedAction();
                return true;
            }
        }
        else if (event->type() == QEvent::Drop)
        {
            auto *drop = static_cast<QDropEvent *>(event);
            if (current_data && drop->mimeData()->hasFormat(kLegendMimeType))
            {
                if (QCPAxisRect *rect = panelAt(drop->position().toPoint()))
                {
                    drop->acceptProposedAction();
                    moveSignalToPanel(drop->mimeData()->data(kLegendMimeType).toInt(),
                                      panel_rects.indexOf(rect));
                }
                return true;
            }
            if (current_data && drop->mimeData()->hasFormat(kSignalMimeType))
            {
                const QStringList names = QString::fromUtf8(drop->mimeData()->data(kSignalMimeType))
                                              .split('\n', Qt::SkipEmptyParts);
                int panel = panel_rects.size() - 1;
                if (QCPAxisRect *rect = panelAt(drop->position().toPoint()))
                    panel = panel_rects.indexOf(rect);
                drop->acceptProposedAction();
                addSignalsToPlot(names, std::max(panel, 0));
                return true;
            }
        }
        else if (event->type() == QEvent::MouseButtonPress)
        {
            handleMousePress(static_cast<QMouseEvent *>(event));
            return true;
        }
        else if (event->type() == QEvent::MouseMove)
        {
            handleMouseMove(static_cast<QMouseEvent *>(event));
            return true;
        }
        else if (event->type() == QEvent::MouseButtonRelease)
        {
            handleMouseRelease(static_cast<QMouseEvent *>(event));
            return true;
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (!plot || !plot->hasFocus())
    {
        QMainWindow::keyPressEvent(event);
        return;
    }

    if (selected_marker_id != -1 &&
        (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right ||
         event->key() == Qt::Key_Up || event->key() == Qt::Key_Down))
    {
        moveSelectedMarker(event->key());
        return;
    }

    double pan_factor = 0.1; // Pan by 10% of current range

    switch (event->key())
    {
    case Qt::Key_Left:
    {
        double range = plot->xAxis->range().size();
        plot->xAxis->setRange(plot->xAxis->range().lower - range * pan_factor,
                              plot->xAxis->range().upper - range * pan_factor);
        updateMarkerLabelPositions();
        plot->replot();
    }
        return;
    case Qt::Key_Right:
    {
        double range = plot->xAxis->range().size();
        plot->xAxis->setRange(plot->xAxis->range().lower + range * pan_factor,
                              plot->xAxis->range().upper + range * pan_factor);
        updateMarkerLabelPositions();
        plot->replot();
    }
        return;
    case Qt::Key_Up:
    case Qt::Key_Down:
    {
        QCPAxis *axis = activeYAxis();
        const bool up = event->key() == Qt::Key_Up;
        if (axis->scaleType() == QCPAxis::stLogarithmic)
        {
            const double factor = std::pow(axis->range().upper / axis->range().lower, pan_factor);
            axis->moveRange(up ? factor : 1.0 / factor);
        }
        else
            axis->moveRange(axis->range().size() * (up ? pan_factor : -pan_factor));
        updateMarkerLabelPositions();
        plot->replot();
    }
        return;
    default:
        break;
    }

    QMainWindow::keyPressEvent(event);
}

void MainWindow::handleMousePress(QMouseEvent *event)
{
    if (event->button() == Qt::RightButton)
    {
        if (QCPPlottableLegendItem *const item = itemAt(event->pos()))
        {
            QCPGraph *const graph = qobject_cast<QCPGraph *>(item->plottable());
            const QString name = graph->name();
            const int index = indexOfPlottable(graph);
            QMenu menu(this);
            QAction *const show = menu.addAction(QString("Show \"%1\"").arg(name));
            show->setCheckable(true);
            show->setChecked(graph->visible());
            QAction* const targetize = menu.addAction(QString("Targetize \"%1\"").arg(name));
            targetize->setCheckable(true);
            targetize->setChecked(isTargetGraph(graph));
            QAction *const remove = menu.addAction(QString("Remove \"%1\"").arg(name));
            QAction *const choice = menu.exec(plot->mapToGlobal(event->pos()));
            if (choice == show)
            {
                graph->setVisible(!graph->visible());
                item->setTextColor(graph->visible() ? Qt::black : Qt::gray);
                plot->replot(QCustomPlot::rpQueuedReplot);
            }
            else if (choice == remove)
            {
                removeSignalFromPlot(index);
            }
            else if (choice == targetize)
            {
                if (targetize->isChecked())
                {
                    // Move the signal to the target list
                    std::rotate(signal_column_names.begin() + target_graphs.size(),
                                signal_column_names.begin() + index,
                                signal_column_names.end());
                    std::rotate(current_data->signal_values.begin() + target_graphs.size(),
                                current_data->signal_values.begin() + index,
                                current_data->signal_values.end());
                    std::rotate(signal_settings.begin() + target_graphs.size(),
                                signal_settings.begin() + index,
                                signal_settings.end());
                    target_graphs.append(graph);
                }
                else if (index == target_graphs.indexOf(graph)) // always true but hey
                {
                    // Remove the signal from the target list
                    target_graphs.remove(index);
                    std::rotate(signal_column_names.begin() + index,
                                signal_column_names.begin() + target_graphs.size(),
                                signal_column_names.begin() + target_graphs.size() + 1);
                    std::rotate(current_data->signal_values.begin() + index,
                                current_data->signal_values.begin() + target_graphs.size(),
                                current_data->signal_values.begin() + target_graphs.size() + 1);
                    std::rotate(signal_settings.begin() + index,
                                signal_settings.begin() + target_graphs.size(),
                                signal_settings.begin() + target_graphs.size() + 1);
                }
                setupPlot(current_data, true);
            }
            return;
        }

        int marker_id = findMarkerAt(event->pos());
        if (marker_id != -1)
            deleteMarker(marker_id);
        else
            selectMarker(-1);

        dragging = false;
        view_dragging = false;
        view_drag_active = false;
        clearSelectionRect();
        return;
    }

    if (event->button() != Qt::LeftButton)
        return;
    QCPAxisRect *clicked_panel = panelAt(event->pos());
    if (!clicked_panel)
        return;
    active_panel = clicked_panel;

    // Give cursor dragging precedence over legend dragging
    dragging_cursor = cursorAt(event->pos());
    if (dragging_cursor != -1)
        return;

    legend_drag_signal = -1;
    if (auto *const item = itemAt(event->pos()))
    {
        legend_drag_signal = indexOfPlottable(item->plottable());
        legend_drag_start = event->pos();
        return;
    }

    if (current_mode == InteractionMode::BoxZoom)
    {
        drag_start = event->pos();
        dragging = true;
    }
    else if (current_mode == InteractionMode::xZoom)
    {
        drag_start = event->pos();
        dragging = true;
    }
    else if (current_mode == InteractionMode::yZoom)
    {
        drag_start = event->pos();
        dragging = true;
    }
    else if (current_mode == InteractionMode::AddMarker)
    {
        int marker_id = findMarkerAt(event->pos());
        if (marker_id != -1)
            selectMarker(marker_id);
        else
            addMarkerAtCurve(event->pos());
    }
    else
    {
        selectMarker(findMarkerAt(event->pos()));
        if (event->button() == Qt::LeftButton)
        {
            view_drag_start = event->pos();
            view_drag_x_lower = plot->xAxis->range().lower;
            view_drag_x_upper = plot->xAxis->range().upper;
            view_dragging = true;
            view_drag_active = false;
        }
    }
}

void MainWindow::handleMouseMove(QMouseEvent *event)
{
    if (legend_drag_signal != -1)
    {
        if ((event->buttons() & Qt::LeftButton) &&
            (event->pos() - legend_drag_start).manhattanLength() >= QApplication::startDragDistance())
        {
            const int signal_index = legend_drag_signal;
            legend_drag_signal = -1;
            auto *mime = new QMimeData;
            mime->setData(kLegendMimeType, QByteArray::number(signal_index));
            mime->setText(signal_column_names.value(signal_index));
            auto *drag = new QDrag(plot);
            drag->setMimeData(mime);
            drag->exec(Qt::MoveAction);
        }
        return;
    }
    if (dragging_cursor != -1)
    {
        const size_t index = sampleIndexAt(plot->xAxis->pixelToCoord(event->pos().x()));
        cursor_x[dragging_cursor] = current_data->raw_idx[index];
        updateCursorItems();
        updateSignalTable();
        plot->replot(QCustomPlot::rpQueuedReplot);
        return;
    }
    if (event->buttons() == Qt::NoButton)
        plot->setCursor(cursorAt(event->pos()) != -1 ? Qt::SizeHorCursor : Qt::ArrowCursor);

    if (current_mode == InteractionMode::Normal && view_dragging)
    {
        int dx = event->pos().x() - view_drag_start.x();
        if (!view_drag_active && std::abs(dx) <= 3)
            return;

        view_drag_active = true;
        double x_start = plot->xAxis->pixelToCoord(view_drag_start.x());
        double x_current = plot->xAxis->pixelToCoord(event->pos().x());
        double x_delta = x_start - x_current;

        plot->xAxis->setRange(view_drag_x_lower + x_delta, view_drag_x_upper + x_delta);
        updateMarkerLabelPositions();
        plot->replot();
        return;
    }

    if (!dragging)
        return;

    if (current_mode == InteractionMode::BoxZoom)
    {
        showBoxSelection(event->pos());
    }
    else if (current_mode == InteractionMode::xZoom)
    {
        showXSelection(event->pos());
    }
    else if (current_mode == InteractionMode::yZoom)
    {
        showYSelection(event->pos());
    }
}

void MainWindow::handleMouseRelease(QMouseEvent *event)
{
    if (legend_drag_signal != -1)
    {
        auto *const item = itemAt(event->pos());
        if (item && indexOfPlottable(item->plottable()) == legend_drag_signal)
        {
            item->plottable()->setVisible(!item->plottable()->visible());
            item->setTextColor(item->plottable()->visible() ? Qt::black : Qt::gray);
            plot->replot(QCustomPlot::rpQueuedReplot);
        }
        legend_drag_signal = -1;
        return;
    }
    if (dragging_cursor != -1)
    {
        dragging_cursor = -1;
        return;
    }
    if (current_mode == InteractionMode::Normal && view_dragging)
    {
        view_dragging = false;
        view_drag_active = false;
        return;
    }

    if (!dragging)
        return;
    dragging = false;

    const QRect bounds = active_panel->rect();
    const QPoint end(std::clamp(event->pos().x(), bounds.left(), bounds.right()),
                     std::clamp(event->pos().y(), bounds.top(), bounds.bottom()));
    QCPAxis *y_axis = activeYAxis();
    if (current_mode == InteractionMode::BoxZoom)
    {
        clearSelectionRect();

        double x1 = plot->xAxis->pixelToCoord(drag_start.x());
        double y1 = y_axis->pixelToCoord(drag_start.y());
        double x2 = plot->xAxis->pixelToCoord(end.x());
        double y2 = y_axis->pixelToCoord(end.y());

        if (std::abs(end.x() - drag_start.x()) > 3 && std::abs(end.y() - drag_start.y()) > 3)
        {
            saveZoomState();
            plot->xAxis->setRange(std::min(x1, x2), std::max(x1, x2));
            y_axis->setRange(std::min(y1, y2), std::max(y1, y2));
            updateMarkerLabelPositions();
            plot->replot();
        }
    }
    else if (current_mode == InteractionMode::xZoom)
    {
        clearSelectionRect();

        double x1 = plot->xAxis->pixelToCoord(drag_start.x());
        double x2 = plot->xAxis->pixelToCoord(end.x());

        if (std::abs(end.x() - drag_start.x()) > 3 && std::abs(x2 - x1) > 0.0)
        {
            saveZoomState();
            plot->xAxis->setRange(std::min(x1, x2), std::max(x1, x2));
            updateMarkerLabelPositions();
            plot->replot();
        }
    }
    else if (current_mode == InteractionMode::yZoom)
    {
        clearSelectionRect();

        double y1 = y_axis->pixelToCoord(drag_start.y());
        double y2 = y_axis->pixelToCoord(end.y());

        if (std::abs(end.y() - drag_start.y()) > 3 && std::abs(y2 - y1) > 0.0)
        {
            saveZoomState();
            y_axis->setRange(std::min(y1, y2), std::max(y1, y2));
            updateMarkerLabelPositions();
            plot->replot();
        }
    }
}

void MainWindow::clearSelectionRect()
{
    for (int i = 0; i < 4; ++i)
    {
        if (selection_rect[i])
        {
            plot->removeItem(selection_rect[i]);
            selection_rect[i] = nullptr;
        }
    }
}

void MainWindow::showSelection(QPoint current_pos, bool full_x, bool full_y)
{
    clearSelectionRect();
    if (!active_panel)
        return;
    const QRect bounds = active_panel->rect();
    const int x1 = full_x ? bounds.left() : drag_start.x();
    const int x2 = full_x ? bounds.right() : std::clamp(current_pos.x(), bounds.left(), bounds.right());
    const int y1 = full_y ? bounds.top() : drag_start.y();
    const int y2 = full_y ? bounds.bottom() : std::clamp(current_pos.y(), bounds.top(), bounds.bottom());
    const QPoint corners[] = {QPoint(x1, y1), QPoint(x2, y1), QPoint(x2, y2), QPoint(x1, y2)};
    for (int i = 0; i < 4; ++i)
    {
        selection_rect[i] = new QCPItemLine(plot);
        selection_rect[i]->setClipAxisRect(active_panel);
        selection_rect[i]->start->setType(QCPItemPosition::ptAbsolute);
        selection_rect[i]->end->setType(QCPItemPosition::ptAbsolute);
        selection_rect[i]->start->setCoords(corners[i]);
        selection_rect[i]->end->setCoords(corners[(i + 1) % 4]);
        selection_rect[i]->setPen(QPen(Qt::gray, 1, Qt::DashLine));
    }
    plot->replot();
}

void MainWindow::showBoxSelection(QPoint current_pos)
{
    showSelection(current_pos, false, false);
}

void MainWindow::showXSelection(QPoint current_pos)
{
    showSelection(current_pos, false, true);
}

void MainWindow::showYSelection(QPoint current_pos)
{
    showSelection(current_pos, true, false);
}

void MainWindow::addMarkerAtCurve(QPoint pixel_pos)
{
    if (!current_data)
        return;

    int best_curve = -1;
    int best_idx = -1;
    double best_dist = 10.0;

    for (int curve = 0; curve < plot->graphCount(); ++curve)
    {
        if (!isGraphAllowedForMarker(current_marker_type, curve))
            continue;

        int idx;
        double dist = findNearestPointOnCurve(curve, pixel_pos, idx);
        if (dist < best_dist)
        {
            best_dist = dist;
            best_curve = curve;
            best_idx = idx;
        }
    }

    if (best_curve == -1)
        return;

    QCPGraph *graph = plot->graph(best_curve);
    double x = graph->data()->at(best_idx)->key;
    double y = graph->data()->at(best_idx)->value;

    QColor color = markerTypeColor(current_marker_type);

    QCPItemTracer *point = new QCPItemTracer(plot);
    point->setClipAxisRect(graph->keyAxis()->axisRect());
    point->setGraph(graph);
    point->setGraphKey(x);
    point->setInterpolating(false);
    point->setStyle(QCPItemTracer::tsCircle);
    point->setSize(6);
    point->setPen(QPen(color, 1));
    point->setBrush(QColor(120, 220, 255));
    point->position->setCoords(x, y);
    point->updatePosition();

    QCPItemText *label = new QCPItemText(plot);
    label->setColor(color);
    label->setPositionAlignment(Qt::AlignRight | Qt::AlignBottom);
    label->position->setType(QCPItemPosition::ptAbsolute);
    label->setText(markerLabelText(current_marker_type, x, y));
    label->setClipToAxisRect(false);

    MarkerData marker;
    marker.x = x;
    marker.y = y;
    marker.curve_index = best_curve;
    marker.point_index = best_idx;
    marker.type = current_marker_type;
    marker.point = point;
    marker.label = label;

    int marker_id = next_marker_id++;
    markers[marker_id] = marker;
    updateMarkerLabelPosition(marker_id);
    selectMarker(marker_id);

    plot->replot();
}

int MainWindow::findMarkerAt(QPoint pixel_pos) const
{
    int best_marker = -1;
    double best_distance = 12.0;

    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        const MarkerData &marker = it.value();
        QCPGraph *graph = plot->graph(marker.curve_index);
        if (!graph || !graph->keyAxis()->axisRect()->rect().contains(pixel_pos))
            continue;
        QPointF marker_pos = graph->coordsToPixels(marker.x, marker.y);
        double distance = std::hypot(marker_pos.x() - pixel_pos.x(), marker_pos.y() - pixel_pos.y());
        if (distance < best_distance)
        {
            best_distance = distance;
            best_marker = it.key();
        }
    }

    return best_marker;
}

int MainWindow::findNearestPointByKey(int curve_idx, double x) const
{
    QCPGraph *graph = plot->graph(curve_idx);
    if (!graph || graph->data()->size() == 0)
        return -1;

    double best_distance = std::numeric_limits<double>::max();
    int best_idx = 0;
    for (int i = 0; i < graph->data()->size(); ++i)
    {
        double distance = std::abs(graph->data()->at(i)->key - x);
        if (distance < best_distance)
        {
            best_distance = distance;
            best_idx = i;
        }
    }

    return best_idx;
}

void MainWindow::selectMarker(int marker_id)
{
    selected_marker_id = markers.contains(marker_id) ? marker_id : -1;

    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        updateMarkerVisual(it.key());
    }

    plot->replot();
}

void MainWindow::moveSelectedMarker(int key)
{
    if (!markers.contains(selected_marker_id))
        return;

    const MarkerData marker = markers[selected_marker_id];
    QCPGraph *graph = plot->graph(marker.curve_index);
    if (!graph || graph->data()->size() == 0 ||
        !isGraphAllowedForMarker(marker.type, marker.curve_index))
        return;

    int new_curve = marker.curve_index;
    int new_index = marker.point_index;

    if (key == Qt::Key_Left)
    {
        new_index = std::max(0, marker.point_index - 1);
    }
    else if (key == Qt::Key_Right)
    {
        new_index = std::min(graph->data()->size() - 1, marker.point_index + 1);
    }
    else if (key == Qt::Key_Up || key == Qt::Key_Down)
    {
        double current_pixel_y = graph->valueAxis()->coordToPixel(marker.y);
        double best_delta = std::numeric_limits<double>::max();

        if (marker.type != MarkerType::Generic)
            return;

        for (int curve = 0; curve < plot->graphCount(); ++curve)
        {
            QCPGraph *candidate_graph = plot->graph(curve);
            if (!candidate_graph || !isGraphAllowedForMarker(marker.type, curve) || curve == marker.curve_index)
                continue;

            int candidate_index = findNearestPointByKey(curve, marker.x);
            if (candidate_index == -1)
                continue;

            double candidate_y = candidate_graph->data()->at(candidate_index)->value;
            double candidate_pixel_y = candidate_graph->valueAxis()->coordToPixel(candidate_y);
            double delta = candidate_pixel_y - current_pixel_y;
            bool is_requested_direction = (key == Qt::Key_Up) ? delta < 0 : delta > 0;
            if (is_requested_direction && std::abs(delta) < best_delta)
            {
                best_delta = std::abs(delta);
                new_curve = curve;
                new_index = candidate_index;
            }
        }
    }

    updateMarkerPosition(selected_marker_id, new_curve, new_index);
    plot->replot();
}

void MainWindow::updateMarkerPosition(int marker_id, int curve_idx, int point_idx)
{
    if (!markers.contains(marker_id))
        return;

    MarkerData &marker = markers[marker_id];
    QCPGraph *graph = plot->graph(curve_idx);
    if (!graph || !isGraphAllowedForMarker(marker.type, curve_idx) || graph->data()->size() == 0)
        return;

    point_idx = std::clamp(point_idx, 0, graph->data()->size() - 1);
    double x = graph->data()->at(point_idx)->key;
    double y = graph->data()->at(point_idx)->value;

    marker.x = x;
    marker.y = y;
    marker.curve_index = curve_idx;
    marker.point_index = point_idx;

    marker.point->setClipAxisRect(graph->keyAxis()->axisRect());
    marker.point->setGraph(graph);
    marker.point->setGraphKey(x);
    marker.point->position->setCoords(x, y);
    marker.point->updatePosition();

    marker.label->setColor(markerTypeColor(marker.type));
    marker.label->setText(markerLabelText(marker.type, x, y));
    updateMarkerLabelPosition(marker_id);

    updateMarkerVisual(marker_id);
}

void MainWindow::updateMarkerLabelPosition(int marker_id)
{
    if (!markers.contains(marker_id))
        return;

    MarkerData &marker = markers[marker_id];
    QCPGraph *graph = plot->graph(marker.curve_index);
    if (!graph)
        return;
    const QRect bounds = graph->keyAxis()->axisRect()->rect();
    const QPointF position = graph->coordsToPixels(marker.x, marker.y);
    const double marker_x = position.x();
    const double marker_y = position.y();
    const bool visible = bounds.adjusted(-1, -1, 1, 1).contains(position.toPoint());
    marker.point->setVisible(visible);
    marker.label->setVisible(visible);
    marker.label->position->setAxes(graph->keyAxis(), graph->valueAxis());
    marker.label->position->setType(QCPItemPosition::ptPlotCoords);
    marker.label->position->setCoords(graph->keyAxis()->pixelToCoord(marker_x - 10.0),
                                      graph->valueAxis()->pixelToCoord(marker_y - 10.0));
}

void MainWindow::updateMarkerLabelPositions()
{
    for (auto it = markers.constBegin(); it != markers.constEnd(); ++it)
    {
        updateMarkerLabelPosition(it.key());
    }
}

void MainWindow::updateMarkerVisual(int marker_id)
{
    if (!markers.contains(marker_id))
        return;

    MarkerData &marker = markers[marker_id];
    QColor color = markerTypeColor(marker.type);
    bool selected = marker_id == selected_marker_id;

    marker.point->setSize(selected ? 8 : 6);
    marker.point->setPen(selected ? QPen(Qt::black, 1) : QPen(color, 1));
    marker.point->setBrush(QBrush(color.lighter(selected ? 145 : 125)));
    marker.label->setColor(selected ? Qt::black : color);
}

double MainWindow::findNearestPointOnCurve(int curve_idx, QPoint pixel_pos, int &point_idx)
{
    QCPGraph *graph = plot->graph(curve_idx);
    if (!graph || graph->data()->size() == 0 || !graph->keyAxis()->axisRect()->rect().contains(pixel_pos))
        return 1e10;

    double min_dist = 1e10;
    int best_idx = 0;
    const bool target = isTargetGraph(graph);
    const QRect bounds = graph->keyAxis()->axisRect()->rect().adjusted(-1, -1, 1, 1);

    for (int i = 0; i < graph->data()->size(); ++i)
    {
        double x = graph->data()->at(i)->key;
        double y = graph->data()->at(i)->value;
        const QPointF pt = graph->coordsToPixels(x, y);
        if (!std::isfinite(pt.x()) || !std::isfinite(pt.y()) ||
            pt.x() < bounds.left() || pt.x() > bounds.right() ||
            (!target && !bounds.contains(pt.toPoint())))
            continue;

        double dist = target
                          ? std::abs(pt.x() - pixel_pos.x())
                          : std::hypot(pt.x() - pixel_pos.x(), pt.y() - pixel_pos.y());
        if (dist < min_dist)
        {
            min_dist = dist;
            best_idx = i;
        }
    }

    point_idx = best_idx;
    return min_dist;
}

void MainWindow::deleteMarker(int id)
{
    if (markers.contains(id))
    {
        if (selected_marker_id == id)
            selected_marker_id = -1;

        plot->removeItem(markers[id].point);
        plot->removeItem(markers[id].label);
        markers.remove(id);
        plot->replot();
    }
}
