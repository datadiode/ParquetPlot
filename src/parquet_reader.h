// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Furkan Selim Cetin

#ifndef PARQUET_READER_H
#define PARQUET_READER_H

#include <string>
#include <vector>
#include <map>
#include <memory>
#include <optional>
#include <cstdint>
#include <utility>

namespace arrow
{
class Table;
}

struct ParquetData
{
    std::vector<double> raw_idx;
    std::vector<std::vector<double>> signal_values;
    std::vector<std::vector<int>> target_values;
};

struct ColumnNames
    : public std::vector<std::string>
    , public std::optional<std::map<std::string, std::string>>
{
};

struct ParquetCellEdit
{
    std::string column_name;
    int64_t row_index;
    bool value;
};

class ParquetReader
{
public:
    // Pseudo column name for an x-axis representing the row index.
    static constexpr const char kRawIdxColumn[] = "<raw_idx>";
    // Pseudo column name for an x-axis synthesized from the "Time" and "clkInUs"
    // metadata entries (embedded key-value metadata or a .metadata sidecar file).
    static constexpr const char kMetadataTimeColumn[] = "<metadata time [us]>";
    static bool hasMetadataTime(const ColumnNames &column_names);
    static ColumnNames columnNames(const std::string &filename);
    // Reads the complete table; transparently inflates gzip-compressed files.
    static std::shared_ptr<arrow::Table> readTable(const std::string &filename);
    static std::unique_ptr<ParquetData> read(const std::string &filename,
                                             const std::string &x_column,
                                             const ColumnNames &column_names,
                                             const std::vector<std::string> &signal_columns,
                                             const std::vector<std::string> &trigger_columns);
    static void writeEditedCopy(const std::string &input_filename,
                                const std::string &output_filename,
                                const ColumnNames &column_names,
                                const std::vector<ParquetCellEdit> &edits);
};

#endif // PARQUET_READER_H
