//
// tools/gen_labels.cpp
//
// Pure C++20 catalog generator replacing scripts/labels.zig.
// Parses src/core/labels.tsv and src/platform/windows/labels.tsv and emits:
//   - win_labels.h       (WL_* enum constants for Windows native code)
//   - labels_data.hpp    (snip::labels::Id enum + catalog declarations)
//   - labels_data.cpp    (pre-indexed 8-language null-terminated string table)
//

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

static constexpr size_t kColumns = 8;

struct Row {
    std::string key;
    std::array<std::string, kColumns> text;
};

static std::string unescape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '\\' && i + 1 < sv.size()) {
            if (sv[i + 1] == 'n') { out.push_back('\n'); ++i; continue; }
            if (sv[i + 1] == 't') { out.push_back('\t'); ++i; continue; }
        }
        out.push_back(sv[i]);
    }
    return out;
}

static std::vector<Row> read_table(const std::string& path, bool keyed, const std::set<std::string>& disabled_groups) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "gen_labels: failed to open " << path << "\n";
        std::exit(1);
    }
    std::vector<Row> rows;
    std::set<std::string> seen;
    std::string line;
    size_t lineno = 0;
    bool disabled = false;

    while (std::getline(in, line)) {
        ++lineno;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("# only ", 0) == 0) {
            std::string group = line.substr(7);
            disabled = disabled_groups.count(group) > 0;
            continue;
        }
        if (line.empty() || line.rfind("# ", 0) == 0 || line == "#") continue;

        std::vector<std::string> fields;
        size_t start = 0;
        while (true) {
            size_t pos = line.find('\t', start);
            if (pos == std::string::npos) {
                fields.push_back(line.substr(start));
                break;
            }
            fields.push_back(line.substr(start, pos - start));
            start = pos + 1;
        }

        size_t expected = keyed ? (kColumns + 1) : kColumns;
        if (fields.size() != expected) {
            std::cerr << path << ":" << lineno << ": expected " << expected << " fields, got " << fields.size() << "\n";
            std::exit(1);
        }

        Row row;
        size_t base_col = keyed ? 1 : 0;
        for (size_t c = 0; c < kColumns; ++c) {
            row.text[c] = unescape(fields[base_col + c]);
        }
        row.key = keyed ? fields[0] : row.text[0];

        if (!seen.insert(row.key).second) {
            std::cerr << path << ":" << lineno << ": duplicate key '" << row.key << "'\n";
            std::exit(1);
        }

        if (disabled) {
            if (!keyed) continue;
            for (auto& s : row.text) s.clear();
        }
        rows.push_back(std::move(row));
    }

    if (!keyed) {
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            return a.key < b.key;
        });
    }
    return rows;
}

static void write_file_if_changed(const std::string& path, const std::string& content) {
    {
        std::ifstream existing(path, std::ios::binary);
        if (existing) {
            std::ostringstream ss;
            ss << existing.rdbuf();
            if (ss.str() == content) return;
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::cerr << "gen_labels: failed to write " << path << "\n";
        std::exit(1);
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

int main(int argc, char** argv) {
    if (argc < 6) {
        std::cerr << "usage: gen_labels <shared.tsv> <native.tsv> <out_win_labels.h> <out_labels_data.hpp> <out_labels_data.cpp> [--without-X ...]\n";
        return 1;
    }

    std::string shared_path = argv[1];
    std::string native_path = argv[2];
    std::string win_h_path  = argv[3];
    std::string hpp_path    = argv[4];
    std::string cpp_path    = argv[5];

    std::set<std::string> disabled_groups;
    for (int i = 6; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("--without-", 0) == 0) {
            disabled_groups.insert(arg.substr(10));
        }
    }

    auto shared = read_table(shared_path, true, disabled_groups);
    auto native = read_table(native_path, false, disabled_groups);

    // 1. Emit win_labels.h (matching scripts/labels.zig identifier generation exactly)
    {
        std::ostringstream os;
        os << "#pragma once\nenum {\n";
        for (const auto& row : native) {
            os << "    WL";
            bool sep = true;
            for (unsigned char ch : row.key) {
                if (!std::isalnum(ch)) {
                    sep = true;
                    continue;
                }
                if (sep) os << '_';
                os << static_cast<char>(std::toupper(ch));
                sep = false;
            }
            os << ",\n";
        }
        os << "};\n";
        write_file_if_changed(win_h_path, os.str());
    }

    const size_t total = shared.size() + native.size();

    // 2. Pack all 8 columns into one contiguous byte buffer with precomputed bases & offsets
    std::string blob;
    blob.reserve(80 * 1024);
    std::array<uint32_t, kColumns> bases{};
    std::array<std::vector<uint16_t>, kColumns> offsets;

    for (size_t col = 0; col < kColumns; ++col) {
        bases[col] = static_cast<uint32_t>(blob.size());
        offsets[col].resize(total + 1);
        size_t idx = 0;
        auto push_table = [&](const std::vector<Row>& tbl) {
            for (const auto& row : tbl) {
                size_t rel = blob.size() - bases[col];
                if (rel > 65535) {
                    std::cerr << "gen_labels: catalog column exceeds 64 KiB\n";
                    std::exit(1);
                }
                offsets[col][idx++] = static_cast<uint16_t>(rel);
                blob.append(row.text[col]);
                blob.push_back('\0');
            }
        };
        push_table(shared);
        push_table(native);
        size_t end_rel = blob.size() - bases[col];
        if (end_rel > 65535) {
            std::cerr << "gen_labels: catalog column end exceeds 64 KiB\n";
            std::exit(1);
        }
        offsets[col][total] = static_cast<uint16_t>(end_rel);
    }

    // 3. Emit labels_data.hpp
    {
        std::ostringstream os;
        os << "#pragma once\n"
           << "#include <cstddef>\n"
           << "#include <cstdint>\n\n"
           << "namespace snip::labels {\n\n"
           << "enum class Id : uint16_t {\n";
        for (const auto& row : shared) {
            os << "    " << row.key << ",\n";
        }
        os << "};\n\n"
           << "inline constexpr size_t kColumns = " << kColumns << ";\n"
           << "inline constexpr size_t kShared  = " << shared.size() << ";\n"
           << "inline constexpr size_t kTotal   = " << total << ";\n"
           << "inline constexpr size_t kSize    = " << blob.size() << ";\n\n"
           << "extern const uint32_t kBases[kColumns];\n"
           << "extern const uint16_t kOffsets[kColumns][kTotal + 1];\n"
           << "extern const uint8_t kStrings[kSize];\n\n"
           << "} // namespace snip::labels\n";
        write_file_if_changed(hpp_path, os.str());
    }

    // 4. Emit labels_data.cpp
    {
        std::ostringstream os;
        os << "#include \"labels_data.hpp\"\n\n"
           << "namespace snip::labels {\n\n"
           << "const uint32_t kBases[kColumns] = {";
        for (size_t c = 0; c < kColumns; ++c) {
            if (c) os << ", ";
            os << bases[c];
        }
        os << "};\n\n";

        os << "const uint16_t kOffsets[kColumns][kTotal + 1] = {\n";
        for (size_t c = 0; c < kColumns; ++c) {
            os << "    {";
            for (size_t i = 0; i <= total; ++i) {
                if (i) os << ",";
                if (i % 24 == 0) os << "\n        ";
                os << offsets[c][i];
            }
            os << "\n    },\n";
        }
        os << "};\n\n";

        os << "const uint8_t kStrings[kSize] = {\n";
        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < blob.size(); ++i) {
            if (i % 32 == 0) os << "    ";
            unsigned char b = static_cast<unsigned char>(blob[i]);
            os << "0x" << hex[b >> 4] << hex[b & 0xf] << ",";
            if (i % 32 == 31 || i + 1 == blob.size()) os << "\n";
        }
        os << "};\n\n"
           << "} // namespace snip::labels\n";
        write_file_if_changed(cpp_path, os.str());
    }

    return 0;
}
