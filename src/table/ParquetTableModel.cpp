// Copyright (C) 2026 Furkan Selim Cetin
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ParquetTableModel.h"

#include "parquet_reader.h"

#include <cmath>

ParquetTableModel::ParquetTableModel(QObject *parent)
    : QAbstractTableModel(parent)
{
}

int ParquetTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() || !page_.data ? 0 : static_cast<int>(page_.data->raw_idx.size());
}

int ParquetTableModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : page_.columns.size();
}

QVariant ParquetTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || role != Qt::DisplayRole)
    {
        return {};
    }

    if (index.row() < 0 || index.row() >= rowCount() ||
        index.column() < 0 || index.column() >= page_.kinds.size())
    {
        return {};
    }

    const int column = index.column();
    const CellKind kind = page_.kinds.at(column);
    if (kind == CellKind::Text)
    {
        return QString::fromStdString(page_.texts.at(column).at(index.row()).toStdString());
    }

    const double value = page_.data->signal_values[column][index.row()];
    if (std::isnan(value))
    {
        return QStringLiteral("NULL");
    }
    switch (kind)
    {
    case CellKind::Boolean:
        return value != 0.0 ? QStringLiteral("true") : QStringLiteral("false");
    case CellKind::Integer:
        return QString::number(static_cast<qint64>(value));
    default:
        return QString::number(value, 'f', 6);
    }
}

QVariant ParquetTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role != Qt::DisplayRole)
    {
        return {};
    }

    if (orientation == Qt::Horizontal)
    {
        if (section >= 0 && section < page_.columns.size())
        {
            return page_.columns.at(section);
        }
        return {};
    }

    return absoluteOffset_ + section + 1;
}

void ParquetTableModel::setResult(QueryPage page, qsizetype absoluteOffset)
{
    beginResetModel();
    page_ = std::move(page);
    absoluteOffset_ = absoluteOffset;
    endResetModel();
}

void ParquetTableModel::clear()
{
    beginResetModel();
    page_ = QueryPage{};
    absoluteOffset_ = 0;
    endResetModel();
}
