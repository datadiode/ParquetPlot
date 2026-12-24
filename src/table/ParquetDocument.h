// Copyright (C) 2026 Furkan Selim Cetin
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include "FilterCondition.h"
#include <cstdint>
#include <memory>

#pragma warning(disable: 4267)
#include "String.hpp"
#pragma warning(default: 4267)

namespace arrow
{
class Array;
class Table;
}

using CellString = PuqiAR::LibString::String;
struct ParquetData;

struct ColumnInfo
{
    QString name;
    QString type;
};

enum class CellKind
{
    Integer,
    Floating,
    Boolean,
    Text
};

// Column-wise page content: numeric columns live in data->signal_values (NaN for NULL),
// data->raw_idx holds the source row numbers. Only non-numeric columns are kept as text.
struct QueryPage
{
    QStringList columns;
    QVector<CellKind> kinds;
    std::shared_ptr<ParquetData> data;
    QVector<QVector<CellString>> texts;
};

class ParquetDocument final : public QObject
{
    Q_OBJECT

public:
    explicit ParquetDocument(QObject *parent = nullptr);
    ~ParquetDocument() override;

    bool open(const QString &filePath, QString *errorMessage);
    bool isOpen() const;

    QString filePath() const;
    QVector<ColumnInfo> schema() const;
    QStringList columnNames() const;

    bool rowCount(const RowFilter &filter, qsizetype *count, QString *errorMessage);
    bool queryPage(const RowFilter &filter, qsizetype limit, qsizetype offset, QueryPage *page, QString *errorMessage);

private:
    static bool matches(const RowCondition &condition, const arrow::Array &array, int64_t index);
    bool applyFilter(const RowFilter &filter, QString *errorMessage);

    QString filePath_;
    QVector<ColumnInfo> schema_;
    std::shared_ptr<arrow::Table> table_;
    QString cachedFilterKey_;
    QVector<int64_t> cachedRows_;
    bool filtered_ = false;
    bool cacheValid_ = false;
};
