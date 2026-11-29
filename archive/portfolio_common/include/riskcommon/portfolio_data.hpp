#pragma once

#include <filesystem>

namespace riskcommon {

// Archived portfolio fixtures supplement the two versioned market datasets.
inline std::filesystem::path portfolio_file(const std::filesystem::path& dataset, const char* name) {
    namespace fs = std::filesystem;
    const fs::path local = dataset / name;
    const fs::path archive = PORTFOLIO_ARCHIVE_DIR;
    std::error_code ec;
    if (fs::exists(local, ec))
        return local;
    const auto folder = fs::absolute(dataset).lexically_normal();
    const auto market = folder.filename();
    if ((market == "synthetic" || market == "b3_real") &&
        fs::equivalent(folder, archive.parent_path() / "data" / market, ec))
        return archive / "data" / market / name;
    return local;
}

}  // namespace riskcommon
